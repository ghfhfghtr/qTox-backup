#include "src/persistence/errorlogpath.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "groupinfopage.h"
#include "src/widget/tool/chatbackgroundselector.h"

#include "src/core/group/groupprivatechat.h"

#include "src/widget/menu/contextmenu.h"

#include "src/chatlog/texturegenerator.h"
#include "src/core/core.h"
#include "src/core/group/groupmoderation.h"
#include "src/core/group/grouppermissions.h"
#include "src/core/group/groupprivacy.h"
#include "src/core/corefile.h"
#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/model/status.h"
#include "src/persistence/groupinfomanager.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/widget/clickableframe.h"
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/presetavatars.h"
#include "src/widget/roundedframe.h"
#include "src/widget/flowlayout.h"
#include "src/widget/style.h"
#include "src/widget/tool/detailpagepresentation.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilesettings.h"
#include "src/widget/mobile/mobileavatarpicker.h"
#endif

#include <QPainterPath>
#include "src/widget/tool/identicon.h"
#include "src/friendlist.h"
#include "src/widget/contentlayout.h"
#include "src/widget/disappearingmessagepanel.h"
#include "src/widget/avatareditor.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QFrame>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTimer>
#include <QScrollBar>
#include <QScopeGuard>
#include <QPushButton>
#include "src/widget/tool/responsivepage.h"
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>

namespace {

/* 崩溃定位临时标记：即时 flush 到独立文件 */
static void crashmark(const char* s)
{
    qtoxDiagnosticTrace("groupinfo", "%s", s);
}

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

/* 根据角色返回表情符号 */
QString roleText(const Conference& conf, const ToxPk& pk)
{
    if (conf.isAdmin(pk))
        return QStringLiteral("\u26A1");      // ⚡
    return QString();
}

/* Role tooltip text */
QString roleTooltip(const Conference& conf, const ToxPk& pk)
{
    if (conf.isAdmin(pk))
        return QCoreApplication::translate("GroupInfoPage", "Admin");
    return QString();
}

int scaleFont(int base, float ratio)
{
    return qMax(10, static_cast<int>(base * ratio));
}

QColor accentColor(Style& style)
{
    // 深色主题：本页所有强调色控件（免打扰/自动接收/聊天锁等开关按钮、返回箭头、保存按钮等）
    // 统一用设置页开关按钮同款蓝；浅色主题保持原来的绿
    return style.accentOrOriginal(Style::ColorPalette::TransferGood);
}

} // namespace

GroupInfoPage::GroupInfoPage(Core& core_, Settings& settings_, Style& style_, Profile& profile_,
                             FriendList& friendList_, QWidget* parent)
    : QWidget(parent)
    , m_core(core_)
    , m_settings(settings_)
    , m_style(style_)
    , m_profile(profile_)
    , m_friendList(friendList_)
{
    buildUi();
    hide();
    m_peerRefreshTimer = new QTimer(this);
    m_peerRefreshTimer->setSingleShot(true);
    connect(m_peerRefreshTimer, &QTimer::timeout, this, [this] {
        if (!m_conference || !isVisible()) return;
        if (m_menuActive) { m_peerRefreshTimer->start(50); return; }
        pruneInvitedFriends();
        refreshPeerList();
        refreshOwnerActions();
    });

    m_style.connectThemeReload(this, [this] { reloadTheme(); });
    connect(&m_core, &Core::conferencePeerlistChanged, this, [this](uint32_t groupId) {
        if (m_conference && m_conference->getId() == groupId) refreshOwnerActions();
    });
    // 成员头像变化时刷新列表
    connect(&m_profile, &Profile::friendAvatarChanged, this,
            [this](const ToxPk& owner, const QPixmap&) { onMemberAvatarChanged(owner); });
    connect(&m_profile, &Profile::friendAvatarRemoved, this,
            [this](const ToxPk& owner) { onMemberAvatarChanged(owner); });
    connect(&m_profile, &Profile::selfAvatarChanged, this,
            [this](const QPixmap&) { onPeerListChanged(); });
    // 群简介广播同步：收到内容后写入本地并刷新显示（请求应答由 ConferenceForm 层统一处理）
    if (CoreFile* cf = m_core.getCoreFile()) {
        connect(cf, &CoreFile::conferenceDescriptionSynced, this,
                [this](uint32_t conferenceId, const QString& text) {
            if (m_conference == nullptr || conferenceId != m_conference->getId()) {
                return;
            }
            if (text.isEmpty()) {
                return;  // 请求：由 ConferenceForm 层判断是否回应
            }
            GroupInfoManager::getInstance().setDescription(m_conference->getPersistentId(), text);
            refreshDescription();
        });
    }
    // 群简介本地变更（含网络同步写入）时刷新显示
    connect(&GroupInfoManager::getInstance(), &GroupInfoManager::descriptionChanged, this,
            [this](const ConferenceId& id, const QString&) {
        if (m_conference != nullptr && id == m_conference->getPersistentId()) {
            refreshDescription();
        }
    });
    // 群头像更新时刷新
    connect(&m_profile, &Profile::conferenceAvatarChanged, this,
            [this](const ConferenceId& id, const QPixmap&) {
        if (m_conference != nullptr && id == m_conference->getPersistentId()) {
            onPeerListChanged();
        }
    });
}

GroupInfoPage::~GroupInfoPage() = default;

bool GroupInfoPage::eventFilter(QObject* obj, QEvent* event)
{
    // 点击群名称 → 修改群名（所有成员均可，与聊天窗口头部改名行为一致）
    if (obj == m_titleLabel && event->type() == QEvent::MouseButtonRelease) {
        editGroupName();
        return true;
    }
    return QWidget::eventFilter(obj, event);
}

void GroupInfoPage::buildUi()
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
    const int radius = Style::uiStyleRadius();
    QColor hoverBase = m_style.getColor(Style::ColorPalette::CardBackground);
    hoverBase = hoverBase.lighter(108);
    const QString hoverBgColor = hoverBase.name();

    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    // ── 顶部栏：返回按钮 + 头像 + 群名 + 免打扰 ──
    auto* topBar = new QWidget;
    topBar->setObjectName(QStringLiteral("groupInfoTopBar"));
    topBar->setStyleSheet(QStringLiteral(
        "#groupInfoTopBar {"
        "  background-color: %1;"
        "  border-bottom: 1px solid %2;"
        "}"
    ).arg(bgColor, borderColor));
    auto* topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(12, 8, 12, 8);
    topLayout->setSpacing(10);

    // 返回按钮（左上角），与好友详情页一致的圆形图标按钮
    m_backButton = new CircularIconButton(QStringLiteral("<"), borderColor, greenColor, subTextColor, topBar);
    m_backButton->setFixedSize(28, 28);
#ifdef Q_OS_ANDROID
    m_backButton->hide();
