/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "genericchatroomwidget.h"

#include "maskablepixmapwidget.h"

#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/persistence/settings.h"
#include "src/widget/style.h"
#include "src/widget/tool/avatarflashdriver.h"
#include "src/widget/tool/statusdotstyle.h"
#include "src/widget/tool/croppinglabel.h"

#include <QBoxLayout>
#include <QColor>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

namespace {
// 好友、群聊条目共用；仅在确实有人输入且条目可见时运行。
class SidebarTypingIndicator final : public QObject
{
public:
    explicit SidebarTypingIndicator(GenericChatroomWidget& owner)
        : QObject(&owner), row(owner)
    {
        setObjectName(QStringLiteral("sidebarTypingIndicator"));
        timer.setInterval(400);
        connect(&timer, &QTimer::timeout, this, [this] {
            phase = (phase + 1) % 3;
            render();
        });
        row.installEventFilter(this);
        connect(&row, &GenericChatroomWidget::avatarOnlyChanged, this,
                [this] { syncTimer(); });
    }
    void setActive(bool enabled)
    {
        if (active == enabled) return;
        active = enabled;
        phase = 0;
        render();
        syncTimer();
    }
protected:
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide)
            syncTimer();
        return false;
    }
private:
    void syncTimer()
    {
        if (active && row.isVisible() && !row.isAvatarOnly()) timer.start();
        else timer.stop();
    }
    void render()
    {
        row.setStatusMessageOverride(active
            ? GenericChatroomWidget::tr("正在输入%1").arg(QString(phase + 1, QLatin1Char('.')))
            : QString());
    }
    GenericChatroomWidget& row;
    QTimer timer;
    bool active = false;
    int phase = 0;
};
}

void GenericChatroomWidget::setTypingIndicatorActive(bool active)
{
    auto* indicator = static_cast<SidebarTypingIndicator*>(
        findChild<QObject*>(QStringLiteral("sidebarTypingIndicator"), Qt::FindDirectChildrenOnly));
    if (!indicator && active) indicator = new SidebarTypingIndicator(*this);
    if (indicator) indicator->setActive(active);
}

GenericChatroomWidget::GenericChatroomWidget(bool compact_, Settings& settings_, Style& style_,
                                             QWidget* parent)
    : GenericChatItemWidget(compact_, style_, parent)
    , active{false}
    , settings{settings_}
    , style{style_}
{
    // avatar
    QSize size;
    if (isCompact())
        size = QSize(22, 22);
    else
        size = QSize(40, 40);

    avatar = new MaskablePixmapWidget(this, size, ":/img/avatar_mask.svg");

    // status text
    statusMessageLabel = new CroppingLabel(this);
    statusMessageLabel->setTextFormat(Qt::PlainText);
    statusMessageLabel->setForegroundRole(QPalette::WindowText);
    statusMessageLabel->setObjectName("statusMessageLabelObj");

    nameLabel->setForegroundRole(QPalette::WindowText);
    nameLabel->setObjectName("nameLabelObj");

    connect(&settings, &Settings::compactLayoutChanged, this, &GenericChatroomWidget::compactChange);
    connect(&settings, &Settings::notifyChanged, this, [this](bool enabled) {
        if (!enabled) {
            stopEventBlink();
            setAvatarBlinkEnabled(false);
        }
    });

    setAutoFillBackground(true);
    reloadTheme();

    compactChange(isCompact());
}

/* 【自定义】销毁前退出闪动订阅，避免公用驱动残留计数 */
GenericChatroomWidget::~GenericChatroomWidget()
{
    setAvatarBlinkEnabled(false);
}

bool GenericChatroomWidget::eventFilter(QObject* object, QEvent* event)
{
    std::ignore = object;
    std::ignore = event;
    return true; // Disable all events.
}

