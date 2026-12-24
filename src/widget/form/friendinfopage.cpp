/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "friendinfopage.h"
#include "src/widget/tool/combopopuplayout.h"
#include <QMenu>
#include <QAction>
#include "src/widget/tool/chatbackgroundselector.h"


#include "src/chatlog/texturegenerator.h"
#include "src/model/friend.h"
#include "src/persistence/history.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/widget/contentlayout.h"
#include "src/widget/disappearingmessagepanel.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/popup.h"
#include "src/widget/roundedframe.h"
#include "src/widget/style.h"
#include "src/widget/tool/detailpagepresentation.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilesettings.h"
#endif

#include "src/widget/tool/identicon.h"

#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include "src/widget/tool/responsivepage.h"
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <QApplication>
#include <QPainter>

namespace {

class CircularIconButton : public QPushButton
{
public:
    CircularIconButton(const QString& text, const QColor& circle, const QColor& hover, const QColor& fg,
                       QWidget* parent = nullptr)
        : QPushButton(text, parent)
        , m_circle(circle)
        , m_hover(hover)
        , m_fg(fg)
    {
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QColor bg = underMouse() ? m_hover : m_circle;
        p.setBrush(bg);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0));

        QFont f = font();
        f.setPixelSize(18);
        f.setBold(true);
        p.setFont(f);
        p.setPen(m_fg);
        p.drawText(rect(), Qt::AlignCenter, text());
    }

private:
    QColor m_circle;
    QColor m_hover;
    QColor m_fg;
};

int scaleFont(int base, float ratio)
{
    return qMax(10, static_cast<int>(base * ratio));
}

QColor accentColor(Style& style)
{
    // 深色主题：本页所有强调色控件（免打扰/自动接收文件/自动接收群邀请/聊天锁等开关按钮、
    // 返回箭头、保存按钮等）统一用设置页开关按钮同款蓝；浅色主题保持原来的绿
    return style.accentOrOriginal(Style::ColorPalette::TransferGood);
}

} // namespace

FriendInfoPage::FriendInfoPage(Core&, Settings& settings_, Style& style_, Profile& profile_,
                               QWidget* parent)
    : QWidget(parent)
    , m_settings(settings_)
    , m_style(style_)
    , m_profile(profile_)
{
    buildUi();
    hide();

    m_style.connectThemeReload(this, [this] { reloadTheme(); });
    // 好友头像变化时刷新
    connect(&m_profile, &Profile::friendAvatarChanged, this,
            [this](const ToxPk& friendPk, const QPixmap&) {
        if (m_friend != nullptr && friendPk == m_friend->getPublicKey()) {
            refreshFriendInfo();
        }
    });
    // 好友免打扰列表变化时刷新开关状态
    connect(&m_settings, &Settings::mutedFriendPksChanged, this,
            [this](const QStringList&) { refreshMuteState(); });
    connect(&m_settings, &Settings::autoAcceptDirChanged, this,
            [this](const ToxPk& pk, const QString&) {
        if (m_friend != nullptr && pk == m_friend->getPublicKey()) {
            refreshAutoAccept();
        }
    });
    connect(&m_settings, &Settings::globalAutoAcceptDirChanged, this,
            [this](const QString&) { refreshAutoAccept(); });
    connect(&m_settings, &Settings::autoAcceptCallChanged, this,
            [this](const ToxPk& pk, IFriendSettings::AutoAcceptCallFlags) {
        if (m_friend != nullptr && pk == m_friend->getPublicKey()) {
            refreshAutoAccept();
        }
    });
    connect(&m_settings, &Settings::autoConferenceInviteChanged, this,
            [this](const ToxPk& pk, bool) {
        if (m_friend != nullptr && pk == m_friend->getPublicKey()) {
            refreshAutoAccept();
        }
    });
}

FriendInfoPage::~FriendInfoPage() = default;