#endif
    m_backButton->setToolTip(tr("返回聊天窗口"));
    connect(m_backButton, &QPushButton::clicked, this, &GroupInfoPage::backRequested);
    topLayout->addWidget(m_backButton);

    // 群头像（管理员可点击更换）
    m_avatarWidget = new MaskablePixmapWidget(this, QSize(48, 48), QStringLiteral(":/img/avatar_mask.svg"));
    topLayout->addWidget(m_avatarWidget);

    auto* titleCol = new QVBoxLayout;
    titleCol->setContentsMargins(0, 0, 0, 0);
    titleCol->setSpacing(0);
    m_titleLabel = new QLabel;
    m_titleLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_titleLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.3f)).arg(textColor));
    m_titleLabel->setCursor(Qt::PointingHandCursor);
    m_titleLabel->setToolTip(tr("点击修改群名称"));
    m_titleLabel->installEventFilter(this);
    titleCol->addWidget(m_titleLabel);

    topLayout->addLayout(titleCol, 1);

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
    connect(m_muteButton, &QPushButton::clicked, this, &GroupInfoPage::toggleMute);
    topLayout->addWidget(m_muteButton);

    outerLayout->addWidget(topBar);

    // ── 主体内容（可滚动） ──
    auto* scroll = new QScrollArea;
    m_peerScrollArea = scroll;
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
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(16, 16, 16, 16);
    contentLayout->setSpacing(12);

    // ── 群简介区块 ──
    auto* descFrame = new RoundedFrame;
    descFrame->setColors(QColor(cardBgColor), QColor(borderColor), radius, 1);
    auto* descLayout = new QVBoxLayout(descFrame);
    descLayout->setContentsMargins(12, 10, 12, 10);
    descLayout->setSpacing(6);

    auto* descHeader = new QHBoxLayout;
    auto* descTitle = new QLabel(tr("群组描述"), descFrame);
    descTitle->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.1f)).arg(textColor));
    descHeader->addWidget(descTitle);
    descHeader->addStretch();
    m_descSaveBtn = new QPushButton(tr("保存"), descFrame);
    m_descSaveBtn->setCursor(Qt::PointingHandCursor);
    m_descSaveBtn->setFixedHeight(24);
    m_descSaveBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: %1; color: #ffffff; border: none; border-radius: 12px;"
        "  font-size: %2px; padding: 3px 12px;"
        "}"
    ).arg(greenColor, QString::number(scaleFont(baseSize, 0.85f))));
    connect(m_descSaveBtn, &QPushButton::clicked, this, &GroupInfoPage::editDescription);
    descHeader->addWidget(m_descSaveBtn);
    descLayout->addLayout(descHeader);

    m_descPlaceholder = new QLabel(tr(
        "暂无群组描述。管理员可点击右上角保存按钮进行编辑。"));
    m_descPlaceholder->setWordWrap(true);
    m_descPlaceholder->setStyleSheet(QStringLiteral(
        "font-size: %1px; color: %2; background: transparent;"
    ).arg(scaleFont(baseSize, 0.9f)).arg(subTextColor));
    descLayout->addWidget(m_descPlaceholder);

    m_descLabel = new QLabel;
    m_descLabel->setWordWrap(true);
    m_descLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_descLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; color: %2; background: transparent;"
    ).arg(scaleFont(baseSize, 0.95f)).arg(textColor));
    descLayout->addWidget(m_descLabel);

    m_descEdit = new QPlainTextEdit;
    m_descEdit->setFixedHeight(80);
    m_descEdit->setPlaceholderText(tr("输入群组描述（最多 500 个字符）..."));
    m_descEdit->setStyleSheet(QStringLiteral(
        "QPlainTextEdit {"
        "  background: %1; color: %2; border: 1px solid %3; border-radius: 12px;"
        "  font-size: %4px; padding: 4px;"
        "}"
    ).arg((m_style.isTintedTheme() ? Style::themedInputBackground(baseColor) : baseColor.lighter(108)).name(), textColor, borderColor,
          QString::number(scaleFont(baseSize, 0.95f))));
    descLayout->addWidget(m_descEdit);

    contentLayout->addWidget(descFrame);

    // ── 群成员区块（线框）──
    auto* membersFrame = new RoundedFrame;
    membersFrame->setColors(QColor(cardBgColor), QColor(borderColor), radius, 1);
    auto* membersLayout = new QVBoxLayout(membersFrame);
    membersLayout->setContentsMargins(12, 10, 12, 10);
    membersLayout->setSpacing(8);

    // 复用流式布局，群主按钮紧跟添加成员，窄窗口或大缩放时允许换行。
    auto* membersHeader = new FlowLayout(0, 8, 8);
    m_peersCountLabel = new QLabel;
    m_peersCountLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.1f)).arg(textColor));
    membersHeader->addWidget(m_peersCountLabel);

    // 成员分组内"添加好友"胶囊按钮：弹窗多选好友，NGC 直邀入群
    m_inviteBtn = new QPushButton(tr("+ 添加成员"), membersFrame);
    m_inviteBtn->setObjectName(QStringLiteral("groupInviteMembers"));
    connect(m_inviteBtn, &QPushButton::clicked, this, &GroupInfoPage::inviteMembers);
    membersHeader->addWidget(m_inviteBtn);

    buildOwnerActions(membersFrame, membersHeader);
    m_searchEdit = new QLineEdit;
    m_searchEdit->setPlaceholderText(tr("搜索成员"));
    m_searchEdit->setFrame(false);
    m_searchEdit->setFixedWidth(180);
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setStyleSheet(QStringLiteral(
        "QLineEdit {"
        "  background: %1; color: %2; border: 1px solid %3; border-radius: 12px;"
        "  font-size: %4px; padding: 3px 8px;"
        "}"
    ).arg(bgColor, textColor, borderColor, QString::number(scaleFont(baseSize, 0.9f))));
    connect(m_searchEdit, &QLineEdit::textChanged, this, &GroupInfoPage::applyPeerFilter);
    membersHeader->addWidget(m_searchEdit);
    membersLayout->addLayout(membersHeader);

    // ── 成员列表 ──
    m_peerListContainer = new QWidget;
    m_peerListContainer->setStyleSheet(QStringLiteral("background: transparent;"));
    m_peerListLayout = new QVBoxLayout(m_peerListContainer);
    m_peerListLayout->setContentsMargins(0, 0, 0, 0);
    m_peerListLayout->setSpacing(4);
    membersLayout->addWidget(m_peerListContainer);

    contentLayout->addWidget(membersFrame);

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
    selfDestructTitle->setToolTip(tr("设置您发送的消息在经过计时器、发送后或单次阅读后自动删除。"));

    m_selfDestructPanel = new DisappearingMessagePanel(m_settings, m_style, selfDestructFrame);
    m_selfDestructPanel->setFriendId(m_conference != nullptr ? m_conference->getId() : 0);
    selfDestructLayout->addWidget(m_selfDestructPanel);

    contentLayout->addWidget(selfDestructFrame);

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
        if (m_conference == nullptr) return;
        m_settings.setGroupChatBackground(m_conference->getPersistentId(), path);
        refreshCustomization();
    });
    contentLayout->addWidget(customFrame);

    contentLayout->addStretch();

    scroll->setWidget(content);
    outerLayout->addWidget(scroll, 1);

    // ── 底部操作栏：邀请成员 / 退出·解散 ──
    auto* bottomBar = new QWidget;
    bottomBar->setObjectName(QStringLiteral("groupInfoBottomBar"));
    bottomBar->setStyleSheet(QStringLiteral(
        "#groupInfoBottomBar {"
        "  background-color: %1;"
        "  border-top: 1px solid %2;"
        "}"
    ).arg(bgColor, borderColor));
    auto* bottomLayout = new QHBoxLayout(bottomBar);
    bottomLayout->setContentsMargins(12, 8, 12, 8);
    bottomLayout->setSpacing(8);

    bottomLayout->addStretch();

    m_leaveBtn = new QPushButton;
    m_leaveBtn->setCursor(Qt::PointingHandCursor);
    m_leaveBtn->setFixedHeight(28);
    m_leaveBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: transparent; color: %1; border: 1px solid %2; border-radius: 14px;"
        "  font-size: %3px; padding: 0 10px;"
        "}"
        "QPushButton:hover { background: %4; color: #ffffff; }"
    ).arg(m_style.getColor(Style::ColorPalette::TransferBad).name(), borderColor,
          QString::number(scaleFont(baseSize, 0.9f)),
          m_style.getColor(Style::ColorPalette::TransferBad).name()));
    connect(m_leaveBtn, &QPushButton::clicked, this, &GroupInfoPage::leaveOrDismissGroup);
    bottomLayout->addWidget(m_leaveBtn);

    outerLayout->addWidget(bottomBar);
    DetailPagePresentation::compactSwitchDescriptions(this);