void GenericChatroomWidget::compactChange(bool _compact)
{
    if (!isCompact()) {
        delete textLayout; // has to be first, deleted by layout
        textLayout = nullptr;  // 【修复】置空，避免悬挂指针
    }

    setCompact(avatarOnly_ ? false : _compact);

    delete mainLayout;
    mainLayout = nullptr;  // 【修复】置空，避免悬挂指针

    mainLayout = new QHBoxLayout;
    textLayout = new QVBoxLayout;

    setLayout(mainLayout);
    mainLayout->setSpacing(0);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    textLayout->setSpacing(0);
    textLayout->setContentsMargins(0, 0, 0, 0);
    setLayoutDirection(Qt::LeftToRight); // parent might have set Qt::RightToLeft

    if (avatarOnly_) {
        delete textLayout;
        textLayout = nullptr;
        nameLabel->hide();
        statusMessageLabel->hide();
        prepareAvatarOverlay(40);
        mainLayout->addStretch();
        mainLayout->addWidget(avatarOverlay, 0, Qt::AlignCenter);
        mainLayout->addStretch();
        applyUiScale();
        setToolTip(getTitle());
        return;
    }
    nameLabel->show();
    statusMessageLabel->show();

    // avatar
    if (isCompact()) {
        // 【自定义】从头像叠加容器里归位：头像直接放回条目，状态圆点放回行尾
        if (avatarOverlay != nullptr) {
            avatar->setParent(this);
            statusPic.setParent(this);
            // 【修复】切到紧凑模式时隐藏空头像容器，避免其残留遮挡或污染非紧凑布局
            avatarOverlay->hide();
        }
        delete textLayout; // Not needed
        textLayout = nullptr;  // 【修复】置空，避免悬挂指针
        setFixedHeight(25);
        avatar->setSize(QSize(22, 22));
        mainLayout->addSpacing(18);
        mainLayout->addWidget(avatar);
        mainLayout->addSpacing(5);
        mainLayout->addWidget(nameLabel);
        mainLayout->addWidget(statusMessageLabel);
        mainLayout->addSpacing(5);
        mainLayout->addWidget(&statusPic);
        mainLayout->addSpacing(5);
        mainLayout->activate();
        QFont statusFont = Style::getFont(Style::Font::Small);
        statusFont.setFamily(QStringLiteral("Microsoft YaHei"));  // 【自定义】侧栏状态文字改用微软雅黑
        Style::setScaledFont(statusMessageLabel, statusFont);
        QFont nameFont = Style::getFont(Style::Font::Medium);
        nameFont.setFamily(QStringLiteral("Microsoft YaHei"));     // 【自定义】侧栏名称改用微软雅黑
        nameFont.setWeight(QFont::DemiBold);                       // 【自定义】加粗，避免雅黑正常字重显细
        Style::setScaledFont(nameLabel, nameFont);
    } else {
#ifdef Q_OS_ANDROID
        // Android 触摸友好：大头像+大行高+大字号
        setFixedHeight(76);
        avatar->setSize(QSize(52, 52));
        textLayout->setSpacing(2);
        mainLayout->setContentsMargins(12, 6, 12, 6);
        mainLayout->setSpacing(12);
#else
        // 【自定义】Signal 风格：头像放大、行高加大，状态圆点叠到头像右下角
        setFixedHeight(54);
        avatar->setSize(QSize(40, 40));
        textLayout->setSpacing(2);
        mainLayout->setContentsMargins(8, 6, 8, 6);
        mainLayout->setSpacing(8);

        // 头像容器：承载头像 + 状态圆点，圆点绝对定位于右下角
        prepareAvatarOverlay(40);
#endif
        textLayout->addStretch();
        textLayout->addWidget(nameLabel);
        textLayout->addWidget(statusMessageLabel);
        textLayout->addStretch();
        // 【自定义】侧栏好友条目的名称/状态统一改用微软雅黑（此前仅紧凑模式生效）
        QFont nameFont = Style::getFont(Style::Font::Medium);
        nameFont.setFamily(QStringLiteral("Microsoft YaHei"));
        nameFont.setWeight(QFont::DemiBold);                       // 【自定义】加粗，避免雅黑正常字重显细
        Style::setScaledFont(nameLabel, nameFont);
        QFont statusFont = Style::getFont(Style::Font::Small);
        statusFont.setFamily(QStringLiteral("Microsoft YaHei"));
        Style::setScaledFont(statusMessageLabel, statusFont);
#ifndef Q_OS_ANDROID
        // 【自定义】头像贴左缘（去掉此前 20px 空档，Signal 风格靠左贴边）
        mainLayout->addSpacing(2);
#endif
        // 【自定义】非紧凑模式：头像带状态圆点叠加容器（Android 仍直接加头像）
#ifdef Q_OS_ANDROID
        mainLayout->addWidget(avatar);
#else
        mainLayout->addWidget(avatarOverlay);
#endif
#ifndef Q_OS_ANDROID
        mainLayout->addSpacing(10);
#endif
        // 【自定义修复】非紧凑模式文字列拉伸系数 1：状态备注文字横贯整条条目完整显示，
        // 不再被窄宽度省略号截断（右侧空白被正确利用）；文字列仍受右侧间距/边距约束，不越出选中胶囊圆角区域。
        mainLayout->addLayout(textLayout, 1);
#ifndef Q_OS_ANDROID
        mainLayout->addSpacing(10);
#endif
#ifdef Q_OS_ANDROID
        mainLayout->addWidget(&statusPic);
#endif
        mainLayout->addStretch();
#ifdef Q_OS_ANDROID
        mainLayout->addSpacing(8);
        {
            QFont sf = Style::getFont(Style::Font::Medium);
            sf.setFamily(QStringLiteral("Microsoft YaHei"));
            Style::setScaledFont(statusMessageLabel, sf);
            QFont nf = Style::getFont(Style::Font::Big);
            nf.setFamily(QStringLiteral("Microsoft YaHei"));
            Style::setScaledFont(nameLabel, nf);
        }
#else
        mainLayout->addSpacing(10);
        mainLayout->activate();
        {
            QFont sf = Style::getFont(Style::Font::Medium);
            sf.setFamily(QStringLiteral("Microsoft YaHei"));   // 【自定义】微软雅黑
            Style::setScaledFont(statusMessageLabel, sf);
            QFont nf = Style::getFont(Style::Font::Big);
            nf.setFamily(QStringLiteral("Microsoft YaHei"));   // 【自定义】微软雅黑
            nf.setWeight(QFont::DemiBold);                     // 【自定义】加粗，避免雅黑正常字重显细
            Style::setScaledFont(nameLabel, nf);
        }
#endif
    }
#ifdef Q_OS_ANDROID
    mainLayout->activate();
#endif

    // 【自定义修复】紧凑/非紧凑切换后，状态圆点必须按新模式尺寸重画：
    // 否则 statusPic 里还是切换前尺寸的旧圆点（紧凑切来显得大、切回还停留在旧尺寸）。
    // 正在闪烁（来消息/群提醒）时用闪烁色保持脉冲；其余用最近一次自绘颜色。
    if (lastStatusDotColor.isValid()) {
        if (blinkTimer != nullptr && blinkTimer->isActive()) {
            setStatusDot(eventBlinkColor);
        } else {
            setStatusDot(lastStatusDotColor);
        }
    }
    applyUiScale();
}