bool FriendInfoPage::eventFilter(QObject* obj, QEvent* event)
{
    // 点击好友名称 → 修改备注名（本地别名，与侧栏改名行为一致）
    if (obj == m_titleLabel && event->type() == QEvent::MouseButtonRelease) {
        editAlias();
        return true;
    }
    return QWidget::eventFilter(obj, event);
}


void FriendInfoPage::buildUi()
{
    const QFont baseFont = m_settings.getChatMessageFont();
    const int baseSize = qRound((baseFont.pixelSize() > 0 ? baseFont.pixelSize() : baseFont.pointSize()) / Style::uiScaleFactor());

    const QColor baseColor = m_style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(baseColor);
    const QString scrollHandle = light ? QStringLiteral("#66404040") : QStringLiteral("#4dc8c8c8");
    const QString scrollHover = light ? QStringLiteral("#a0404040") : QStringLiteral("#80c8c8c8");
    const QString scrollPressed = light ? QStringLiteral("#cc404040") : QStringLiteral("#b3c8c8c8");
    const QString bgColor = baseColor.name();
    const QString cardBgColor = m_style.getColor(Style::ColorPalette::CardBackground).name();
    const QString textColor = m_style.getColor(Style::ColorPalette::MainText).name();
    const QString borderColor = m_style.getColor(Style::ColorPalette::CardBorder).name();
    const QString subTextColor = m_style.getColor(Style::ColorPalette::StatusActive).name();
    const QString greenColor = accentColor(m_style).name();
    const QString linkColor = m_style.getColor(Style::ColorPalette::Link).name();
    QColor hoverBase = m_style.getColor(Style::ColorPalette::CardBackground);
    hoverBase = hoverBase.lighter(108);
    const QString hoverBgColor = hoverBase.name();
    const int radius = Style::uiStyleRadius();

    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    // ── 顶部栏：返回按钮 + 头像 + 名称 + 免打扰 ──
    auto* topBar = new QWidget;
    topBar->setObjectName(QStringLiteral("friendInfoTopBar"));
    topBar->setStyleSheet(QStringLiteral(
        "#friendInfoTopBar {"
        "  background-color: %1;"
        "  border-bottom: 1px solid %2;"
        "}"
    ).arg(bgColor, borderColor));
    auto* topLayout = new QVBoxLayout(topBar);
    topLayout->setContentsMargins(12, 8, 12, 8);
    topLayout->setSpacing(4);

    auto* topRow = new QHBoxLayout;
    topRow->setSpacing(10);

    m_backButton = new CircularIconButton(QStringLiteral("<"), borderColor, greenColor, subTextColor, topBar);
    m_backButton->setFixedSize(28, 28);
#ifdef Q_OS_ANDROID
    m_backButton->hide();
#endif
    m_backButton->setToolTip(tr("返回聊天窗口"));
    connect(m_backButton, &QPushButton::clicked, this, &FriendInfoPage::backRequested);
    topRow->addWidget(m_backButton);

    // 好友头像
    m_avatarWidget = new MaskablePixmapWidget(this, QSize(48, 48), QStringLiteral(":/img/avatar_mask.svg"));
    topRow->addWidget(m_avatarWidget);

    m_titleLabel = new QLabel;
    m_titleLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_titleLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.3f)).arg(textColor));
    m_titleLabel->setCursor(Qt::PointingHandCursor);
    m_titleLabel->setToolTip(tr("点击修改备注"));
    m_titleLabel->installEventFilter(this);
    topRow->addWidget(m_titleLabel, 1);

    // 免打扰开关
    m_muteButton = new QPushButton(topBar);
    m_muteButton->setCheckable(true);
    m_muteButton->setCursor(Qt::PointingHandCursor);
    m_muteButton->setFixedHeight(30);
    m_muteButton->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: transparent; border: 1px solid %1; border-radius: 15px;"
        "  font-size: %2px; color: %3; padding: 0 10px;"
        "}"
        "QPushButton:checked { background: %4; color: #ffffff; border-color: %4; }"
    ).arg(borderColor, QString::number(scaleFont(baseSize, 0.9f)), textColor, greenColor));
    connect(m_muteButton, &QPushButton::clicked, this, &FriendInfoPage::toggleMute);
    topRow->addWidget(m_muteButton);
    topLayout->addLayout(topRow);

    outerLayout->addWidget(topBar);

    // ── 主体内容（可滚动） ──
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    ResponsivePage::apply(this, scroll);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background: transparent; border: none; }"
        "QScrollBar:vertical { width: 4px; background: transparent; margin: 0; }"
        "QScrollBar::handle:vertical { background: %1; min-height: 30px; border-radius: 2px; margin: 0; }"
        "QScrollBar::handle:vertical:hover { background: %2; }"
        "QScrollBar::handle:vertical:pressed { background: %3; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; background: transparent; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
    ).arg(scrollHandle, scrollHover, scrollPressed));

    auto* content = new QWidget;
    content->setStyleSheet(QStringLiteral("background: transparent;"));
    content->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(16, 16, 22, 16);
    contentLayout->setSpacing(12);

    // ── 自动接受区块 ──
    auto* autoFrame = new RoundedFrame;
    autoFrame->setColors(QColor(cardBgColor), QColor(borderColor), radius, 1);
    auto* autoLayout = new QVBoxLayout(autoFrame);
    autoLayout->setContentsMargins(12, 10, 12, 10);
    autoLayout->setSpacing(8);
    auto* autoTitle = new QLabel(tr("自动接收"), autoFrame);
    autoTitle->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.1f)).arg(textColor));
    autoLayout->addWidget(autoTitle);

    // 自动接受文件：开关 + 目录选择
    m_autoAcceptFileBtn = new QPushButton(tr("自动接收文件"), autoFrame);
    m_autoAcceptFileBtn->setCheckable(true);
    m_autoAcceptFileBtn->setCursor(Qt::PointingHandCursor);
    m_autoAcceptFileBtn->setFixedHeight(26);
    m_autoAcceptFileBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  text-align: left; background: transparent; color: %1;"
        "  border: 1px solid %2; border-radius: 13px;"
        "  font-size: %3px; padding: 4px 8px;"
        "}"
        "QPushButton:checked { background: %4; color: #ffffff; border-color: %4; }"
    ).arg(textColor, borderColor, QString::number(scaleFont(baseSize, 0.9f)), greenColor));
    connect(m_autoAcceptFileBtn, &QPushButton::clicked, this, [this] {
        if (m_friend == nullptr) {
            return;
        }
        QMenu menu(this);
        auto* choose = menu.addAction(tr("选择或更改专属接收目录"));
        auto* follow = menu.addAction(tr("跟随全局设置"));
        follow->setCheckable(true);
        follow->setChecked(m_settings.getAutoAcceptDir(m_friend->getPublicKey()).isEmpty());
        m_style.applyThemeToMenu(&menu);
        auto* selected = menu.exec(m_autoAcceptFileBtn->mapToGlobal(QPoint(0, m_autoAcceptFileBtn->height())));
        if (selected == choose) {
            selectSaveDir();
        } else if (selected == follow) {
            m_settings.setAutoAcceptDir(m_friend->getPublicKey(), QString());
        }
        refreshAutoAccept();
    });
    autoLayout->addWidget(m_autoAcceptFileBtn);

    auto* dirRow = new QHBoxLayout;
    dirRow->setSpacing(6);
    m_autoAcceptDirLabel = new QLabel;
    m_autoAcceptDirLabel->setWordWrap(true);
    m_autoAcceptDirLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; color: %2; background: transparent;"
    ).arg(scaleFont(baseSize, 0.85f)).arg(linkColor));
    dirRow->addWidget(m_autoAcceptDirLabel, 1);
    autoLayout->addLayout(dirRow);

    // 自动接受通话
    m_autoAcceptCallBox = new QComboBox(autoFrame);
    m_autoAcceptCallBox->setObjectName(QStringLiteral("friendAutoAcceptCall"));
    ComboPopupLayout::apply(m_autoAcceptCallBox, m_style);
    m_autoAcceptCallBox->addItem(tr("不自动接听通话"));
    m_autoAcceptCallBox->addItem(tr("自动接听语音通话"));
    m_autoAcceptCallBox->addItem(tr("自动接听视频通话"));
    m_autoAcceptCallBox->addItem(tr("自动接听语音和视频通话"));
    connect(m_autoAcceptCallBox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &FriendInfoPage::onAutoAcceptCallChanged);
    autoLayout->addWidget(m_autoAcceptCallBox);

    auto addSwitch = [&](const QString& label, auto slot) -> ToggleSwitch* {
        auto* sw = new ToggleSwitch(label, autoFrame);
        connect(sw, &ToggleSwitch::clicked, this, slot);
        autoLayout->addWidget(sw);
        return sw;
    };

    // 自动加入会议、远程控制信任、共享文件柜权限均使用左侧文字+右侧滑动开关
    m_autoConferenceInviteBtn = addSwitch(tr("自动加入群聊"), [this](bool checked) {
        onAutoConferenceInviteChanged(checked);
    });
    m_remoteControlTrustBtn = addSwitch(tr("允许该好友远程控制（免确认）"), [this](bool checked) {
        onRemoteControlTrustedChanged(checked);
    });
    m_sharedCabinetAllowBtn = addSwitch(tr("允许该好友访问共享文件柜"), [this](bool checked) {
        onSharedCabinetAllowedChanged(checked);
    });

    contentLayout->addWidget(autoFrame);

    // 聊天背景直接展开，单聊与群聊共用选择组件。
    auto* customFrame = new RoundedFrame;
    customFrame->setColors(QColor(cardBgColor), QColor(borderColor), radius, 1);
    auto* customLayout = new QVBoxLayout(customFrame);
    customLayout->setContentsMargins(12, 10, 12, 10);
    auto* customTitle = new QLabel(tr("聊天背景"), customFrame);
    customTitle->setStyleSheet(QStringLiteral("font-size: %1px; font-weight: bold; color: %2;")
                                  .arg(scaleFont(baseSize, 1.1f)).arg(textColor));
    customLayout->addWidget(customTitle);
    m_backgroundSelector = new ChatBackgroundSelector(m_style, customFrame);
    customLayout->addWidget(m_backgroundSelector);
    connect(m_backgroundSelector, &ChatBackgroundSelector::backgroundChanged, this,
            [this](const QString& path) {
        if (m_friend == nullptr) return;
        m_settings.setFriendChatBackground(m_friend->getPublicKey(), path);
        refreshCustomization();
    });
    contentLayout->addWidget(customFrame);

    // ── 聊天锁区块（【自定义】）──
    auto* lockFrame = new RoundedFrame;
    lockFrame->setColors(QColor(cardBgColor), QColor(borderColor), radius, 1);
    auto* lockLayout = new QVBoxLayout(lockFrame);
    lockLayout->setContentsMargins(12, 10, 12, 10);
    lockLayout->setSpacing(8);
    auto* lockTitle = new QLabel(tr("会话锁"), lockFrame);
    lockTitle->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.1f)).arg(textColor));
    lockLayout->addWidget(lockTitle);
    lockTitle->setToolTip(tr("启用后，打开这位好友的聊天窗口时需要输入密码；"
           "切换到其他会话再回来时，窗口会再次锁定。"));

    m_chatLockBtn = new QPushButton(tr("启用会话锁"), lockFrame);
    m_chatLockBtn->setCheckable(true);
    m_chatLockBtn->setCursor(Qt::PointingHandCursor);
    m_chatLockBtn->setFixedHeight(26);
    m_chatLockBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  text-align: left; background: transparent; color: %1;"
        "  border: 1px solid %2; border-radius: 13px;"
        "  font-size: %3px; padding: 4px 8px;"
        "}"
        "QPushButton:checked { background: %4; color: #ffffff; border-color: %4; }"
    ).arg(textColor, borderColor, QString::number(scaleFont(baseSize, 0.9f)), greenColor));
    connect(m_chatLockBtn, &QPushButton::clicked, this, &FriendInfoPage::toggleChatLock);
    lockLayout->addWidget(m_chatLockBtn);

    auto* lockRow = new QHBoxLayout;
    lockRow->setSpacing(6);
    m_chatLockStatusLabel = new QLabel;
    m_chatLockStatusLabel->setWordWrap(true);
    m_chatLockStatusLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; color: %2; background: transparent;"
    ).arg(scaleFont(baseSize, 0.85f)).arg(subTextColor));
    lockRow->addWidget(m_chatLockStatusLabel, 1);
    m_chatLockChangeBtn = new QPushButton(tr("更改密码"), lockFrame);
    m_chatLockChangeBtn->setCursor(Qt::PointingHandCursor);
    m_chatLockChangeBtn->setFixedHeight(24);
    m_chatLockChangeBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: %1; color: #ffffff; border: none; border-radius: 12px;"
        "  font-size: %2px; padding: 3px 10px;"
        "}"
    ).arg(greenColor, QString::number(scaleFont(baseSize, 0.85f))));
    connect(m_chatLockChangeBtn, &QPushButton::clicked, this, &FriendInfoPage::changeChatLockPassword);
    lockRow->addWidget(m_chatLockChangeBtn);
    lockLayout->addLayout(lockRow);

    contentLayout->addWidget(lockFrame);

    // ── 阅后即焚区块（【自定义】）──
    auto* selfDestructFrame = new RoundedFrame;
    selfDestructFrame->setColors(QColor(cardBgColor), QColor(borderColor), radius, 1);
    auto* selfDestructLayout = new QVBoxLayout(selfDestructFrame);
    selfDestructLayout->setContentsMargins(12, 10, 12, 10);
    selfDestructLayout->setSpacing(8);
    auto* selfDestructTitle = new QLabel(tr("阅后即焚"), selfDestructFrame);
    selfDestructTitle->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.1f)).arg(textColor));
    selfDestructLayout->addWidget(selfDestructTitle);
    selfDestructTitle->setToolTip(tr("设置你发送的消息在一段时间后、发送后或阅读一次后自动删除。"));

    m_selfDestructPanel = new DisappearingMessagePanel(m_settings, m_style, selfDestructFrame);
    m_selfDestructPanel->setFriendId(m_friend != nullptr ? m_friend->getId() : 0);
    selfDestructLayout->addWidget(m_selfDestructPanel);

    contentLayout->addWidget(selfDestructFrame);

    contentLayout->addStretch();

    scroll->setWidget(content);
    outerLayout->addWidget(scroll, 1);

    // ── 底部操作栏：清空聊天记录 / 删除好友 ──
    auto* bottomBar = new QWidget;
    bottomBar->setObjectName(QStringLiteral("friendInfoBottomBar"));
    bottomBar->setStyleSheet(QStringLiteral(
        "#friendInfoBottomBar {"
        "  background-color: %1;"
        "  border-top: 1px solid %2;"
        "}"
    ).arg(bgColor, borderColor));
    auto* bottomLayout = new QHBoxLayout(bottomBar);
    bottomLayout->setContentsMargins(12, 8, 12, 8);
    bottomLayout->setSpacing(8);

    m_clearHistoryBtn = new QPushButton(tr("清除聊天记录"));
    m_clearHistoryBtn->setCursor(Qt::PointingHandCursor);
    m_clearHistoryBtn->setFixedHeight(28);
    m_clearHistoryBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: transparent; color: %1; border: 1px solid %2; border-radius: 14px;"
        "  font-size: %3px; padding: 0 10px;"
        "}"
        "QPushButton:hover { background: %4; color: #ffffff; }"
    ).arg(textColor, borderColor, QString::number(scaleFont(baseSize, 0.9f)),
          m_style.getColor(Style::ColorPalette::StatusActive).name()));
    connect(m_clearHistoryBtn, &QPushButton::clicked, this, &FriendInfoPage::clearHistory);
    bottomLayout->addWidget(m_clearHistoryBtn);

    bottomLayout->addStretch();

    m_removeFriendBtn = new QPushButton(tr("删除好友"));
    m_removeFriendBtn->setCursor(Qt::PointingHandCursor);
    m_removeFriendBtn->setFixedHeight(28);
    m_removeFriendBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: transparent; color: %1; border: 1px solid %2; border-radius: 14px;"
        "  font-size: %3px; padding: 0 10px;"
        "}"
        "QPushButton:hover { background: %4; color: #ffffff; }"
    ).arg(m_style.getColor(Style::ColorPalette::TransferBad).name(), borderColor,
          QString::number(scaleFont(baseSize, 0.9f)),
          m_style.getColor(Style::ColorPalette::TransferBad).name()));
    connect(m_removeFriendBtn, &QPushButton::clicked, this, &FriendInfoPage::confirmRemoveFriend);
    bottomLayout->addWidget(m_removeFriendBtn);

    outerLayout->addWidget(bottomBar);
    DetailPagePresentation::compactSwitchDescriptions(this);