#ifdef Q_OS_ANDROID
    for (auto* button : {m_muteButton, m_leaveBtn, m_descSaveBtn, m_inviteBtn})
        MobileSettings::applyCapsuleButtonMetrics(button);
#endif
    Style::scaleUiTree(this);
}

void GroupInfoPage::setConference(Conference* conference_)
{
    crashmark("setConference:enter");
    if (m_conference == conference_) {
        refreshAll();
        return;
    }
    if (m_conference != nullptr) {
        disconnect(m_conference, nullptr, this, nullptr);
    }
    if (m_peerRefreshTimer) m_peerRefreshTimer->stop();
    m_conference = conference_;
    if (m_conference == nullptr) {
        return;
    }
    if (m_selfDestructPanel != nullptr) {
        m_selfDestructPanel->setFriendId(m_conference->getId());
    }

    crashmark("setConference:before GroupInfoManager::init");
    GroupInfoManager::init(m_settings.getPaths().getSettingsDirPath());
    crashmark("setConference:after GroupInfoManager::init");

    connect(m_conference, &QObject::destroyed, this, [this] {
        if (m_peerRefreshTimer) m_peerRefreshTimer->stop();
        hide();
    });
    connect(m_conference, &Conference::numPeersChanged, this, &GroupInfoPage::onPeerListChanged);
    connect(m_conference, &Conference::userJoined, this, &GroupInfoPage::onPeerListChanged);
    connect(m_conference, &Conference::userLeft, this, &GroupInfoPage::onPeerListChanged);
    connect(m_conference, &Conference::peerNameChanged, this, &GroupInfoPage::onPeerListChanged);
    // 【自定义】成员上线/下线：成员列表需重绘灰显头像与在线状态
    connect(m_conference, &Conference::peerOffline, this, &GroupInfoPage::onPeerListChanged);
    connect(m_conference, &Conference::peerOnline, this, &GroupInfoPage::onPeerListChanged);
    connect(m_conference, &Conference::adminListChanged, this, &GroupInfoPage::onAdminListChanged);
    connect(m_conference, &Conference::titleChanged, this, &GroupInfoPage::onTitleChanged);
    crashmark("setConference:after connects");

    m_core.requestGroupMemberProfiles(m_conference->getId());
    // 非管理员打开页面时请求管理员回发最新简介；管理员直接显示本地已保存简介
    const ToxPk selfPk = m_conference->getSelfPk();
    if (!m_conference->isAdmin(selfPk)) {
        if (CoreFile* cf = m_core.getCoreFile()) {
            cf->sendConferenceDescriptionRequest(m_conference->getId());
        }
    }
    crashmark("setConference:before refreshAll");
    refreshAll();
    crashmark("setConference:after refreshAll");
}

Conference* GroupInfoPage::getConference() const
{
    return m_conference.data();
}

ConferenceId GroupInfoPage::getConferenceId() const
{
    if (m_conference == nullptr) {
        return ConferenceId();
    }
    return m_conference->getPersistentId();
}

bool GroupInfoPage::isShown() const
{
    return isVisible();
}

void GroupInfoPage::show(ContentLayout* contentLayout)
{
    contentLayout->mainContent->layout()->addWidget(this);
    QWidget::show();
}

void GroupInfoPage::refreshAll()
{
    crashmark("refreshAll:enter");
    if (m_conference == nullptr) {
        return;
    }
    const QFont baseFont = m_settings.getChatMessageFont();
    const int baseSize = qRound((baseFont.pixelSize() > 0 ? baseFont.pixelSize() : baseFont.pointSize()) / Style::uiScaleFactor());
    const QString subTextColor = m_style.getColor(Style::ColorPalette::StatusActive).name();
    const QString textColor = m_style.getColor(Style::ColorPalette::MainText).name();
    const QString bgColor = m_style.getColor(Style::ColorPalette::GroundBase).name();
    const QString borderColor = Style::themedBorder(m_style.getColor(Style::ColorPalette::GroundBase)).name();
    const QString greenColor = accentColor(m_style).name();

    // 顶部只显示头像和群名称，群身份仍保留在模型中。
    m_titleLabel->setText(m_conference->getDisplayedName());
    qDebug().nospace() << "[GrpLog] INFO_HEAD title=" << m_conference->getName()
                       << " displayed=" << m_conference->getDisplayedName();
    crashmark("refreshAll:after title");

    // 头像（优先本地保存的自定义头像）
    const QPixmap saved = m_profile.loadConferenceAvatar(m_conference->getPersistentId());
    if (!saved.isNull()) {
        m_avatarWidget->setPixmap(saved);
    } else {
        m_avatarWidget->setPixmap(generateLetterAvatar(
            m_conference->getName(), 96, m_conference->getPersistentId().getByteArray()));
    }
    crashmark("refreshAll:after avatar");

    // 头像点击菜单（管理员可用）：更换头像
    const ToxPk selfPk = m_conference->getSelfPk();
    const bool isSelfAdmin = m_conference->isAdmin(selfPk);
    m_avatarWidget->setClickable(isSelfAdmin);
    // 断开旧连接再重连，避免重复
    disconnect(m_avatarWidget, nullptr, this, nullptr);
    if (isSelfAdmin) {
        connect(m_avatarWidget, &MaskablePixmapWidget::clicked, this, [this]() {
#ifdef Q_OS_ANDROID
            MobileAvatarPicker::show(this, m_avatarWidget->mapToGlobal(QPoint(0, m_avatarWidget->height())),
                &m_style, true, [this](const QPixmap& cropped) {
                    m_avatarWidget->setPixmap(cropped);
                    saveConferenceAvatar(cropped);
                }, [this] {
                    m_profile.setConferenceAvatar(m_conference->getPersistentId(), QByteArray());
                    m_avatarWidget->setPixmap(generateLetterAvatar(
                        m_conference->getName(), 96, m_conference->getPersistentId().getByteArray()));
                    CoreFile* cf = m_core.getCoreFile();
                    if (cf && m_conference->isAdmin(m_conference->getSelfPk()))
                        cf->sendConferenceAvatar(m_conference->getId(), QByteArray());
                });
#else
            /* 【已合并到 ContextMenu】原先这里手写了整套菜单 + 一段内联 QSS，
             * 与 profileform 的头像菜单几乎逐字符相同。组件统一走
             * Style::applyThemeToMenu，不再各处手写配色。 */
            const ContextMenu::MenuDesc desc =
                ContextMenu::avatarMenu(/*withEmojiPrefix=*/true, /*canClear=*/true);

            m_menuActive = true;
            const ContextMenu::Action chosen =
                ContextMenu::exec(desc, this,
                                  m_avatarWidget->mapToGlobal(QPoint(0, m_avatarWidget->height())),
                                  &m_style);
            m_menuActive = false;

            if (chosen == ContextMenu::Action::ClearAvatar) {
                m_profile.setConferenceAvatar(m_conference->getPersistentId(), QByteArray());
                m_avatarWidget->setPixmap(generateLetterAvatar(
                    m_conference->getName(), 96, m_conference->getPersistentId().getByteArray()));
                CoreFile* cf = m_core.getCoreFile();
                if (cf != nullptr && m_conference->isAdmin(m_conference->getSelfPk())) {
                    cf->sendConferenceAvatar(m_conference->getId(), QByteArray());
                }
                return;
            }

            if (chosen == ContextMenu::Action::SetAvatar) {
                const QString filter = QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.svg)");
                const QString path = QFileDialog::getOpenFileName(
                    Q_NULLPTR, tr("选择群头像"), QString(), filter);
                if (path.isEmpty()) {
                    return;
                }
                QPixmap avatar(path);
                if (avatar.isNull()) {
                    return;
                }
                AvatarEditorDialog editor(this, avatar);
                if (editor.exec() != QDialog::Accepted) {
                    return;
                }
                QPixmap cropped = editor.getCroppedPixmap();
                if (cropped.isNull()) {
                    return;
                }
                m_avatarWidget->setPixmap(cropped);
                saveConferenceAvatar(cropped);
            }
#endif
        });
    }

    // 名称点击改名（所有成员均可，与聊天窗口头部行为一致）
    m_titleLabel->setStyleSheet(QStringLiteral(
        "font-size: %1px; font-weight: bold; color: %2;"
    ).arg(scaleFont(baseSize, 1.3f)).arg(textColor));

    // 底部按钮文案与可见性
    if (isSelfAdmin) {
        m_leaveBtn->setText(tr("解散群组"));
        m_inviteBtn->setVisible(true);
    } else {
        m_leaveBtn->setText(tr("退出群组"));
        m_inviteBtn->setVisible(false);
    }

    // 简介区：管理员显示编辑框，普通成员显示只读文本
    const bool canEdit = isSelfAdmin;
    m_descSaveBtn->setVisible(canEdit);
    m_descEdit->setVisible(canEdit);
    m_descLabel->setVisible(!canEdit);
    m_descPlaceholder->setVisible(!canEdit);
    if (m_descEdit->toPlainText().isEmpty()) {
        m_descEdit->clear();  // 切换群时清空编辑框，避免残留上一群内容
    }

    Q_UNUSED(bgColor);
    Q_UNUSED(borderColor);
    Q_UNUSED(greenColor);
    crashmark("refreshAll:before refreshDescription");

    refreshDescription();
    refreshMuteState();
    refreshPeerList();
    crashmark("refreshAll:done");

    // 角色可能已变（转让群主/被移出），群主设置卡片需跟着更新显隐
    refreshOwnerActions();

    // 铃声/背景标签跟随设置刷新（切换群后不能残留上一个群的路径）
    refreshCustomization();
    DetailPagePresentation::compactSwitchDescriptions(this);
    Style::scaleUiTree(this);
}

