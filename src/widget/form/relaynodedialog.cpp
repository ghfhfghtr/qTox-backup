#include "relaynodedialog.h"

#include "src/widget/contentlayout.h"
#include "src/widget/style.h"
#include "src/persistence/settings.h"

#include <QEvent>
#include <QHeaderView>
#include <QIcon>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <array>

enum NodeColumns
{
    ColStatus = 0,
    ColMaintainer,
    ColLocation,
    ColTcpPorts,
    ColVersion,
    ColCount
};

static QIcon makeDotIcon(const QColor& color, int size, qreal dpr)
{
    QPixmap pix(qRound(size*dpr), qRound(size*dpr));
    pix.setDevicePixelRatio(dpr);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(color);
    p.setPen(Qt::NoPen);
    p.drawEllipse(1, 1, size - 2, size - 2);
    return QIcon(pix);
}

RelayNodeDialog::RelayNodeDialog(const QJsonArray& nodes, Style& style_, Settings& settings_,
                                 QWidget* parent)
    : QWidget(parent)
    , style{style_}
    , settings{settings_}
{
    setWindowTitle(tr("中继节点列表"));
    buildUI(nodes);
    style.connectThemeReload(this, [this] { reloadTheme(); });
    reloadTheme();
}

void RelayNodeDialog::buildUI(const QJsonArray& nodes)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    // 顶栏：返回按钮 + 标题
    auto* topRow = new QHBoxLayout;
    topRow->setSpacing(8);
    backButton = new QPushButton(this);
    backButton->setFixedSize(22, 22);
    backButton->setCursor(Qt::PointingHandCursor);
    backButton->setToolTip(tr("返回"));
    backButton->installEventFilter(this);
    connect(backButton, &QPushButton::clicked, this, &RelayNodeDialog::backRequested);
    topRow->addWidget(backButton);

    headerLabel = new QLabel(tr("中继服务器"));
    Style::setScaledFont(headerLabel, Style::getFont(Style::Font::BigBold));
    topRow->addWidget(headerLabel);
    topRow->addStretch(1);
    layout->addLayout(topRow);

    treeWidget = new QTreeWidget(this);
    treeWidget->setColumnCount(ColCount);
    treeWidget->setHeaderLabels({"", tr("维护者"), tr("位置"), tr("TCP 端口"), tr("版本")});
    treeWidget->header()->setSectionResizeMode(ColStatus, QHeaderView::Fixed);
    treeWidget->setColumnWidth(ColStatus, 24);
    treeWidget->header()->setMinimumSectionSize(20);
    treeWidget->header()->setSectionResizeMode(ColMaintainer, QHeaderView::Stretch);
    treeWidget->header()->setSectionResizeMode(ColLocation, QHeaderView::Stretch);
    treeWidget->header()->setSectionResizeMode(ColTcpPorts, QHeaderView::Stretch);
    treeWidget->header()->setSectionResizeMode(ColVersion, QHeaderView::Stretch);
    treeWidget->header()->setStretchLastSection(false);
    treeWidget->setRootIsDecorated(false);
    treeWidget->setAnimated(true);
    treeWidget->setIndentation(0);
    // 【自定义修改】去掉隔行灰色高亮（斑马纹），每行背景统一
    treeWidget->setAlternatingRowColors(false);
    layout->addWidget(treeWidget);

    populateTree(nodes);
}

void RelayNodeDialog::populateTree(const QJsonArray& nodes)
{
    QMap<QString, QVector<RelayNodeInfo>> groups;
    for (const auto& val : nodes) {
        auto node = parseNode(val);
        groups[node.location].append(node);
    }

    sortedGroups.clear();
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        sortedGroups.append({it.key(), it.value()});
    }
    std::sort(sortedGroups.begin(), sortedGroups.end(),
              [](const auto& a, const auto& b) {
                  int tcpA = 0, tcpB = 0;
                  for (const auto& n : a.second) { if (n.statusTcp) tcpA++; }
                  for (const auto& n : b.second) { if (n.statusTcp) tcpB++; }
                  if (tcpA != tcpB) return tcpA > tcpB;
                  return a.second.size() > b.second.size();
              });

    for (auto i = 0; i < sortedGroups.size(); ++i) {
        const auto& pair = sortedGroups[i];
        const auto& cc = pair.first;
        const auto& vec = pair.second;
        int total = vec.size();
        int tcp = 0;
        for (const auto& n : vec) { if (n.statusTcp) tcp++; }
        auto* group = createCountryGroup(cc, total, tcp, false);
        treeWidget->addTopLevelItem(group);
        for (const auto& node : vec) {
            group->addChild(createNodeItem(node));
        }
    }
}