/* 【自定义】自绘实心圆状态灯：直接画透明背景上的实心圆，显示必然为正圆 */
void GenericChatroomWidget::setStatusDotForStatus(Status::Status status)
{
    /* 【自定义】按状态画状态灯：颜色与形状同时由状态决定，
     * 这样忙碌与离线（都是红色）才能区分开。
     * 规则集中在 StatusDot 组件，好友列表/分组/联系人弹窗共用一份定义。 */
    lastStatus = status;
    setStatusDot(StatusDot::colorFor(status));
}

void GenericChatroomWidget::setStatusDot(const QColor& color)
{
    lastStatusDotColor = color; // 【自定义修复】记录最近一次自绘圆点的颜色，紧凑/非紧凑切换时按新模式重画
    const int d = qMax(1, qRound((isCompact() ? 10 : 11) * Style::uiScaleFactor()));
    /* 【自定义】状态灯样式统一交给 StatusDot 组件绘制。
     * 忙碌与离线都是红色，此前这里只按颜色画实心圆，两者外观完全一样、
     * 无法分辨。改为按状态绘制：忙碌=红点加中间横杠，离线=纯红实心。
     * 本函数只拿到颜色、拿不到状态，因此走"颜色+形状"两个通道：
     * 颜色仍用于来消息闪烁等无状态场景，形状由 setStatusDotForStatus 提供。 */
    QPixmap pm(d, d);
    pm.fill(Qt::transparent);
    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(QRectF(0.5, 0.5, d - 1.0, d - 1.0));
    // 若当前处于忙碌态，补画中间横杠（红色圆点与离线实心圆据此区分）
    if (lastStatus == Status::Status::Busy) {
        painter.setPen(QPen(Qt::white, qMax(1.0, d * 0.14)));
        const QRectF dot(0.5, 0.5, d - 1.0, d - 1.0);
        const qreal half = dot.width() * 0.58 / 2.0;
        painter.drawLine(QPointF(dot.center().x() - half, dot.center().y()),
                         QPointF(dot.center().x() + half, dot.center().y()));
    }
    painter.end();
    statusPic.setPixmap(pm);
    statusPic.setMargin(0);
    statusPic.setFixedSize(d, d);
    statusPic.setAlignment(Qt::AlignCenter);
    if (!isCompact()) {
        alignStatusPic();
    }
}