#ifdef Q_OS_ANDROID
    if (m_remoteControlTrustBtn) {
        m_remoteControlTrustBtn->hide();
    }
    for (auto* button : {m_muteButton, m_clearHistoryBtn, m_removeFriendBtn})
        MobileSettings::applyCapsuleButtonMetrics(button);
#endif
    m_style.applyToggleColors(this);
    Style::scaleUiTree(this);
}

void FriendInfoPage::setFriend(Friend* friend_)
{
    if (m_friend == friend_) {
        refreshAll();
        return;
    }
    if (m_friend != nullptr) {
        disconnect(m_friend, nullptr, this, nullptr);
    }
    m_friend = friend_;
    if (m_friend == nullptr) {
        return;
    }
    if (m_selfDestructPanel != nullptr) {
        m_selfDestructPanel->setFriendId(m_friend->getId());
    }

    connect(m_friend, &Friend::displayedNameChanged, this, &FriendInfoPage::refreshFriendInfo);

    refreshAll();
}

ToxPk FriendInfoPage::getFriendId() const
{
    if (m_friend == nullptr) {
        return ToxPk();
    }
    return m_friend->getPublicKey();
}

bool FriendInfoPage::isShown() const
{
    return isVisible();
}

void FriendInfoPage::show(ContentLayout* contentLayout)
{
    contentLayout->mainContent->layout()->addWidget(this);
    QWidget::show();
}