void RelayNodeDialog::reloadTheme()
{
    QColor bgColor = style.getColor(Style::ColorPalette::GroundBase);
    // 【自定义修改】悬停/选中高亮色跟随当前主题的强调色（Action），不再使用固定深色，
    // 浅色主题得到浅底深字、深色主题得到深底白字
    const QColor actionColor = style.getColor(Style::ColorPalette::Action);
    QColor hoverBg = actionColor;
    hoverBg.setAlpha(70);
    QColor activeBg = actionColor;
    QColor transparentBg = Qt::transparent;
    QColor normalText = Style::isLightColor(bgColor) ? QColor(30, 30, 30) : QColor(240, 240, 240);
    QColor selText = Style::isLightColor(activeBg) ? QColor(30, 30, 30) : QColor(255, 255, 255);
    QString base = style.getStylesheet("window/general.qss", settings);
    base += Style::scaleStyleSheet(QStringLiteral(
        "\nQTreeWidget {"
        "  background: transparent; border: none; border-radius: 8px;"
        "  color: %1;"
        "}"
        "\nQTreeWidget::item {"
        "  padding: 4px 8px; border-radius: 4px;"
        "  color: %1;"
        "}"
        "\nQTreeWidget::item:hover {"
        "  background: %2;"
        "  color: %1;"
        "}"
        "\nQTreeWidget::item:selected {"
        "  background: %3;"
        "  color: %4;"
        "}"
        "\nQTreeWidget::item:selected:hover {"
        "  background: %3;"
        "  color: %4;"
        "}"
        "\nQHeaderView::section {"
        "  background: transparent; border: none; padding: 4px; font-weight: bold;"
        "  color: %1;"
        "}"
        "\nQPushButton {"
        "  border-radius: 6px; padding: 4px 16px;"
        "  border: none;"
        "}"
    ).arg(normalText.name(), hoverBg.name(), activeBg.name(), selText.name()), Style::uiScaleFactor());
    setStyleSheet(base);
    Style::scaleUiTree(this);
    const qreal scale = Style::uiScaleFactor();
    const QFont rowFont = Style::getFont(Style::Font::Medium);
    Style::setScaledFont(treeWidget, rowFont);
    Style::setScaledFont(treeWidget->header(), rowFont);
    treeWidget->header()->setMinimumSectionSize(qRound(20*scale));
    treeWidget->setColumnWidth(ColStatus, qRound(24*scale));
    treeWidget->setIconSize(QSize(qRound(14*scale), qRound(14*scale)));
    const std::array<QIcon,3> icons{{
        makeDotIcon(QColor(0,200,0), qRound(14*scale), treeWidget->devicePixelRatioF()),
        makeDotIcon(QColor(255,180,0), qRound(14*scale), treeWidget->devicePixelRatioF()),
        makeDotIcon(QColor(200,0,0), qRound(14*scale), treeWidget->devicePixelRatioF())}};
    // 分组与节点共用缩放入口，保留原有展开、选中及节点状态。
    for (QTreeWidgetItemIterator it(treeWidget); *it; ++it) {
        auto* item = *it;
        QFont font = rowFont;
        font.setBold(item->parent() == nullptr);
        for (int column = 0; column < ColCount; ++column) item->setFont(column, font);
        item->setSizeHint(ColStatus, QSize(qRound(24*scale), qRound(20*scale)));
        const int index = qBound(0, item->data(ColStatus, Qt::UserRole).toInt(), 2);
        item->setIcon(ColStatus, icons.at(index));
    }
    backButton->setProperty("qtoxManagedGeometryStyle", true);
    backButton->setFixedSize(qRound(22*scale), qRound(22*scale));
    backButton->setProperty("qtoxScaleBaseIcon", QSize(22,22));

    Style::setScaledFont(headerLabel, Style::getFont(Style::Font::BigBold));

    // 返回按钮：图标直接绘制（普通灰圆底 + 悬停绿色圆底），通过 eventFilter
    // 在 Enter/Leave 时切换，避免透明底或字符 glyph 在各主题下不可见的问题
    backButton->setStyleSheet(QStringLiteral("QPushButton { border: none; background: transparent; }"));

    const bool lightBg = Style::isLightColor(bgColor);
    // 普通态：浅底主题用浅灰圆、深底主题用深灰圆（始终与窗口底色区分）
    const QColor chipColor = lightBg ? QColor(0xE4, 0xE4, 0xE6) : QColor(0x33, 0x35, 0x3B);
    // 箭头：与图纸对比的深/浅色，保证在芯片上可见
    const QColor arrowColor = lightBg ? QColor(0x30, 0x30, 0x30) : QColor(0xE6, 0xE6, 0xE6);
    // 悬停态：强调色（绿色）圆底，箭头用其上的深/浅对比色
    QColor hoverColor = activeBg;
    const QColor hoverArrow = Style::isLightColor(hoverColor) ? QColor(30, 30, 30) : QColor(245, 245, 245);

    backIcon = renderBackIcon(chipColor, arrowColor);
    backIconHover = renderBackIcon(hoverColor, hoverArrow);
    backButton->setIcon(backIcon);
    backButton->setIconSize(QSize(qRound(22*Style::uiScaleFactor()), qRound(22*Style::uiScaleFactor())));
}