void GroupInfoPage::refreshDescription()
{
    crashmark("refreshDescription:enter");
    if (m_conference == nullptr) {
        return;
    }
    const QString desc =
        GroupInfoManager::getInstance().getDescription(m_conference->getPersistentId());
    const bool canEdit = m_conference->isAdmin(m_conference->getSelfPk());
    if (canEdit) {
        // 不覆盖当前正在输入的内容
        if (m_descEdit->toPlainText() != desc) {
            m_descEdit->setPlainText(desc);
        }
        m_descEdit->setVisible(true);
        m_descLabel->setVisible(false);
        m_descPlaceholder->setVisible(false);
    } else {
        m_descLabel->setText(desc.isEmpty() ? tr("暂无群组描述。") : desc);
        m_descEdit->setVisible(false);
        m_descLabel->setVisible(true);
        m_descPlaceholder->setVisible(false);
    }
    crashmark("refreshDescription:done");
}

void GroupInfoPage::refreshMuteState()
{
    crashmark("refreshMuteState:enter");
    if (m_conference == nullptr) {
        return;
    }
    const bool muted = m_settings.isConferenceMuted(m_conference->getPersistentId().toString());
    m_muteButton->setChecked(muted);
    m_muteButton->setText(muted ? tr("免打扰") + QStringLiteral(" \u2714")
                                : tr("免打扰"));
    crashmark("refreshMuteState:done");
}

void GroupInfoPage::editDescription()
{
    if (m_conference == nullptr) {
        return;
    }
    QString text = m_descEdit->toPlainText().trimmed();
    if (text.size() > 500) {
        text = text.left(500);
    }
    // 【GrpLog】UI 层群简介修改打点
    qDebug().nospace() << "[GrpLog] UI_SET_DESC grp=" << m_conference->getId()
                       << " len=" << text.size();
    // 按 UTF-8 字节数截断到协议上限，保证收发端一致；截断点落在多字节字符中间时去掉末尾替换符
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() > CoreFile::MAX_CONFERENCE_DESC_BYTES) {
        QString truncated = QString::fromUtf8(utf8.left(CoreFile::MAX_CONFERENCE_DESC_BYTES));
        while (truncated.endsWith(QChar(0xFFFD))) {
            truncated.chop(1);
        }
        text = truncated;
    }
    GroupInfoManager::getInstance().setDescription(m_conference->getPersistentId(), text);
    if (CoreFile* cf = m_core.getCoreFile()) {
        cf->sendConferenceDescription(m_conference->getId(), text);
    }
    refreshDescription();
}

void GroupInfoPage::toggleMute()
{
    if (m_conference == nullptr) {
        return;
    }
    QStringList muted = m_settings.getMutedConferenceIds();
    const QString hex = m_conference->getPersistentId().toString();
    if (muted.contains(hex)) {
        muted.removeAll(hex);
    } else {
        muted.append(hex);
    }
    m_settings.setMutedConferenceIds(muted);
    refreshMuteState();
}