/* 【自定义】状态圆点贴到头像右下角：仅对齐定位，不做缩放（图已按最终尺寸自绘） */
void GenericChatroomWidget::alignStatusPic()
{
    if (isCompact() || avatarOverlay == nullptr) {
        return;
    }
    statusPic.move(avatarOverlay->width() - statusPic.width(),
                   avatarOverlay->height() - statusPic.height());
    statusPic.raise();
}

/* 【自定义】开始来消息状态灯突兀闪：0.6s 高亮 / 0.6s 暗淡循环，直到 stopEventBlink */
void GenericChatroomWidget::startEventBlink(const QColor& color)
{
    if (!settings.getNotify()) {
        stopEventBlink();
        return;
    }
    if (blinkTimer == nullptr) {
        blinkTimer = new QTimer(this);
        blinkTimer->setInterval(600);
        connect(blinkTimer, &QTimer::timeout, this, &GenericChatroomWidget::blinkTick);
    }
    eventBlinkColor = color;
    blinkStage = true;
    setStatusDot(color);
    blinkTimer->start();
}

/* 【自定义】停止状态灯闪烁，恢复静态 */
void GenericChatroomWidget::stopEventBlink()
{
    if (blinkTimer != nullptr && blinkTimer->isActive()) {
        blinkTimer->stop();
    }
    blinkStage = false;
}

/* 【自定义】闪烁定时器触发：交替绘制亮/暗两档实心圆 */
void GenericChatroomWidget::blinkTick()
{
    blinkStage = !blinkStage;
    QColor c = eventBlinkColor;
    c.setAlpha(blinkStage ? 255 : 70);
    setStatusDot(c);
}

/* 【自定义】状态圆点改变后刷新叠加定位（非紧凑叠到头像右下角时） */
void GenericChatroomWidget::repositionStatusOverlay()
{
    alignStatusPic();
}

bool GenericChatroomWidget::isActive() const
{
    return active;
}

void GenericChatroomWidget::setActive(bool _active)
{
    active = _active;

    setProperty("active", active);
    nameLabel->setProperty("active", active);
    statusMessageLabel->setProperty("active", active);
    Style::repolish(this);
    update();

    // 【自定义】激活状态变化会改变"要不要提醒"，统一在此刷新头像闪动
    refreshAvatarBlink();
}

/* 【自定义】统一设置侧栏头像并保存正常态：闪动亮相与停止恢复都以它为底图 */
void GenericChatroomWidget::setAvatarPixmap(const QPixmap& p)
{
    avatarNormal_ = p;
    if (avatar != nullptr) {
        avatar->setPixmap(p);
    }

    // 闪动进行中换图：立即按当前相位重绘，保证暗相不漏、亮相不残留
    if (avatarBlinking_) {
        onAvatarFlashPhase(AvatarFlashDriver::instance().bright());
    }
}