QPixmap RelayNodeDialog::renderBackIcon(const QColor& chip, const QColor& arrow) const
{
    const qreal scale = Style::uiScaleFactor();
    const qreal dpr = backButton->devicePixelRatioF();
    const int side = qRound(22*scale);
    QPixmap pix(qRound(side*dpr), qRound(side*dpr));
    pix.setDevicePixelRatio(dpr);
    pix.fill(Qt::transparent);
    QPainter pa(&pix);
    pa.scale(side/22.0, side/22.0);
    pa.setRenderHint(QPainter::Antialiasing);
    pa.setPen(Qt::NoPen);
    pa.setBrush(chip);
    pa.drawEllipse(QRectF(0, 0, 22, 22));
    pa.setPen(QPen(arrow, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    // 左向箭头：居中折线
    pa.drawLine(QPointF(13.5, 5.5), QPointF(7.5, 11.0));
    pa.drawLine(QPointF(7.5, 11.0), QPointF(13.5, 16.5));
    pa.end();
    return QPixmap(pix);
}

bool RelayNodeDialog::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == backButton) {
        if (event->type() == QEvent::Enter) {
            backButton->setIcon(backIconHover);
            backButton->setIconSize(QSize(qRound(22*Style::uiScaleFactor()), qRound(22*Style::uiScaleFactor())));
        } else if (event->type() == QEvent::Leave) {
            backButton->setIcon(backIcon);
            backButton->setIconSize(QSize(qRound(22*Style::uiScaleFactor()), qRound(22*Style::uiScaleFactor())));
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool RelayNodeDialog::isShown() const
{
    if (isVisible()) {
        if (QWidget* w = window(); w && w->windowHandle()) {
            w->windowHandle()->alert(0);
        }
        return true;
    }

    return false;
}

void RelayNodeDialog::show(ContentLayout* contentLayout)
{
    contentLayout->mainContent->layout()->addWidget(this);
    QWidget::show();
    // 【自定义修改】国家分组默认折叠，用户点击后再展开
}

QTreeWidgetItem* RelayNodeDialog::createCountryGroup(const QString& countryCode, int totalNodes, int tcpNodes, bool expanded)
{
    auto name = countryName(countryCode);
    auto label = QStringLiteral("%1 (%2)").arg(name, countryCode);
    auto* item = new QTreeWidgetItem({QString(), label});
    item->setText(ColTcpPorts, tr("TCP：%1/%2").arg(tcpNodes).arg(totalNodes));
    int idx = tcpNodes > 0 ? 0 : (totalNodes > 0 ? 1 : 2);
    item->setData(ColStatus, Qt::UserRole, idx);
    item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    item->setExpanded(expanded);
    auto f = item->font(1);
    f.setBold(true);
    item->setFont(1, f);
    item->setFont(ColTcpPorts, f);
    return item;
}

QTreeWidgetItem* RelayNodeDialog::createNodeItem(const RelayNodeInfo& node)
{
    auto* item = new QTreeWidgetItem();
    auto iconIdx = statusIconIndex(node);
    item->setData(ColStatus, Qt::UserRole, iconIdx);
    item->setText(ColMaintainer, node.maintainer);
    item->setText(ColLocation, countryName(node.location));
    auto portsStr = QStringList();
    for (auto p : node.tcpPorts) portsStr << QString::number(p);
    item->setText(ColTcpPorts, portsStr.join(", "));
    item->setText(ColVersion, node.version);

    return item;
}

RelayNodeInfo RelayNodeDialog::parseNode(const QJsonValue& val)
{
    RelayNodeInfo info;
    auto obj = val.toObject();
    info.ipv4 = obj["ipv4"].toString();
    info.ipv6 = obj["ipv6"].toString();
    info.port = obj["port"].toInt();
    for (const auto& p : obj["tcp_ports"].toArray()) info.tcpPorts.append(p.toInt());
    info.publicKey = obj["public_key"].toString();
    info.maintainer = obj["maintainer"].toString();
    info.location = obj["location"].toString();
    info.statusUdp = obj["status_udp"].toBool();
    info.statusTcp = obj["status_tcp"].toBool();
    info.version = obj["version"].toString();
    info.motd = obj["motd"].toString();
    return info;
}

QString RelayNodeDialog::countryName(const QString& code)
{
    static const QMap<QString, QString> names = {
        {"US", tr("美国")}, {"DE", tr("德国")},
        {"CA", tr("加拿大")}, {"NL", tr("荷兰")},
        {"RU", tr("俄罗斯")}, {"RO", tr("罗马尼亚")},
        {"PL", tr("波兰")}, {"FI", tr("芬兰")},
        {"SG", tr("新加坡")}, {"CN", tr("中国")},
        {"TW", tr("台湾")}, {"TH", tr("泰国")},
        {"EG", tr("埃及")}, {"LU", tr("卢森堡")},
        {"EE", tr("爱沙尼亚")}, {"MD", tr("摩尔多瓦")},
        {"FR", tr("法国")}, {"AE", tr("阿联酋")}, {"BR", tr("巴西")},
    };
    return names.value(code, code);
}

int RelayNodeDialog::statusIconIndex(const RelayNodeInfo& node) const
{
    if (node.statusTcp) return 0;
    if (node.statusUdp) return 1;
    return 2;
}