void GroupInfoPage::refreshPeerList()
{
    QtoxDiagnosticScope diagnostic("刷新群详情成员头像", -1, this);
    crashmark("refreshPeerList:enter");
    if (m_conference == nullptr) {
        return;
    }
    const QPointer<QWidget> container(m_peerListContainer);
    const QPointer<QScrollBar> scroll(m_peerScrollArea->verticalScrollBar());
    const int position = scroll->value();
    const bool updates = container->updatesEnabled();
    container->setUpdatesEnabled(false);
    const auto restore = qScopeGuard([container, scroll, position, updates] {
        if (scroll) scroll->setValue(position);
        if (container) { container->setUpdatesEnabled(updates); container->update(); }
    });
    for (auto it = m_peerEntries.begin(); it != m_peerEntries.end(); ++it) {
        delete it->row;
    }
    m_peerEntries.clear();
    m_peerOrder.clear();
    QLayoutItem* child;
    while ((child = m_peerListLayout->takeAt(0)) != nullptr) {
        delete child;
    }
    crashmark("refreshPeerList:after clear");

    const QFont baseFont = m_settings.getChatMessageFont();
    const int baseSize = qRound((baseFont.pixelSize() > 0 ? baseFont.pixelSize() : baseFont.pointSize()) / Style::uiScaleFactor());
    const QString textColor = m_style.getColor(Style::ColorPalette::MainText).name();
    const QString bgColor = m_style.getColor(Style::ColorPalette::GroundBase).name();
    const QString borderColor =
        Style::themedBorder(m_style.getColor(Style::ColorPalette::GroundBase)).name();
    const QString rowHoverBg =
        Style::themedInputBackground(m_style.getColor(Style::ColorPalette::GroundBase)).name();

    const auto peers = m_conference->getPeerList();
    const ToxPk selfPk = m_conference->getSelfPk();
    // 成员角色：群主=toxcore Founder 权威；管理员以自定义管理员列表(m_conference->isAdmin)为准
    const uint32_t confId = m_conference->getId();
    QHash<ToxPk, Tox_Group_Role> peerRoleMap;
    for (const ToxPk& pk : peers.keys()) {
        const uint32_t pn = m_core.getConferencePeerNumber(confId, pk);
        const Tox_Group_Role realRole =
            pn == UINT32_MAX ? TOX_GROUP_ROLE_USER : m_core.getGroupPeerRole(confId, pn);
        if (realRole == TOX_GROUP_ROLE_FOUNDER) {
            peerRoleMap.insert(pk, TOX_GROUP_ROLE_FOUNDER);
        } else if (m_conference->isAdmin(pk)) {
            peerRoleMap.insert(pk, TOX_GROUP_ROLE_MODERATOR);
        } else {
            peerRoleMap.insert(pk, TOX_GROUP_ROLE_USER);
        }
    }
    const bool isSelfAdmin = m_conference->isAdmin(selfPk);

    // 【自定义】人数一律取自权威在线/离线状态，避免"在线/离线"数字错乱
    const int onlineCount = m_conference->getOnlinePeersCount();
    const int offlineCount = m_conference->getOfflinePeersCount();
    m_peersCountLabel->setText(tr("成员（%1），在线 %2 人，离线 %3 人")
                                   .arg(peers.size()).arg(onlineCount).arg(offlineCount));

    // 排序：群主 → 管理员 → 普通成员；同级内在线优先，再按名称排序
    QSet<ToxPk> onlineSet;
    for (const ToxPk& pk : peers.keys()) {
        if (m_conference->isPeerOnline(pk)) {
            onlineSet.insert(pk);
        }
    }
    QList<ToxPk> sortedPeers = peers.keys();
    std::sort(sortedPeers.begin(), sortedPeers.end(),
              [&peers, &peerRoleMap, &onlineSet](const ToxPk& a, const ToxPk& b) {
        auto roleVal = [&peerRoleMap](const ToxPk& pk) {
            switch (peerRoleMap.value(pk, TOX_GROUP_ROLE_USER)) {
            case TOX_GROUP_ROLE_FOUNDER: return 0;
            case TOX_GROUP_ROLE_MODERATOR: return 1;
            case TOX_GROUP_ROLE_OBSERVER: return 3;
            default: return 2;
            }
        };
        int ra = roleVal(a), rb = roleVal(b);
        if (ra != rb) return ra < rb;
        const bool oa = onlineSet.contains(a);
        const bool ob = onlineSet.contains(b);
        if (oa != ob) return oa;  // 在线的排在前面
        return peers.value(a).toLower() < peers.value(b).toLower();
    });
    m_peerOrder = sortedPeers;
    crashmark("refreshPeerList:after sort");

    const int rowHeight = qMax(36, QFontMetrics(baseFont).height() + 8);

    for (const ToxPk& peerPk : sortedPeers) {
        crashmark("refreshPeerList:peer-begin");
        QString name = peers.value(peerPk);
        const bool isSelf = peerPk == selfPk;
        // 【自定义】在线状态来自权威查询（自己恒在线）
        const bool peerOnline = m_conference->isPeerOnline(peerPk);
        // 【自定义】离线成员 toxcore 不给名字时，回退本地缓存的历史名字，避免显示公钥 ID
        if (name.isEmpty() && !isSelf) {
            const QString cachedName = GroupInfoManager::getInstance().getMemberName(peerPk.toString());
            if (!cachedName.isEmpty()) {
                name = cachedName;
            }
        }
        qDebug().nospace() << "[GrpLog] INFO_ROW pk=" << peerPk.toString().left(16)
                           << " name=" << name << " isSelf=" << isSelf;

        PeerEntry entry;

        auto* row = new QWidget;
        row->setMinimumHeight(rowHeight);
        row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
        row->setCursor(Qt::PointingHandCursor);
        row->setStyleSheet(QStringLiteral("QWidget { background: transparent; border-radius: 8px; }"
                                          "QWidget:hover { background: %1; }")
                               .arg(rowHoverBg));

        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(8, 4, 8, 4);
        rowLayout->setSpacing(8);

        // 共用头像控件负责居中裁剪与缩放，成员行由内容撑高，不截断下半部。
        auto* iconLabel = new MaskablePixmapWidget(row, QSize(24, 24),
                                                   QStringLiteral(":/img/avatar_mask.svg"));
        iconLabel->setObjectName(QStringLiteral("groupMemberAvatar"));
        QPixmap source = m_profile.loadAvatar(peerPk, name);
        if (source.isNull()) source = generateLetterAvatar(name, 96, peerPk.getByteArray());
        if (!peerOnline) {
            // 【自定义】离线成员：头像灰显
            source = makeGrayscaleAvatar(source);
        }
        iconLabel->setPixmap(source);
        rowLayout->addWidget(iconLabel, 0, Qt::AlignVCenter);

        QString shownName = isSelf ? name + QStringLiteral(" (%1)").arg(tr("你")) : name;
        if (!peerOnline) {
            // 【自定义】离线成员：名字追加（离线）并灰显
            shownName += tr("（离线）");
        }
        auto* nameLabel = new QLabel(shownName);
        nameLabel->setTextFormat(Qt::PlainText);
        const QString nameColor = peerOnline ? textColor : QStringLiteral("#969696");
        nameLabel->setStyleSheet(QStringLiteral(
            "font-size: %1px; color: %2; background: transparent;"
        ).arg(scaleFont(baseSize, 1.0f)).arg(nameColor));
        rowLayout->addWidget(nameLabel, 1);

        // 角色徽标：以 toxcore 真实角色为准（谁创建群谁是群主）
        QString rText;
        QString rTip;
        QColor badgeBg;
        const Tox_Group_Role pRole = peerRoleMap.value(peerPk, TOX_GROUP_ROLE_USER);
        switch (pRole) {
        case TOX_GROUP_ROLE_FOUNDER:
            rText = QStringLiteral("群主");
            rTip = tr("群主");
            badgeBg = m_style.getColor(Style::ColorPalette::TransferGood);
            break;
        case TOX_GROUP_ROLE_MODERATOR:
            rText = QStringLiteral("管理");
            rTip = tr("管理员");
            badgeBg = m_style.getColor(Style::ColorPalette::Action);
            break;
        default:
            break;
        }
        if (!rText.isEmpty()) {
            const QColor badgeFg = Style::isLightColor(badgeBg) ? QColor(255, 255, 255)
                                                                : QColor(30, 30, 30);
            auto* badge = new QLabel(rText);
            badge->setFixedHeight(18);
            badge->setAlignment(Qt::AlignCenter);
            badge->setToolTip(rTip);
            badge->setStyleSheet(QStringLiteral(
                "QLabel { background-color: %1; color: %2; border-radius: 9px;"
                " font-size: 11px; font-weight: bold; padding: 0 7px; }"
                "QToolTip {"
                "  color: %3; background-color: %4;"
                "  border: 1px solid %5; border-radius: 4px;"
                "  padding: 2px 6px; font-size: 12px;"
                "}"
            ).arg(badgeBg.name(), badgeFg.name(), textColor, bgColor, borderColor));
            rowLayout->addWidget(badge);
            entry.roleBadge = badge;
        }

        if (isSelfAdmin && !isSelf) {
            // 成员行操作：圆形按钮，悬停时主题色填充高亮，比原来不明显的三个小圆点更醒目
            const QColor action = m_style.getColor(Style::ColorPalette::Action);
            const QString hoverBg = Style::themedInputBackground(
                                        m_style.getColor(Style::ColorPalette::GroundBase))
                                        .name();
            auto* menuBtn = new QPushButton(QStringLiteral("\u22EE"));
            menuBtn->setFixedSize(28, 28);
            menuBtn->setCursor(Qt::PointingHandCursor);
            menuBtn->setToolTip(tr("成员操作"));
            menuBtn->setStyleSheet(QStringLiteral(
                "QPushButton {"
                "  background: transparent; border: none; border-radius: 14px;"
                "  font-size: 18px; font-weight: bold; color: %1;"
                "}"
                "QPushButton:hover {"
                "  background: %2; color: %3;"
                "}"
                "QToolTip {"
                "  color: %1; background-color: %4;"
                "  border: 1px solid %5; border-radius: 4px;"
                "  padding: 2px 6px; font-size: 12px;"
                "}"
            ).arg(textColor, hoverBg,
                  Style::isLightColor(action) ? QStringLiteral("#1c1c1c")
                                              : QStringLiteral("#ffffff"),
                  bgColor, borderColor));
            connect(menuBtn, &QPushButton::clicked, this, [this, peerPk, name]() {
                showPeerContextMenu(peerPk, name);
            });
            rowLayout->addWidget(menuBtn);
            entry.actionBtn = menuBtn;
        }

        m_peerListLayout->addWidget(row);
        entry.row = row;
        m_peerEntries.insert(peerPk, entry);
    }
    m_peerListLayout->addStretch();
    crashmark("refreshPeerList:after loop");

    // 应用当前搜索过滤
    applyPeerFilter(m_searchEdit->text());
    DetailPagePresentation::compactSwitchDescriptions(this);
    Style::scaleUiTree(this);
    crashmark("refreshPeerList:done");
}

