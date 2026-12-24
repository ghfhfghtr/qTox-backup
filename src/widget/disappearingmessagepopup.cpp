#include "disappearingmessagepopup.h"

#include "src/persistence/settings.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/style.h"

#include <QFrame>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
const int TIMER_5MIN = 5;
const int TIMER_1HOUR = 60;
const int TIMER_12HOURS = 720;
const int TIMER_1DAY = 1440;
const int TIMER_1WEEK = 10080;
const int TIMER_2WEEKS = 20160;

// 从当前字体计算相对字号
int scaleFont(int base, float ratio)
{
    return qMax(10, static_cast<int>(base * ratio));
}
}

DisappearingMessagePopup::DisappearingMessagePopup(uint32_t friendId, Settings& settings,
                                                     Style& style, QWidget* parent)
    : QDialog(parent)
    , m_friendId(friendId)
    , m_settings(settings)
    , m_style(style)
{
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setObjectName("disappearingMessagePopup");
    setupUi();
    reloadTheme();
    m_style.applyToggleColors(this);
    loadSettings();
    connect(&m_style, &Style::themeReload, this, &DisappearingMessagePopup::reloadTheme);
}

void DisappearingMessagePopup::reloadTheme()
{
    m_style.applyToggleColors(this);
    // 重新计算字体并刷新样式
    const QFont baseFont = Style::getFont(Style::Font::Medium);
    const int baseSize = qRound(baseFont.pixelSize() / Style::uiScaleFactor());

    const QColor baseColor = m_style.getColor(Style::ColorPalette::GroundBase);
    const QColor textColor = m_style.getColor(Style::ColorPalette::MainText);
    const QColor inkColor = Style::readableTextColor(baseColor, textColor);
    const QColor borderColor = Style::themedBorder(baseColor);
    const QColor subTextColor = Style::readableTextColor(
        baseColor, m_style.getColor(Style::ColorPalette::StatusActive));
    const QColor accentColor = m_style.controlAccent(Style::ColorPalette::TransferGood);
    const QColor btnTextColor = Style::readableTextColor(accentColor, textColor);

    // 【自定义修改】弹窗圆角跟随全局界面风格（不再写死12px）
    const int popupRadius = Style::uiStyleRadius();
    m_container->setStyleSheet(QStringLiteral(
        "#popupContainer {"
        "  background-color: %1;"
        "  border-radius: %2px;"
        "  border: 1px solid %3;"
        "}"
    ).arg(baseColor.name()).arg(popupRadius).arg(borderColor.name()));

    m_titleLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2; padding: 4px 0;"
    ).arg(scaleFont(baseSize, 1.4f)).arg(inkColor.name()));

    m_catLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2; padding-top: 4px;"
    ).arg(scaleFont(baseSize, 1.2f)).arg(inkColor.name()));

    m_catDesc->setStyleSheet(QStringLiteral(
        "font-size: %1px; color: %2; padding-bottom: 2px;"
    ).arg(scaleFont(baseSize, 0.9f)).arg(subTextColor.name()));

    if (m_separator != nullptr) {
        m_separator->setStyleSheet(QStringLiteral("color: %1; max-height: 1px;").arg(borderColor.name()));
    }

    m_timerLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2; padding-top: 4px;"
    ).arg(scaleFont(baseSize, 1.2f)).arg(inkColor.name()));

    const QString radioStyle = Style::timerRadioStyle(
        scaleFont(baseSize, 1.1f), baseColor, textColor, accentColor);
    for (auto* radio : {m_timerNone, m_timer5min, m_timer1hour, m_timer12hours,
                        m_timer1day, m_timer1week, m_timer2weeks}) {
        radio->setStyleSheet(radioStyle);
    }

    m_okBtn->setStyleSheet(QStringLiteral(
        "QPushButton#okButton {"
        "  background-color: %1; color: %2;"
        "  border-radius: 16px; padding: 8px 32px;"
        "  font-size: %3px; font-weight: bold;"
        "  margin-top: 4px;"
        "}"
        "QPushButton#okButton:hover { background-color: %4; }"
    ).arg(accentColor.name(), btnTextColor.name())
     .arg(scaleFont(baseSize, 1.2f))
     .arg(accentColor.lighter(112).name()));

    Style::scaleUiTree(this);
    adjustSize();
}