/* 【自定义】按当前未读数与激活状态刷新头像闪动：有未读且会话未激活才闪 */
void GenericChatroomWidget::refreshAvatarBlink()
{
    int unread = 0;
    if (const Friend* f = getFriend()) {
        unread = f->getUnreadMessages();
    } else if (Conference* c = getConference()) {
        unread = c->getUnreadMessages();
    }

    setAvatarBlinkEnabled(unread > 0 && !active);
}

/* 【自定义】头像闪动启停：与托盘闪动共用 AvatarFlashDriver 的节拍，只订阅/退订 */
void GenericChatroomWidget::setAvatarBlinkEnabled(bool enabled)
{
    enabled = enabled && settings.getNotify();
    if (enabled) {
        if (const auto* f = getFriend())
            enabled = !settings.isFriendMuted(f->getPublicKey().toString());
        else if (const auto* c = getConference())
            enabled = !settings.isConferenceMuted(c->getPersistentId().toString());
    }
    if (enabled == avatarBlinking_) {
        return;
    }

    auto& driver = AvatarFlashDriver::instance();
    if (enabled) {
        if (avatarNormal_.isNull() || avatar == nullptr) {
            return; // 理论兜底：正常时序底图总在未读评估之前就绪
        }
        avatarBlinking_ = true;
        connect(&driver, &AvatarFlashDriver::phaseChanged, this,
                &GenericChatroomWidget::onAvatarFlashPhase);
        driver.retain();
        onAvatarFlashPhase(driver.bright()); // 先同步驱动器当前相位
    } else {
        avatarBlinking_ = false;
        disconnect(&driver, &AvatarFlashDriver::phaseChanged, this,
                   &GenericChatroomWidget::onAvatarFlashPhase);
        driver.release();
        if (avatar != nullptr && !avatarNormal_.isNull()) {
            avatar->setPixmap(avatarNormal_); // 恢复正常头像
        }
    }
}

/* 【自定义】驱动器相位回调：亮相=正常头像，暗相=半透明头像（保留圆形蒙版） */
void GenericChatroomWidget::onAvatarFlashPhase(bool bright)
{
    if (!avatarBlinking_ || avatar == nullptr || avatarNormal_.isNull()) {
        return;
    }

    if (bright) {
        avatar->setPixmap(avatarNormal_);
        return;
    }

    QPixmap faded = avatarNormal_;
    QPainter painter(&faded);
    // 目标外合成：只降低已有像素的不透明度（约 1/3），颜色与形状都不变
    painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    painter.fillRect(faded.rect(), QColor(0, 0, 0, 85));
    painter.end();
    avatar->setPixmap(faded);
}

void GenericChatroomWidget::setName(const QString& name)
{
    nameLabel->setText(name);
    if (avatarOnly_) setToolTip(getTitle());
}