void GroupInfoPage::applyPeerFilter(const QString& text)
{
    if (m_conference == nullptr) {
        return;
    }
    const auto peers = m_conference->getPeerList();
    const QString needle = text.trimmed();
    for (const ToxPk& pk : m_peerOrder) {
        auto it = m_peerEntries.find(pk);
        if (it == m_peerEntries.end()) {
            continue;
        }
        bool match = needle.isEmpty() || peers.value(pk).contains(needle, Qt::CaseInsensitive)
                     || pk.toString().contains(needle, Qt::CaseInsensitive);
        it->row->setVisible(match);
    }
}

void GroupInfoPage::showPeerContextMenu(const ToxPk& peerPk, const QString& peerName)
{
    if (m_conference == nullptr) {
        return;
    }
    const ToxPk selfPk = m_conference->getSelfPk();
    if (peerPk == selfPk) {
        return;
    }

    const bool isBlocked = m_settings.getBlockList().contains(peerPk.toString());
    const bool isSelfAdmin = m_conference->isAdmin(m_conference->getSelfPk());
    const Tox_Group_Role selfRole =
        isSelfAdmin ? m_core.getGroupSelfRole(m_conference->getId())
                    : Tox_Group_Role::TOX_GROUP_ROLE_USER;
    const bool peerIsAdmin = m_conference->isAdmin(peerPk);

    // 群主也能取消管理员；只有管理员能踢人，且不能踢管理员
    const bool showAdminItems =
        isSelfAdmin || selfRole == Tox_Group_Role::TOX_GROUP_ROLE_FOUNDER;
    const bool showKick = isSelfAdmin && !peerIsAdmin;

    /* 【已合并到 ContextMenu】原先这里手写整套菜单 + 一段内联 QSS，
     * 与 conferenceform 的成员标签右键菜单有 60% 菜单项重叠。
     * 现统一走 ContextMenu::peerMenu，主题也统一走 Style::applyThemeToMenu，
     * 不再各处手写配色。 */
    const ContextMenu::MenuDesc desc =
        /* 【修复·群详情页无法私聊】原先这里硬编码 showPrivateChat=false，
         * 相当于把「私聊」入口直接关掉了：成员右键菜单里根本没有这一项，
         * 自然也无从发起群内私聊。现开启，并按被查看者是否是好友决定文案。 */
        ContextMenu::peerMenu(peerName, isBlocked, /*showPrivateChat=*/true, showAdminItems,
                              peerIsAdmin, showKick);

    m_menuActive = true;
    const ContextMenu::Action chosen = ContextMenu::exec(desc, this, QCursor::pos(), &m_style);
    m_menuActive = false;
    if (!m_conference) return;

    switch (chosen) {
    case ContextMenu::Action::ToggleMute: {
        QStringList blockList = m_settings.getBlockList();
        if (isBlocked) {
            blockList.removeAll(peerPk.toString());
        } else {
            blockList.append(peerPk.toString());
        }
        m_settings.setBlockList(blockList);
        break;
    }
    case ContextMenu::Action::SetAdmin:
        setAdminPeer(peerPk, true);
        break;
    case ContextMenu::Action::UnsetAdmin:
        setAdminPeer(peerPk, false);
        break;
    case ContextMenu::Action::KickPeer:
        kickPeer(peerPk);
        break;
    case ContextMenu::Action::PrivateChat:
        /* 【群详情页私聊】原先这个分支根本不存在：菜单里虽然有「私聊」项，
         * 点了也没有任何反应。现接到 Group::startPrivateChat 组件上，
         * 与群成员标签右键发私聊共用同一套输入框、校验与提示。 */
        startGroupPrivateChat(peerPk, peerName);
        break;
    default:
        break;
    }
}

/* 发起群内私聊：取该成员的群内编号后交给统一组件处理 */
void GroupInfoPage::startGroupPrivateChat(const ToxPk& peerPk, const QString& peerName)
{
    if (!m_conference) return;
    const uint32_t peerNumber = m_core.getConferencePeerNumber(m_conference->getId(), peerPk);
    if (peerNumber == UINT32_MAX) {
        // 取不到编号说明这个成员已经不在群里，提示后不再往下走
        QMessageBox::warning(this, tr("无法私聊"), tr("对方已不在该群聊中，无法发送私聊。"));
        return;
    }
    emit privateChatRequested(peerPk, peerName);
}

/* 群管理操作失败时统一提示：把组件给出的中文原因原样展示给用户 */
void GroupInfoPage::showOperationFailed(const QString& reason)
{
    QMessageBox::warning(this, tr("操作未完成"),
                         reason.isEmpty() ? tr("操作失败，请重试。") : reason);
}