void DisappearingMessagePopup::setupUi()
{
    auto* outerLayout = new QVBoxLayout(this);
    // 【自定义修改】留 1px 外边距，让容器边框在半透明窗口下完整显示
    outerLayout->setContentsMargins(1, 1, 1, 1);

    m_container = new QWidget;
    m_container->setObjectName("popupContainer");

    auto* containerLayout = new QVBoxLayout(m_container);
    containerLayout->setContentsMargins(12, 10, 12, 10);
    containerLayout->setSpacing(6);

    // 标题
    m_titleLabel = new QLabel(tr("阅后即焚消息"));
    m_titleLabel->setObjectName("popupTitle");
    m_titleLabel->setAlignment(Qt::AlignCenter);
    containerLayout->addWidget(m_titleLabel);

    // ── 第一栏 ──
    m_catLabel = new QLabel(tr("阅后即焚类别"));
    m_catLabel->setObjectName("sectionLabel");
    containerLayout->addWidget(m_catLabel);

    m_catDesc = new QLabel(tr("此设置适用于您在此会话中发送的消息"));
    m_catDesc->setObjectName("sectionDesc");
    m_catDesc->setWordWrap(true);
    containerLayout->addWidget(m_catDesc);

    // 总开关
    m_masterToggle = new ToggleSwitch(tr("启用阅后即焚消息"));
    containerLayout->addWidget(m_masterToggle);

    // 阅读后焚毁
    m_afterReadToggle = new ToggleSwitch(tr("单次查看（打开会话即焚毁，查看一次后消失）"));
    containerLayout->addWidget(m_afterReadToggle);

    // 发送后焚毁
    m_afterSendToggle = new ToggleSwitch(tr("发送后即焚（消息发送后将自动焚毁）"));
    containerLayout->addWidget(m_afterSendToggle);

    // ── 分隔线 ──
    m_separator = new QFrame;
    m_separator->setFrameShape(QFrame::HLine);
    containerLayout->addWidget(m_separator);

    // ── 第二栏：定时器 ──
    m_timerLabel = new QLabel(tr("计时器"));
    m_timerLabel->setObjectName("sectionLabel");
    containerLayout->addWidget(m_timerLabel);

    m_timerNone = new QRadioButton(tr("禁用"));
    m_timer5min = new QRadioButton(tr("5 分钟"));
    m_timer1hour = new QRadioButton(tr("1 小时"));
    m_timer12hours = new QRadioButton(tr("12 小时"));
    m_timer1day = new QRadioButton(tr("1 天"));
    m_timer1week = new QRadioButton(tr("1 周"));
    m_timer2weeks = new QRadioButton(tr("2 周"));
    for (auto* radio : {m_timerNone, m_timer5min, m_timer1hour, m_timer12hours,
                        m_timer1day, m_timer1week, m_timer2weeks}) {
        radio->setObjectName("circleRadio");
        containerLayout->addWidget(radio);
    }

    // ── 确定按钮 ──
    m_okBtn = new QPushButton(tr("确定"));
    m_okBtn->setObjectName("okButton");
    m_okBtn->setCursor(Qt::PointingHandCursor);
    connect(m_okBtn, &QPushButton::clicked, this, &DisappearingMessagePopup::onOKClicked);
    containerLayout->addWidget(m_okBtn, 0, Qt::AlignCenter);

    outerLayout->addWidget(m_container);

    connect(m_masterToggle, &QCheckBox::toggled, this, [this](bool checked) {
        m_afterReadToggle->setEnabled(checked);
        m_afterSendToggle->setEnabled(checked);
        m_timerNone->setEnabled(checked);
        m_timer5min->setEnabled(checked);
        m_timer1hour->setEnabled(checked);
        m_timer12hours->setEnabled(checked);
        m_timer1day->setEnabled(checked);
        m_timer1week->setEnabled(checked);
        m_timer2weeks->setEnabled(checked);
    });

    setLayout(outerLayout);

    adjustSize();
    setMinimumSize(size());
    setMaximumWidth(340);
}