void FriendInfoPage::refreshAll()
{
    if (m_friend == nullptr) {
        return;
    }
    refreshFriendInfo();
    refreshMuteState();
    refreshAutoAccept();
    refreshCustomization();
    refreshChatLock();
    DetailPagePresentation::compactSwitchDescriptions(this);
    Style::scaleUiTree(this);
}

void FriendInfoPage::refreshFriendInfo()
{
    if (m_friend == nullptr) {
        return;
    }
    const ToxPk friendPk = m_friend->getPublicKey();
    m_titleLabel->setText(m_friend->getDisplayedName());
    const QPixmap avatar = m_profile.loadAvatar(friendPk, m_friend->getDisplayedName());
    m_avatarWidget->setPixmap(avatar);

}

void FriendInfoPage::refreshMuteState()
{
    if (m_friend == nullptr) {
        return;
    }
    const bool muted = m_settings.isFriendMuted(m_friend->getPublicKey().toString());
    m_muteButton->setChecked(muted);
    m_muteButton->setText(muted ? tr("免打扰") + QStringLiteral(" \u2714")
                                : tr("免打扰"));
}

void FriendInfoPage::refreshAutoAccept()
{
    if (m_friend == nullptr) {
        return;
    }
    const ToxPk pk = m_friend->getPublicKey();
    const QString dir = m_settings.getAutoAcceptDir(pk);
    m_autoAcceptFileBtn->setChecked(!dir.isEmpty());
    m_autoAcceptFileBtn->setText(dir.isEmpty() ? tr("自动接收文件：跟随全局") : tr("自动接收文件：专属目录"));
    m_autoAcceptDirLabel->setText(dir.isEmpty()
        ? tr("跟随全局设置：%1").arg(m_settings.getFileReceiveDirectory())
        : tr("专属接收目录：%1").arg(dir));

    const int flags = static_cast<int>(m_settings.getAutoAcceptCall(pk));
    const int index = (flags & 0x03);
    const QSignalBlocker blocker(m_autoAcceptCallBox);
    m_autoAcceptCallBox->setCurrentIndex(qBound(0, index, 3));

    m_autoConferenceInviteBtn->setChecked(m_settings.getAutoConferenceInvite(pk));
    if (m_remoteControlTrustBtn) {
        m_remoteControlTrustBtn->setChecked(m_settings.getRemoteControlTrusted(pk));
    }
    if (m_sharedCabinetAllowBtn) {
        m_sharedCabinetAllowBtn->setChecked(m_settings.getSharedCabinetAllowed(pk));
    }
}