void GroupInfoPage::kickPeer(const ToxPk& peerPk)
{
    // 【GrpLog】UI 层踢人入口打点
    qDebug().nospace() << "[GrpLog] UI_KICK grp=" << m_conference->getId()
                       << " pk=" << peerPk.toString().left(16);

    /* 【Bug 修复·踢人假实现】此前这里只往群里广播一个自定义包，
     * 接收端仅弹个信号，从头到尾没调用过 NGC 原生踢人接口 ——
     * 被踢的人其实仍在群里、还能继续发言，任何成员也都能伪造这个包。
     * 现在改走协议层：权限由协议校验，踢出结果同步给所有成员。 */
    const Group::ModerationResult result = Group::Moderation::kickPeer(m_core, m_conference->getId(), peerPk);
    if (!result.success) {
        showOperationFailed(result.message);
        return;
    }

    QStringList blockList = m_settings.getBlockList();
    if (!blockList.contains(peerPk.toString())) {
        blockList.append(peerPk.toString());
        m_settings.setBlockList(blockList);
    }
}

void GroupInfoPage::setAdminPeer(const ToxPk& peerPk, bool isAdmin)
{
    // 【GrpLog】UI 层设/取消管理员入口打点
    qDebug().nospace() << "[GrpLog] UI_ADMIN grp=" << m_conference->getId()
                       << " pk=" << peerPk.toString().left(16)
                       << " isAdmin=" << isAdmin;

    /* 【Bug 修复·管理员是假的】此前只广播自定义包，协议层角色从未改变，
     * 界面上显示的"管理员"其实没有任何权限。现在改走协议层真正设置角色。 */
    const Group::ModerationResult result =
        Group::Moderation::setModerator(m_core, m_conference->getId(), peerPk, isAdmin);
    if (!result.success) {
        showOperationFailed(result.message);
        return;
    }

    m_conference->setAdmin(peerPk, isAdmin);
}