void DisappearingMessagePopup::loadSettings()
{
    // 从设置加载当前好友的阅后即焚配置
    Settings::DisappearingMsgSettings s = m_settings.getDisappearingMsgSettings(m_friendId);
    m_masterToggle->setChecked(s.enabled);
    m_afterReadToggle->setChecked(s.afterRead);
    m_afterSendToggle->setChecked(s.afterSend);

    m_timerNone->setChecked(s.timerMinutes == 0 || s.timerMinutes < 0);
    m_timer5min->setChecked(s.timerMinutes == TIMER_5MIN);
    m_timer1hour->setChecked(s.timerMinutes == TIMER_1HOUR);
    m_timer12hours->setChecked(s.timerMinutes == TIMER_12HOURS);
    m_timer1day->setChecked(s.timerMinutes == TIMER_1DAY);
    m_timer1week->setChecked(s.timerMinutes == TIMER_1WEEK);

    // 根据总开关状态控制子选项可用性
    m_afterReadToggle->setEnabled(s.enabled);
    m_afterSendToggle->setEnabled(s.enabled);
    m_timerNone->setEnabled(s.enabled);
    m_timer5min->setEnabled(s.enabled);
    m_timer1hour->setEnabled(s.enabled);
    m_timer12hours->setEnabled(s.enabled);
    m_timer1day->setEnabled(s.enabled);
    m_timer1week->setEnabled(s.enabled);
    m_timer2weeks->setEnabled(s.enabled);
}

void DisappearingMessagePopup::saveSettings()
{
    // 收集当前界面上的选项值
    int timer = 0;
    if (m_timer5min->isChecked()) timer = TIMER_5MIN;
    else if (m_timer1hour->isChecked()) timer = TIMER_1HOUR;
    else if (m_timer12hours->isChecked()) timer = TIMER_12HOURS;
    else if (m_timer1day->isChecked()) timer = TIMER_1DAY;
    else if (m_timer1week->isChecked()) timer = TIMER_1WEEK;
    else if (m_timer2weeks->isChecked()) timer = TIMER_2WEEKS;

    Settings::DisappearingMsgSettings s;
    s.enabled = m_masterToggle->isChecked();
    s.afterRead = m_afterReadToggle->isChecked();
    s.afterSend = m_afterSendToggle->isChecked();
    s.timerMinutes = timer;

    // 保存到设置文件
    m_settings.setDisappearingMsgSettings(m_friendId, s);
}

void DisappearingMessagePopup::onOKClicked()
{
    saveSettings();  // 点确定才保存，否则丢弃
    accept();
}

void DisappearingMessagePopup::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragStartPos = event->globalPos() - frameGeometry().topLeft();
        m_dragging = true;
        event->accept();
    } else {
        QDialog::mousePressEvent(event);
    }
}

void DisappearingMessagePopup::mouseMoveEvent(QMouseEvent* event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPos() - m_dragStartPos);
        event->accept();
    } else {
        QDialog::mouseMoveEvent(event);
    }
}

void DisappearingMessagePopup::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_dragging) {
        m_dragging = false;
        event->accept();
    } else {
        QDialog::mouseReleaseEvent(event);
    }
}

void DisappearingMessagePopup::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::ActivationChange && !isActiveWindow()) {
        close();
    }
    QDialog::changeEvent(event);
}