void FriendInfoPage::editAlias()
{
    if (m_friend == nullptr) {
        return;
    }
    bool ok = false;
    const QString text = QInputDialog::getText(
        this, tr("修改备注"), tr("好友名称："),
        QLineEdit::Normal, m_friend->getDisplayedName(), &ok);
    if (ok && !text.trimmed().isEmpty()) {
        m_friend->setAlias(text.trimmed());
    }
}


void FriendInfoPage::toggleMute()
{
    if (m_friend == nullptr) {
        return;
    }
    QStringList muted = m_settings.getMutedFriendPks();
    const QString pkHex = m_friend->getPublicKey().toString();
    if (muted.contains(pkHex)) {
        muted.removeAll(pkHex);
    } else {
        muted.append(pkHex);
    }
    m_settings.setMutedFriendPks(muted);
}

void FriendInfoPage::onAutoAcceptCallChanged(int index)
{
    if (m_friend == nullptr) {
        return;
    }
    m_settings.setAutoAcceptCall(m_friend->getPublicKey(),
        IFriendSettings::AutoAcceptCallFlags{index});
}

void FriendInfoPage::onAutoConferenceInviteChanged(bool checked)
{
    if (m_friend == nullptr) {
        return;
    }
    m_settings.setAutoConferenceInvite(m_friend->getPublicKey(), checked);
}