void GenericChatroomWidget::prepareAvatarOverlay(int side)
{
    if (!avatarOverlay) {
        avatarOverlay = new QWidget(this);
        avatarOverlay->setObjectName(QStringLiteral("avatarOverlay"));
        avatarOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    avatarOverlay->setParent(this);
    avatarOverlay->setFixedSize(side, side);
    avatarOverlay->show();
    avatar->setParent(avatarOverlay);
    avatar->setGeometry(0, 0, side, side);
    avatar->show();
    statusPic.setParent(avatarOverlay);
    statusPic.show();
    alignStatusPic();
}

void GenericChatroomWidget::setAvatarOnly(bool enabled)
{
    if (avatarOnly_ == enabled) return;
    if (enabled) regularToolTip_ = toolTip();
    avatarOnly_ = enabled;
    compactChange(settings.getCompactLayout());
    if (!enabled) setToolTip(regularToolTip_);
    emit avatarOnlyChanged(enabled);
    updateGeometry();
}

void GenericChatroomWidget::setStatusMsg(const QString& status)
{
    normalStatusMessage = status;
    refreshStatusMessage();
}

void GenericChatroomWidget::setStatusMessageOverride(const QString& status)
{
    statusMessageOverride = status;
    refreshStatusMessage();
}

void GenericChatroomWidget::refreshStatusMessage()
{
    const bool emphasized = !statusMessageOverride.isEmpty();
    if (statusMessageLabel->property("statusEmphasized").toBool() != emphasized) {
        statusMessageLabel->setProperty("statusEmphasized", emphasized);
        Style::repolish(statusMessageLabel);
    }
    statusMessageLabel->setText(emphasized ? statusMessageOverride : normalStatusMessage);
}

QString GenericChatroomWidget::getStatusMsg() const
{
    return normalStatusMessage;
}

QString GenericChatroomWidget::getTitle() const
{
    QString title = getName();

    if (!getStatusString().isNull())
        title += QStringLiteral(" (") + getStatusString() + QStringLiteral(")");

    return title;
}

void GenericChatroomWidget::reloadTheme()
{
    setStyleSheet(style.getStylesheet("genericChatRoomWidget/genericChatRoomWidget.qss", settings)
#ifdef Q_OS_ANDROID
                 // Android 触摸友好：圆角、大触摸目标、分割线
                 + QStringLiteral(R"(
                    GenericChatroomWidget {
                        border-radius: 12px;
                        margin: 2px 8px;
                        min-height: 72px;
                    }
                    CroppingLabel#nameLabelObj {
                        font-size: 16px;
                    }
                    CroppingLabel#statusMessageLabelObj {
                        font-size: 13px;
                    }
                 )")
#endif
    );

    // 【自定义】全局界面大小：名称/状态字体在 compactChange 里用 setFont 硬设过（微软雅黑等），
    // 仅重设 stylesheet 不会更新 C++ 层字体，这里按新档位重新应用，保证运行时切换生效
    if (isCompact()) {
        QFont statusFont = Style::getFont(Style::Font::Small);
        statusFont.setFamily(QStringLiteral("Microsoft YaHei"));
        Style::setScaledFont(statusMessageLabel, statusFont);
        QFont nameFont = Style::getFont(Style::Font::Medium);
        nameFont.setFamily(QStringLiteral("Microsoft YaHei"));
        nameFont.setWeight(QFont::DemiBold);
        Style::setScaledFont(nameLabel, nameFont);
#ifdef Q_OS_ANDROID
    } else {
        QFont sf = Style::getFont(Style::Font::Medium);
        sf.setFamily(QStringLiteral("Microsoft YaHei"));
        Style::setScaledFont(statusMessageLabel, sf);
        QFont nf = Style::getFont(Style::Font::Big);
        nf.setFamily(QStringLiteral("Microsoft YaHei"));
        Style::setScaledFont(nameLabel, nf);
    }
#else
    } else {
        QFont sf = Style::getFont(Style::Font::Medium);
        sf.setFamily(QStringLiteral("Microsoft YaHei"));
        Style::setScaledFont(statusMessageLabel, sf);
        QFont nf = Style::getFont(Style::Font::Big);
        nf.setFamily(QStringLiteral("Microsoft YaHei"));
        nf.setWeight(QFont::DemiBold);
        Style::setScaledFont(nameLabel, nf);
    }
#endif
    applyUiScale();
}

void GenericChatroomWidget::activate()
{
    emit chatroomWidgetClicked(this);
}

void GenericChatroomWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        emit chatroomWidgetClicked(this);
    } else if (event->button() == Qt::MiddleButton) {
        emit middleMouseClicked();
    } else {
        event->ignore();
    }
}

void GenericChatroomWidget::enterEvent(QEnterEvent* event)
{
    std::ignore = event;
    hovered = true;
    update();
    if (!active)
        setBackgroundRole(QPalette::Highlight);
}

void GenericChatroomWidget::leaveEvent(QEvent* event)
{
    hovered = false;
    if (!active)
        setBackgroundRole(QPalette::Window);
    update();
    QWidget::leaveEvent(event);
}