void GroupInfoPage::saveConferenceAvatar(const QPixmap& pixmap)
{
    if (pixmap.isNull()) {
        return;
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    pixmap.save(&buffer, "PNG");
    buffer.close();
    m_profile.setConferenceAvatar(m_conference->getPersistentId(), bytes);
    // 【GrpLog】UI 层群头像修改打点
    qDebug().nospace() << "[GrpLog] UI_SET_AVATAR grp=" << m_conference->getId()
                       << " bytes=" << bytes.size();
    if (m_conference->isAdmin(m_conference->getSelfPk())) {
        CoreFile* cf = m_core.getCoreFile();
        if (cf != nullptr) {
            cf->sendConferenceAvatar(m_conference->getId(), bytes);
        }
    }
}

void GroupInfoPage::leaveOrDismissGroup()
{
    if (m_conference == nullptr) {
        return;
    }
    const ToxPk selfPk = m_conference->getSelfPk();
    const bool isSelfAdmin = m_conference->isAdmin(selfPk);

    const QString title = isSelfAdmin
        ? tr("解散群组")
        : tr("退出群组");
    const QString text = isSelfAdmin
        ? tr("您确定要解散此群组吗？解散后所有成员都将被移除。此操作无法撤销。")
        : tr("您确定要退出此群组吗？退出后将不再收到群组消息。");

    QMessageBox::StandardButton ret = QMessageBox::question(
        this, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ret != QMessageBox::Yes) {
        return;
    }

    emit backRequested();        // 先收起整页，再走 Widget 标准移除流程（含 RemoveChatDialog）
    emit leaveConferenceRequested();
}

void GroupInfoPage::editGroupName()
{
    if (m_conference == nullptr) {
        return;
    }
    bool ok = false;
    const QString text = QInputDialog::getText(
        this, tr("修改群名称"), tr("群名称："),
        QLineEdit::Normal, m_conference->getName(), &ok);
    qDebug().nospace() << "[GrpLog] 群设置页触发改名 grp=" << m_conference->getId()
                       << " ok=" << ok << " old=" << m_conference->getName() << " new=" << text;
    if (ok && !text.trimmed().isEmpty()) {
        m_conference->setName(text.trimmed());
    }
}
void GroupInfoPage::inviteMembers()
{
    if (m_conference == nullptr) {
        return;
    }
    const auto peers = m_conference->getPeerList();
    const QString confHex = m_conference->getPersistentId().toString();
    pruneInvitedFriends();

    QDialog dlg(this);
    dlg.setWindowTitle(tr("邀请成员"));
    dlg.resize(qRound(360 * Style::uiScaleFactor()), qRound(420 * Style::uiScaleFactor()));
    dlg.setMinimumSize(280,240);
    dlg.setSizeGripEnabled(true);

    QVBoxLayout* dlgLayout = new QVBoxLayout(&dlg);

    QLabel* hint = new QLabel(tr("选择要邀请的好友，离线好友上线后自动送达"), &dlg);
    hint->setWordWrap(true);
    dlgLayout->addWidget(hint);

    QListWidget* list = new QListWidget(&dlg);
    dlgLayout->addWidget(list, 1);

    QMap<QListWidgetItem*, ToxPk> itemToPk;
    for (Friend* f : m_friendList.getAllFriends()) {
        const ToxPk pk = f->getPublicKey();
        QString label = f->getDisplayedName();
        const bool alreadyIn = peers.contains(pk);
        const bool alreadyInvited = m_settings.isFriendInvitedToConference(confHex, f->getId());
            /* 【修复】离线好友不再禁止勾选。
             * 原实现把"离线"也算进 disabled，等于完全剥夺了邀请离线好友的能力：
             * 列表里灰着、勾不上，用户只看到"邀请发出去了但对方永远收不到"。
             * 而邀请是可以排队的 —— 对方上线后自动补发（Core::flushPendingGroupInvites）。 */
            const bool offline = !Status::isOnline(f->getStatus());
            const bool disabled = alreadyIn;
        if (alreadyIn) {
            label += QStringLiteral("  (%1)").arg(tr("已在群聊中"));
        } else if (alreadyInvited) {
            label += QStringLiteral("  (%1)").arg(tr("已发送邀请，可再次邀请"));
        } else if (offline) {
            // 明确说明会上线后自动送达，避免用户以为邀请丢了
            label += QStringLiteral("  (%1)").arg(tr("离线，上线后自动送达"));
        }
        auto* item = new QListWidgetItem(label, list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
        if (disabled) {
            item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        }
        itemToPk.insert(item, pk);
        list->addItem(item);
    }

    QDialogButtonBox* btnBox = new QDialogButtonBox(
        QDialogButtonBox::Cancel | QDialogButtonBox::Ok, &dlg);
    btnBox->button(QDialogButtonBox::Ok)->setText(tr("邀请"));
    btnBox->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    dlgLayout->addWidget(btnBox);

    connect(btnBox, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btnBox, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    int invited = 0;
    int queuedOffline = 0;
    for (int i = 0; i < list->count(); ++i) {
        QListWidgetItem* item = list->item(i);
        if (item->checkState() != Qt::Checked) {
            continue;
        }
        const ToxPk pk = itemToPk.value(item);
        Friend* f = m_friendList.findFriend(pk);
        // 只跳过"已经在群里"的；离线好友照发，交给邀请队列等其上线补发
        if (f == nullptr || peers.contains(pk)) {
            continue;
        }
        m_core.conferenceInviteFriend(f->getId(), m_conference->getId());
        m_settings.addConferenceInvitedFriend(confHex, f->getId());
        qDebug().nospace() << "[GrpLog] INVITE_SEND grp=" << m_conference->getId()
                           << " conf=" << confHex.left(16)
                           << " friendId=" << f->getId() << " pk=" << pk.toString().left(16);
        ++invited;
        if (!Status::isOnline(f->getStatus())) {
            ++queuedOffline;
        }
    }

  if (invited > 0) {
        if (queuedOffline > 0) {
            QMessageBox::information(
                this, tr("邀请成员"),
                tr("已向 %1 位在线好友发出邀请；另有 %2 位离线好友，邀请会在他们上线后自动送达。")
                    .arg(invited - queuedOffline)
                    .arg(queuedOffline));
        } else {
            QMessageBox::information(this, tr("邀请成员"),
                                     tr("已向 %1 位好友发送加入群组的邀请。").arg(invited));
        }
  } else {
        QMessageBox::warning(this, tr("邀请成员"), tr("没有发出任何邀请，请检查好友选择。"));
  }
}

void GroupInfoPage::onPeerListChanged()
{
    if (m_peerRefreshTimer && !m_peerRefreshTimer->isActive()) m_peerRefreshTimer->start(0);
}

void GroupInfoPage::onMemberAvatarChanged(const ToxPk& owner)
{
    if (!m_conference) return;
    const auto peers = m_conference->getPeerList();
    for (auto it = peers.begin(); it != peers.end(); ++it) {
        if (it.key() == owner || m_settings.getGroupMemberIdentity(it.key()) == owner) {
            onPeerListChanged();
            return;
        }
    }
}

/* 清理"已邀请"记录：好友真正入群后移除，避免下次弹窗仍显示已发送邀请 */
void GroupInfoPage::pruneInvitedFriends()
{
    if (m_conference == nullptr) {
        return;
    }
    const QString confHex = m_conference->getPersistentId().toString();
    const auto peers = m_conference->getPeerList();
    QVector<int> toRemove;
    for (const ToxPk& pk : peers.keys()) {
        Friend* f = m_friendList.findFriend(pk);
        if (f != nullptr && m_settings.isFriendInvitedToConference(confHex, f->getId())) {
            toRemove.append(f->getId());
        }
    }
    for (int id : toRemove) {
        m_settings.removeConferenceInvitedFriend(confHex, id);
    }
}

void GroupInfoPage::onAdminListChanged()
{
    refreshAll();
}

void GroupInfoPage::onTitleChanged(const QString& author, const QString& title)
{
    Q_UNUSED(author);
    if (m_titleLabel != nullptr) {
        m_titleLabel->setText(title);
    }
}

void GroupInfoPage::reloadTheme()
{
    const ConferenceId currentId = getConferenceId();
    // 旧控件树统一延迟销毁，先丢弃旧行指针，不能让下一次刷新再次释放它们。
    m_peerEntries.clear();
    m_peerOrder.clear();
    Style::rebuildWidgetContents(this, [this, currentId] {
        buildUi();
        if (!currentId.isEmpty() && m_conference != nullptr) refreshAll();
    });
}

/**
 * @brief 将群主操作加入成员工具栏，按钮外观复用公用胶囊组件。
 *
 * 只有群主能改群密码、锁定群名 —— 协议层也会再校验一次，
 * 这里只是提前把入口藏起来，避免普通成员点了才发现没权限。
 */
void GroupInfoPage::buildOwnerActions(QWidget* parent, QLayout* targetLayout)
{
    m_passwordBtn = new QPushButton(tr("修改群密码"), parent);
    m_passwordBtn->setObjectName(QStringLiteral("changeGroupPassword"));
    m_passwordBtn->setCursor(Qt::PointingHandCursor);
    m_passwordBtn->setToolTip(tr("修改或取消群密码，新密码用于后续入群。"));
    connect(m_passwordBtn, &QPushButton::clicked, this, &GroupInfoPage::editGroupPassword);
    targetLayout->addWidget(m_passwordBtn);

    m_topicLockBtn = new QPushButton(parent);
    m_topicLockBtn->setObjectName(QStringLiteral("toggleGroupTopicLock"));
    m_topicLockBtn->setCursor(Qt::PointingHandCursor);
    connect(m_topicLockBtn, &QPushButton::clicked, this, &GroupInfoPage::toggleTopicLock);
    targetLayout->addWidget(m_topicLockBtn);
    const QStringList buttonLabels{m_inviteBtn->text(), m_passwordBtn->text(),
                                   tr("解锁群名"), tr("锁定群名")};
    for (auto* button : {m_inviteBtn, m_passwordBtn, m_topicLockBtn}) {
        button->setProperty("qtoxCapsuleWidthLabels", buttonLabels);
        m_style.applyCapsuleButton(button, true);
    }
    refreshOwnerActions();
}

/**
 * @brief 按当前角色刷新成员工具栏中的群主操作。
 *
 * 非群主隐藏两个管理按钮，群主同步群名锁定状态和连接可用性。
 */
void GroupInfoPage::refreshOwnerActions()
{
    if (!m_passwordBtn || !m_topicLockBtn) {
        return;
    }

    const bool isOwner = m_conference
        && Group::Permissions::checkOwnAction(m_core, m_conference->getId(),
                                              Group::Action::SetPassword).allowed;
    m_passwordBtn->setVisible(isOwner);
    m_topicLockBtn->setVisible(isOwner);
    if (!isOwner) {
        return;
    }
    m_passwordBtn->setEnabled(m_core.isGroupConnected(m_conference->getId()));

    const bool locked = m_core.getGroupTopicLockEnabled(m_conference->getId());
    m_topicLockBtn->setText(locked ? tr("解锁群名") : tr("锁定群名"));
}

/**
 * @brief 【自定义】修改群密码
 *
 * 走 NGC 原生接口；清空密码即取消密码保护。
 */
void GroupInfoPage::editGroupPassword()
{
    if (m_conference == nullptr) {
        return;
    }

    const QPointer<Conference> target(m_conference);
    const auto permission = Group::Permissions::checkOwnAction(
        m_core, target->getId(), Group::Action::SetPassword);
    if (!permission.allowed) {
        showOperationFailed(permission.reason);
        return;
    }
    bool ok = false;
    const QString text = QInputDialog::getText(
        this, tr("修改群密码"), tr("群密码（留空表示取消密码）："),
        QLineEdit::Password, QString(), &ok);
    if (!ok || !target || target != m_conference) {
        return;
    }

    const Group::ModerationResult result =
        Group::PrivacySettings::applyPassword(m_core, target->getId(), text);
    if (!result.success) {
        showOperationFailed(result.message);
        return;
    }

    QMessageBox::information(this, tr("群密码"),
                             text.isEmpty() ? tr("群密码已取消。")
                                            : tr("群密码已更新，后续入群请使用新密码。"));
}

/**
 * @brief 【自定义】锁定/解锁群名
 *
 * 锁定后仅管理员可以修改群名称，普通成员改名会被协议拒绝。
 */
void GroupInfoPage::toggleTopicLock()
{
    if (m_conference == nullptr || m_topicLockBtn == nullptr) {
        return;
    }

    const bool nowLocked = m_topicLockBtn->text() == tr("解锁群名");

    const Group::ModerationResult result =
        Group::PrivacySettings::applyTopicLock(m_core, m_conference->getId(), nowLocked);
    if (!result.success) {
        showOperationFailed(result.message);
        return;
    }

    qDebug().nospace() << "[GrpLog] 群名锁定状态已切换 grp=" << m_conference->getId()
                       << " locked=" << nowLocked;
    refreshOwnerActions();
}

void GroupInfoPage::refreshCustomization()
{
    if (m_conference != nullptr) {
        m_backgroundSelector->setBackground(m_settings.getGroupChatBackground(m_conference->getPersistentId()));
    }
}