void FriendInfoPage::onRemoteControlTrustedChanged(bool checked)
{
    if (m_friend == nullptr) {
        return;
    }
    m_settings.setRemoteControlTrusted(m_friend->getPublicKey(), checked);
}

void FriendInfoPage::onSharedCabinetAllowedChanged(bool checked)
{
    if (m_friend == nullptr) {
        return;
    }
    m_settings.setSharedCabinetAllowed(m_friend->getPublicKey(), checked);
}

void FriendInfoPage::selectSaveDir()
{
    if (m_friend == nullptr) {
        return;
    }
    const QString dir = Popup::getAutoAcceptDir(this, m_settings.getFileReceiveDirectory(m_friend->getPublicKey()));
    if (!dir.isEmpty()) {
        m_settings.setAutoAcceptDir(m_friend->getPublicKey(), dir);
    }
}

void FriendInfoPage::refreshChatLock()
{
    if (m_friend == nullptr) {
        return;
    }
    const bool enabled = m_settings.getChatLockEnabled(m_friend->getPublicKey());
    m_chatLockBtn->setChecked(enabled);
    m_chatLockBtn->setText(enabled ? tr("禁用会话锁")
                                   : tr("启用会话锁"));
    m_chatLockStatusLabel->setText(enabled
        ? tr("已启用：进入会话需要输入密码")
        : tr("未启用"));
    m_chatLockChangeBtn->setEnabled(enabled);
}