/* 好友选中只保留背景；群聊继续沿用原来的强调弧线。 */
void GenericChatroomWidget::paintEvent(QPaintEvent* event)
{
    std::ignore = event;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), style.getColor(Style::ColorPalette::ThemeMedium));
    if (!active && !hovered) return;

    const qreal scale = Style::uiScaleFactor();
    const qreal inset = qMin(width() / 2.0, 2 * scale);
    const qreal pillHeight = qMin(qreal(height()) - 4 * scale,
                                  (isCompact() ? 23 : 46) * scale);
    if (pillHeight <= 0 || width() <= 2 * inset) return;
    const QRectF pill(inset, (height() - pillHeight) / 2,
                      width() - 2 * inset, pillHeight);
    const qreal radius = qMin(12 * scale, qMin(pill.height(), pill.width()) / 2);
    const QColor accent = style.expandHandleColor();
    QColor outline = accent;
    outline.setAlpha(85);
    painter.setPen(active ? QPen(outline, scale) : QPen(Qt::NoPen));
    painter.setBrush(isCompact() && !active
        ? style.getColor(Style::ColorPalette::ThemeLight) : capsuleColor(active));
    painter.drawRoundedRect(pill, radius, radius);
    if (active && getConference()) {
        const QRectF topCorner(pill.left(), pill.top(), 2 * radius, 2 * radius);
        const QRectF bottomCorner(pill.left(), pill.bottom() - 2 * radius, 2 * radius, 2 * radius);
        QPainterPath edge;
        edge.arcMoveTo(topCorner, 126);
        edge.arcTo(topCorner, 126, 54);
        edge.lineTo(pill.left(), pill.bottom() - radius);
        edge.arcTo(bottomCorner, 180, 54);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(accent, Style::selectionIndicatorWidth(), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(edge);
    }

}

QColor GenericChatroomWidget::capsuleColor(bool forActive) const
{
    // 每套主题独立配色：从 palette.ini 读取 highlightHover / highlightActive
    const QColor hoverColor = style.getColor(Style::ColorPalette::HighlightHover);
    const QColor activeColor = style.getColor(Style::ColorPalette::HighlightActive);
    if (forActive) {
        return activeColor.isValid() ? activeColor : QColor(58, 155, 255, 82);
    }
    return hoverColor.isValid() ? hoverColor : QColor(58, 155, 255, 45);
}

void GenericChatroomWidget::applyUiScale()
{
    if (avatarOnly_) {
        const qreal scale = Style::uiScaleFactor();
        const int side = qRound(40 * scale);
        setFixedHeight(qRound(56 * scale));
        avatarOverlay->setFixedSize(side, side);
        avatar->setSize(QSize(side, side));
        avatar->move(0, 0);
        mainLayout->setContentsMargins(0, qRound(8 * scale), 0, qRound(8 * scale));
        mainLayout->setSpacing(0);
        if (lastStatusDotColor.isValid()) setStatusDot(lastStatusDotColor);
        return;
    }
#ifndef Q_OS_ANDROID
    const qreal scale = Style::uiScaleFactor();
    const int avatarSide = qRound((isCompact() ? 22 : 40) * scale);
    setFixedHeight(qRound((isCompact() ? 25 : 54) * scale));
    avatar->setSize(QSize(avatarSide, avatarSide));
    if (!isCompact() && avatarOverlay) {
        avatarOverlay->setFixedSize(avatarSide, avatarSide);
        avatar->setGeometry(0, 0, avatarSide, avatarSide);
    }
    if (mainLayout && !isCompact()) {
        mainLayout->setContentsMargins(qRound(8 * scale), qRound(6 * scale),
                                       qRound(8 * scale), qRound(6 * scale));
        mainLayout->setSpacing(qRound(8 * scale));
    }
    if (textLayout) textLayout->setSpacing(qRound(2 * scale));
    if (lastStatusDotColor.isValid()) setStatusDot(lastStatusDotColor);
#endif
}