void FriendInfoPage::toggleChatLock(bool enabled)
{
    if (m_friend == nullptr) {
        refreshChatLock();
        return;
    }
    if (!enabled) {
        m_settings.setChatLockEnabled(m_friend->getPublicKey(), false);
        refreshChatLock();
        return;
    }
    // 启用聊天锁：要求设置密码（两次一致）
    bool ok = false;
    const QString pwd1 = QInputDialog::getText(
        this, tr("设置会话锁密码"),
        tr("输入会话锁密码（打开此会话时需要）："),
        QLineEdit::Password, QString(), &ok);
    if (!ok) {
        refreshChatLock();
        return;
    }
    const QString pwd2 = QInputDialog::getText(
        this, tr("确认会话锁密码"),
        tr("请再次输入以确认："),
        QLineEdit::Password, QString(), &ok);
    if (!ok) {
        refreshChatLock();
        return;
    }
    if (pwd1.isEmpty()) {
        QMessageBox::warning(this, tr("会话锁"),
                             tr("密码不能为空。"));
        refreshChatLock();
        return;
    }
    if (pwd1 != pwd2) {
        QMessageBox::warning(this, tr("会话锁"),
                             tr("两次输入的密码不一致，请重试。"));
        refreshChatLock();
        return;
    }
    m_settings.setChatLockPassword(m_friend->getPublicKey(), pwd1);
    m_settings.setChatLockEnabled(m_friend->getPublicKey(), true);
    refreshChatLock();
}

void FriendInfoPage::changeChatLockPassword()
{
    if (m_friend == nullptr) {
        return;
    }
    bool ok = false;
    const QString pwd1 = QInputDialog::getText(
        this, tr("更改会话锁密码"),
        tr("输入新密码："),
        QLineEdit::Password, QString(), &ok);
    if (!ok) {
        return;
    }
    const QString pwd2 = QInputDialog::getText(
        this, tr("确认会话锁密码"),
        tr("请再次输入以确认："),
        QLineEdit::Password, QString(), &ok);
    if (!ok) {
        return;
    }
    if (pwd1.isEmpty()) {
        QMessageBox::warning(this, tr("会话锁"),
                             tr("密码不能为空。"));
        return;
    }
    if (pwd1 != pwd2) {
        QMessageBox::warning(this, tr("会话锁"),
                             tr("两次输入的密码不一致，请重试。"));
        return;
    }
    m_settings.setChatLockPassword(m_friend->getPublicKey(), pwd1);
    refreshChatLock();
}

void FriendInfoPage::clearHistory()
{
    if (m_friend == nullptr) {
        return;
    }
    const QString name = m_friend->getDisplayedName();
    const QMessageBox::StandardButton ret = QMessageBox::question(
        this, tr("清除聊天记录"),
        tr("您确定要清除与 %1 的聊天记录吗？此操作无法撤销。")
            .arg(name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ret != QMessageBox::Yes) {
        return;
    }
    History* const history = m_profile.getHistory();
    if (history != nullptr) {
        history->removeChatHistory(m_friend->getPersistentId());
    }
    emit historyCleared();
}

void FriendInfoPage::confirmRemoveFriend()
{
    if (m_friend == nullptr) {
        return;
    }
    const QString name = m_friend->getDisplayedName();
    const QMessageBox::StandardButton ret = QMessageBox::question(
        this, tr("删除好友"),
        tr("您确定要删除好友 %1 吗？删除后将不再收到对方的消息。您可以再次添加。")
            .arg(name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ret != QMessageBox::Yes) {
        return;
    }
    emit backRequested();        // 先收起整页，再走 Widget 标准移除流程（含 RemoveChatDialog）
    emit removeFriendRequested();
}

void FriendInfoPage::reloadTheme()
{
    const ToxPk currentId = getFriendId();
    Style::rebuildWidgetContents(this, [this, currentId] {
        buildUi();
        if (!currentId.isEmpty() && m_friend != nullptr) refreshAll();
    });
}

void FriendInfoPage::refreshCustomization()
{
    if (m_friend != nullptr) {
        m_backgroundSelector->setBackground(m_settings.getFriendChatBackground(m_friend->getPublicKey()));
    }
}
