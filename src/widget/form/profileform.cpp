/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "profileform.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobileprofileexport.h"
#include "src/widget/mobile/mobileavatarpicker.h"
#endif

#include "src/widget/menu/contextmenu.h"

#include "ui_profileform.h"

#include "src/core/core.h"
#include "src/model/profile/iprofileinfo.h"
#include "src/persistence/profile.h"
#include "src/persistence/profilelocker.h"
#include "src/persistence/settings.h"
#include "src/persistence/databackupmanager.h"
#include "src/platform/folderopener.h"
#include "src/widget/commondialogs.h"
#include "src/widget/contentlayout.h"
#include "src/widget/flowlayout.h"
#include "src/widget/form/setpassworddialog.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/form/settingswidget.h"
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/presetavatars.h"
#include "src/widget/style.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/translator.h"
#include "src/widget/avatareditor.h"
#include "util/include/util/ziparchive.h"
#include "src/core/toxid.h"

#include <QApplication>
#include <QBuffer>
#include <QFileInfo>
#include <QClipboard>
#include <QToolTip>
#include <QComboBox>
#include <QCheckBox>
#include <QPalette>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSpacerItem>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QToolButton>
#include <QWindow>

namespace {
const QMap<IProfileInfo::SetAvatarResult, QString> SET_AVATAR_ERROR = {
    {IProfileInfo::SetAvatarResult::CanNotOpen, ProfileForm::tr("无法打开此文件。")},
    {IProfileInfo::SetAvatarResult::CanNotRead, ProfileForm::tr("无法读取此图片。")},
    {IProfileInfo::SetAvatarResult::TooLarge,
     ProfileForm::tr("提供的图片过大。\n请更换其他图片。")},
    {IProfileInfo::SetAvatarResult::EmptyPath, ProfileForm::tr("路径为空，不可用")},
};

const QMap<IProfileInfo::SaveResult, QPair<QString, QString>> SAVE_ERROR = {
    {
        IProfileInfo::SaveResult::NoWritePermission,
        CommonDialogs::NoWritePermission(),
    },
    {IProfileInfo::SaveResult::Error,
     {ProfileForm::tr("保存文件失败"),
      ProfileForm::tr("您选择的文件无法保存。")}},
    {IProfileInfo::SaveResult::EmptyPath,
     {ProfileForm::tr("路径为空"), ProfileForm::tr("路径为空，不可用。")}},
};

const QPair<QString, QString> CAN_NOT_CHANGE_PASSWORD =
    {ProfileForm::tr("无法更改密码"),
     ProfileForm::tr("无法更改数据库密码，"
                     "数据库可能已损坏或仍在使用旧密码。")};
} // namespace

ProfileForm::ProfileForm(IProfileInfo* profileInfo_, Settings& settings_, Style& style_,
                         IMessageBoxManager& messageBoxManager_, QWidget* parent)
    : QWidget{parent}
    , qr{nullptr}
    , profileInfo{profileInfo_}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxManager_}
{
    bodyUI = new Ui::IdentitySettings;
    bodyUI->setupUi(this);
    bodyUI->scrollArea->setFrameShape(QFrame::NoFrame);

    // ===== 响应式修复：档案页在窗口缩小后卡片右侧被裁掉 =====
    //
    // 三个原因叠加，逐个解除：
    //
    // 1) profileform.ui 里 scrollArea 带 alignment = AlignLeading|AlignLeft|AlignTop，
    //    .ui 里的 alignment 带 AlignLeft，使内容按 sizeHint 左对齐、不拉伸填满
    //    视口；.ui 设计宽度（内容 604 / 容器 574）本身又矛盾，于是内容恒比视口宽。
    //    这里必须用 AlignTop（只保留垂直对齐），让 widgetResizable 生效、
    //    内容随视口宽度伸缩。注意不能留 AlignLeft——那正是上次没修好的原因。
    //
    // 2) 显式调 setWidgetResizable(true)，与聊天区（genericchatform.cpp:1603 等）
    //    保持一致，不依赖 .ui。
    //
    // 3) ProfileForm 自身默认 Preferred + 挂进 mainContent 时未给 stretch，
    //    父容器不把多余宽度分给它：设 Expanding 并在 show() 里给 stretch=1。
    bodyUI->scrollArea->setAlignment(Qt::AlignTop);
    bodyUI->scrollArea->setWidgetResizable(true);
    // 水平滚动条保留在"需要时"而非永久关闭：内容已能随窗口收窄，正常不会
    // 出现横向滚动；若某个控件的最小宽度过大，仍可横向滚动查看，不再直接裁掉。
    bodyUI->scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumWidth(0);

    // 隐藏 .ui 原始控件，全部用新建的现代化布局替代
    bodyUI->imgLabel->hide();
    bodyUI->nameLabel->hide();
    // 移除 .ui 原始布局中的所有控件并从旧父控件中剥离需要复用的子控件
    auto* scrollContent = bodyUI->scrollArea->widget();
    // 内容容器本身也要能收缩到比 sizeHint 更小，否则上面解除 alignment 后
    // 它仍会以自身 sizeHint 撑出最小宽度，窗口一小就顶出可视区。
    scrollContent->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    scrollContent->setMinimumWidth(0);
    auto* mainLayout = qobject_cast<QVBoxLayout*>(scrollContent->layout());
    if (mainLayout) {
        while (mainLayout->count() > 0) {
            QLayoutItem* item = mainLayout->takeAt(0);
            if (item->widget()) {
                item->widget()->setParent(nullptr);
            }
            delete item;
        }
    } else {
        mainLayout = new QVBoxLayout(scrollContent);
    }
    mainLayout->setContentsMargins(24, 16, 24, 16);
    mainLayout->setObjectName(QStringLiteral("profileContentLayout"));
    mainLayout->setSizeConstraint(QLayout::SetNoConstraint);
    mainLayout->setSpacing(0);

    // 从旧 GroupBox 布局中剥离 userName / statusMessage / toxIdLabel 等复用控件
    if (bodyUI->userName->parentWidget()) {
        bodyUI->userName->setParent(nullptr);
    }
    if (bodyUI->statusMessage->parentWidget()) {
        bodyUI->statusMessage->setParent(nullptr);
    }
    if (bodyUI->toxIdLabel->parentWidget()) {
        bodyUI->toxIdLabel->setParent(nullptr);
    }
    if (bodyUI->toxId->parentWidget()) {
        bodyUI->toxId->setParent(nullptr);
    }

    // 头像独立居中，编辑资料放在下方卡片。
    auto* hero = new QWidget;
    hero->setObjectName("profileHero");
    hero->setMinimumHeight(0);
    auto* heroLayout = new QVBoxLayout(hero);
    heroLayout->setContentsMargins(12, 12, 12, 12);
    heroLayout->setProperty("profileResponsivePadding", 12);

    // 头像容器（用于叠加编辑角标）
    auto* avatarWrapper = new QWidget;
    avatarWrapper->setFixedSize(94, 94);
    profilePicture = new MaskablePixmapWidget(avatarWrapper, QSize(88, 88), ":/img/avatar_mask.svg");
    auto* avatarLayout = new QVBoxLayout(avatarWrapper);
    avatarLayout->setContentsMargins(0, 0, 0, 0);
    avatarLayout->setSpacing(0);
    avatarLayout->addWidget(profilePicture, 0, Qt::AlignCenter);
    profilePicture->setPixmap(QPixmap(":/img/contact_dark.svg"));
    profilePicture->setContextMenuPolicy(Qt::CustomContextMenu);
    profilePicture->setClickable(true);
    profilePicture->setObjectName("selfAvatar");
    profilePicture->installEventFilter(this);
    profilePicture->setAccessibleName(tr("档案头像"));
    profilePicture->setAccessibleDescription(tr("设置对所有联系人可见的档案头像"));
    profilePicture->setStyleSheet(
        "#selfAvatar { border-radius: 44px; border: 3px solid rgba(255,255,255,0.25); }");
    connect(profilePicture, &MaskablePixmapWidget::clicked, this, &ProfileForm::onAvatarClicked);
    connect(profilePicture, &MaskablePixmapWidget::customContextMenuRequested, this,
            &ProfileForm::showProfilePictureContextMenu);

    heroLayout->addWidget(avatarWrapper, 0, Qt::AlignHCenter);

    mainLayout->addWidget(hero);

    // ========== 2. 账户信息卡片 ==========
    accountSectionLabel = new QLabel;
    accountSectionLabel->setObjectName("sectionLabel");
    // 光有标题用户不知道这里能改什么，给个说明性提示框。
    accountSectionLabel->setToolTip(tr("这里填写你自己对联系人展示的个人信息："
                                       "可修改用户名和状态消息（昵称旁的说明文字）。", "tooltip"));
    mainLayout->addWidget(accountSectionLabel);
    mainLayout->addSpacing(4);

    auto* accountCard = new QWidget;
    accountCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    accountCard->setObjectName("profileIdentityCard");
    auto* accountCardLayout = new QVBoxLayout(accountCard);
    accountCardLayout->setContentsMargins(0, 0, 0, 0);
    accountCardLayout->setSpacing(0);

    auto* identity = new QFormLayout;
    identity->setObjectName(QStringLiteral("profileIdentityLayout"));
    identity->setProperty("profileResponsivePadding", 16);
    identity->setRowWrapPolicy(QFormLayout::WrapLongRows);
    identity->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    identity->setContentsMargins(16, 14, 16, 14);
    identity->setSpacing(12);
    identity->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    bodyUI->userName->setObjectName("rowInput");
    bodyUI->userName->setMaxLength(static_cast<int>(tox_max_name_length()));
    bodyUI->userName->setMinimumWidth(0);
    bodyUI->statusMessage->setObjectName("rowInput");
    bodyUI->statusMessage->setMinimumWidth(0);
    identity->addRow(tr("用户名"), bodyUI->userName);
    identity->addRow(tr("状态消息"), bodyUI->statusMessage);
    accountCardLayout->addLayout(identity);
    mainLayout->addWidget(accountCard);

    mainLayout->addSpacing(8);

    // ========== 3. Tox ID 卡片（Signal 风格：ID行 + 小QR缩略图）==========
    toxIdSectionLabel = new QLabel;
    toxIdSectionLabel->setObjectName("sectionLabel");
    toxIdSectionLabel->setToolTip(tr("这是你的唯一身份标识，其他联系人用它找到你。"
                                     "点击 ID 即可复制，点击二维码可查看大图、保存或复制二维码。", "tooltip"));
    mainLayout->addWidget(toxIdSectionLabel);
    mainLayout->addSpacing(4);

    auto* toxIdCard = new QWidget;
    toxIdCard->setObjectName("profileCard");
    auto* toxIdCardLayout = new QVBoxLayout(toxIdCard);
    toxIdCardLayout->setContentsMargins(0, 0, 0, 0);
    toxIdCardLayout->setSpacing(0);

    // ID 行：ID文本 + 小QR缩略图（可点击放大）
    auto* idRow = new QWidget;
    idRow->setObjectName("rowItem");
    auto* idRowLayout = new QHBoxLayout(idRow);
    idRowLayout->setContentsMargins(16, 12, 16, 12);
    idRowLayout->setProperty("profileResponsivePadding", 16);
    idRowLayout->setSpacing(10);

    toxId = new ClickableTE();
    Style::setScaledFont(toxId, Style::getFont(Style::Font::Small));
    toxId->setObjectName("toxIdText");
    toxId->setCursor(Qt::PointingHandCursor);
    toxId->setAccessibleName(tr("点击复制 Tox ID"));
    toxId->setWordWrap(true);
    toxId->setContextMenuPolicy(Qt::CustomContextMenu);
    toxId->setMinimumWidth(0);
    toxId->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    idRowLayout->addWidget(toxId, 1);

    // 小QR缩略图（40x40，点击弹出大图）
    qrThumbnail = new QLabel;
    qrThumbnail->setObjectName("qrThumbnail");
    qrThumbnail->setFixedSize(40, 40);
    qrThumbnail->setAlignment(Qt::AlignCenter);
    qrThumbnail->setCursor(Qt::PointingHandCursor);
    qrThumbnail->setToolTip(tr("点击查看大图"));
    idRowLayout->addWidget(qrThumbnail, 0, Qt::AlignVCenter);

    toxIdCardLayout->addWidget(idRow);

    mainLayout->addWidget(toxIdCard);
    mainLayout->addSpacing(8);

    // ========== 4. 档案管理卡片 ==========
    profileSectionLabel = new QLabel;
    profileSectionLabel->setObjectName("sectionLabel");
    mainLayout->addWidget(profileSectionLabel);
    mainLayout->addSpacing(4);

    auto* profileCard = new QWidget;
    profileCard->setObjectName("profileCard");
    auto* profileCardLayout = new QVBoxLayout(profileCard);
    profileCardLayout->setContentsMargins(0, 0, 0, 0);
    profileCardLayout->setSpacing(0);

    // 【自定义】数据自动备份：由"设置 → 隐私"迁移到此处（我的档案 → 档案管理卡片）。
    // 说明性文字全部放进悬停提示，界面上只留开关与几个操作按钮，避免大段文字铺开显乱。
    auto* backupRow = new QWidget;
    backupRow->setObjectName("rowItem");
    auto* backupRowLayout = new QVBoxLayout(backupRow);
    backupRowLayout->setContentsMargins(16, 12, 16, 0);
    backupRowLayout->setProperty("profileResponsivePadding", 16);
    backupRowLayout->setSpacing(10);

    // 公共开关自身左侧绘制文字、右侧绘制轨道，整行占满卡片。
    auto* backupTopRow = new QHBoxLayout;
    backupTopRow->setSpacing(8);
    autoBackupToggle = new ToggleSwitch(tr("自动备份数据"));
    autoBackupToggle->setObjectName("profileAutoBackup");
    autoBackupToggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    autoBackupToggle->setCursor(Qt::PointingHandCursor);
    autoBackupToggle->setToolTip(
        tr("退出程序时，如果数据有变化，自动把全部有用数据（联系人存档、设置、聊天数据库、"
           "群信息、头像与聊天图片等）备份到指定位置；每次只保留最新一份。\n"
           "关闭后完全不自动备份，但「手动备份数据库」仍可随时使用。", "tooltip"));
    backupTopRow->addWidget(autoBackupToggle, 1);
    backupRowLayout->addLayout(backupTopRow);

    backupPathButton = new QPushButton;
    backupPathButton->setObjectName("profileBackupButton");
    backupPathButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    backupPathButton->setCursor(Qt::PointingHandCursor);
    backupRowLayout->addWidget(backupPathButton);

    // 手动备份成功后打开目录，失败时保留错误提示。
    backupNowButton = new QPushButton;
    backupNowButton->setObjectName("rowItemBtnSm");
    backupNowButton->setCursor(Qt::PointingHandCursor);
    backupNowButton->setToolTip(
        tr("立即全量备份，成功后打开备份文件夹。开关关闭时也始终可用。\n"
           "备份内容：联系人存档、账户与全局设置、聊天数据库、群信息、头像与聊天图片、"
           "收到的文件等全部有用数据（日志与程序示例文件除外）。", "tooltip"));
    profileCardLayout->addWidget(backupRow);

    // 档案操作统一使用双按钮行，避免同类操作在不同宽度和间距中分散排布。
    auto* profileBtnRow = new QWidget;
    profileBtnRow->setObjectName("rowItem");
    auto* profileBtnRowLayout = new QVBoxLayout(profileBtnRow);
    profileBtnRowLayout->setProperty("profileResponsivePadding", 16);
    profileBtnRowLayout->setContentsMargins(16, 10, 16, 12);
    profileBtnRowLayout->setSpacing(10);

    const auto addProfileButtonPair = [profileBtnRowLayout](QPushButton* left,
                                                            QPushButton* right) {
        auto* row = new QHBoxLayout;
        row->setSpacing(10);
        for (auto* button : {left, right}) {
            button->setMinimumWidth(0);
            button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            row->addWidget(button, 1);
        }
        profileBtnRowLayout->addLayout(row);
    };

    exportButton = new QPushButton;
    exportButton->setObjectName("rowItemBtnSm");
    exportButton->setToolTip(tr("把当前账户导出为压缩包存到桌面，换机或备份时使用。", "tooltip"));
    exportButton->setCursor(Qt::PointingHandCursor);

    recoveryCodeButton = new QPushButton;
    recoveryCodeButton->setObjectName("rowItemBtnSm");
    recoveryCodeButton->setToolTip(
        tr("创建用于忘记密码后恢复档案的恢复码。请离线妥善保存，勿发送给任何人。", "tooltip"));
    recoveryCodeButton->setCursor(Qt::PointingHandCursor);

    changePassButton = new QPushButton;
    changePassButton->setObjectName("rowItemBtnSm");
    changePassButton->setToolTip(tr("修改当前账户的登录密码。", "tooltip"));
    changePassButton->setCursor(Qt::PointingHandCursor);


    // 登出: 结束登录并返回登录界面, 档案与聊天记录都保留, 重新输密码即可回来。
    // 档案馆改版成卡片布局时, .ui 里的 logoutButton 只在下面被 hide() 掉(见本函数
    // 末尾"隐藏 .ui 中不再需要的按钮"), 新布局没把它搬回来, 导致档案馆里找不到登出入口。
    logoutProfileButton = new QPushButton;
    logoutProfileButton->setObjectName("rowItemBtnSm");
    logoutProfileButton->setToolTip(
        tr("退出当前登录并返回登录界面。账户、聊天记录和设置都会保留，重新输入密码即可再次登录。", "tooltip"));
    logoutProfileButton->setCursor(Qt::PointingHandCursor);

    // 退出账号: 直接关闭 qTox 进程, 与托盘/文件菜单的"退出程序"一致。
    exitAppButton = new QPushButton;
    exitAppButton->setObjectName("rowItemBtnSm");
    exitAppButton->setToolTip(
        tr("关闭 qTox 程序。聊天记录会先保存，下次启动可恢复未读消息。", "tooltip"));
    exitAppButton->setCursor(Qt::PointingHandCursor);
    addProfileButtonPair(backupNowButton, exportButton);
    addProfileButtonPair(recoveryCodeButton, changePassButton);
    addProfileButtonPair(logoutProfileButton, exitAppButton);

    profileCardLayout->addWidget(profileBtnRow);

    mainLayout->addWidget(profileCard);
    mainLayout->addSpacing(12);

    // ========== 5. 危险操作区（红色边框）==========
    auto* dangerCard = new QWidget;
    dangerCard->setObjectName("dangerCard");
    auto* dangerLayout = new QVBoxLayout(dangerCard);
    dangerLayout->setContentsMargins(0, 0, 0, 0);
    dangerLayout->setSpacing(0);

    // 保留独立的自毁档案功能及原有确认流程。
    auto* dangerRow = new QWidget;
    dangerRow->setObjectName("rowItem");
    auto* dangerRowLayout = new QHBoxLayout(dangerRow);
    dangerRowLayout->setContentsMargins(16, 8, 16, 8);
    dangerRowLayout->setProperty("profileResponsivePadding", 16);
    dangerRowLayout->setSpacing(10);


    selfDestructButton = new QPushButton;
    selfDestructButton->setObjectName("rowItemDanger");
    selfDestructButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    dangerRowLayout->addWidget(selfDestructButton, 1);

    dangerLayout->addWidget(dangerRow);

    auto* dangerToggle = new QToolButton(scrollContent);
    dangerToggle->setObjectName("dangerToggle");
    dangerToggle->setText(tr("危险操作"));
    dangerToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    dangerToggle->setArrowType(Qt::RightArrow);
    dangerToggle->setCheckable(true);
    dangerCard->hide();
    connect(dangerToggle, &QToolButton::toggled, dangerCard, [dangerCard, dangerToggle](bool open) {
        dangerCard->setVisible(open);
        dangerToggle->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    });
    mainLayout->addWidget(dangerToggle);
    mainLayout->addWidget(dangerCard);
    mainLayout->addStretch(1);

    // 隐藏 .ui 中不再需要的按钮（已被新布局替代）
    bodyUI->logoutButton->hide();
    bodyUI->deletePassButton->hide();

    // ========== 连接信号 ==========
    connect(toxId, &ClickableTE::clicked, this, &ProfileForm::copyIdClicked);

    // QR 缩略图点击放大（用事件过滤器捕获鼠标点击）
    qrThumbnail->installEventFilter(this);

    connect(bodyUI->userName, &QLineEdit::editingFinished, this, &ProfileForm::onUserNameEdited);
    connect(bodyUI->statusMessage, &QLineEdit::editingFinished, this, &ProfileForm::onStatusMessageEdited);

    connect(logoutProfileButton, &QPushButton::clicked, this, &ProfileForm::onLogoutClicked);
    connect(exitAppButton, &QPushButton::clicked, this, &ProfileForm::onExitAppClicked);
    connect(exportButton, &QPushButton::clicked, this, &ProfileForm::onExportClicked);
    connect(selfDestructButton, &QPushButton::clicked, this, &ProfileForm::onSelfDestructClicked);


    connect(changePassButton, &QPushButton::clicked, this, &ProfileForm::onChangePassClicked);
    connect(changePassButton, &QPushButton::clicked, this, &ProfileForm::setPasswordButtonsText);
    connect(recoveryCodeButton, &QPushButton::clicked, this, &ProfileForm::onCreateRecoveryCodeClicked);

    connect(bodyUI->deletePassButton, &QPushButton::clicked, this, &ProfileForm::onDeletePassClicked);
    connect(bodyUI->deletePassButton, &QPushButton::clicked, this, &ProfileForm::setPasswordButtonsText);

    // 【自定义】数据自动备份（档案管理卡片）
    connect(autoBackupToggle, &QCheckBox::toggled, this, &ProfileForm::onAutoBackupToggled);
    connect(backupPathButton, &QPushButton::clicked, this, &ProfileForm::onChooseBackupDirClicked);
    connect(backupNowButton, &QPushButton::clicked, this, &ProfileForm::onBackupNowClicked);

    profileInfo_->connectTo_idChanged(this, [this](const ToxId& id) { setToxId(id); });
    profileInfo_->connectTo_usernameChanged(this, [this](const QString& val) {
        bodyUI->userName->setText(val);
    });
    profileInfo_->connectTo_statusMessageChanged(this, [this](const QString& val) {
        bodyUI->statusMessage->setText(val);
    });

    timer.setInterval(750);
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, this, [this] {
        hasCheck = false;
    });

    for (QComboBox* cb : findChildren<QComboBox*>()) {
        cb->installEventFilter(this);
        cb->setFocusPolicy(Qt::StrongFocus);
    }

    bodyUI->scrollArea->viewport()->installEventFilter(this);
    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);

    style.connectThemeReload(this, [this] { reloadTheme(); });
    reloadTheme();
}

void ProfileForm::prFileLabelUpdate()
{
    const QString name = profileInfo->getProfileName();
    // prFileLabel 已不存在于新布局，不再更新
}

void ProfileForm::reloadTheme()
{
    const QColor background = style.getColor(Style::ColorPalette::GroundBase);
    const QColor card = style.getColor(Style::ColorPalette::CardBackground);
    const QColor text = style.getColor(Style::ColorPalette::MainText);
    const QColor accent = style.getColor(Style::ColorPalette::Action);
    const QString border = style.getColor(Style::ColorPalette::CardBorder).name();
    const QString input = (style.isDefaultTheme() ? Style::defaultThemeColors().input
                                                : Style::themedInputBackground(card)).name();
    const QString buttonText = style.isDefaultTheme() ? Style::defaultThemeColors().text.name() : text.name();
    setStyleSheet(QStringLiteral(
        "QLabel { color: %1; background: transparent; border: none; }"
        "QScrollArea { border: none; background: %2; }"
        "#profileHero, #profileCard, #profileIdentityCard { background: %3; border: 1px solid %4; border-radius: 12px; }"
        "#profileIdentityCard QLabel { font-size: 12px; }"
        "#rowItem { background: transparent; border: none; }"
        "QCheckBox#profileAutoBackup { background: %3; color: %1; border: none; }"
        "#sectionLabel { color: %1; font-size: 12px; font-weight: 600; padding: 10px 2px 6px; }"
        "QLineEdit { background: %5; color: %1; border: 1px solid %4; border-radius: 8px; padding: 8px 12px; font-size: 13px; }"
        "QLineEdit:focus { border-color: %6; }"
        "#toxIdText { color: %1; background: transparent; border: none; font-size: 13px; padding: 4px; }"
        "#qrThumbnail { background: %5; border: 1px solid %4; border-radius: 8px; }"
        "QPushButton#rowItemBtnSm, QPushButton#profileBackupButton { background: %5; color: %7; border: 1px solid %4; border-radius: 12px; padding: 8px 14px; min-height: 22px; font-size: 13px; }"
        "QPushButton#rowItemBtnSm:hover, QPushButton#profileBackupButton:hover { border-color: %6; }"
        "QPushButton#rowItemBtnSm:pressed, QPushButton#profileBackupButton:pressed { background: %3; }"
        "QToolButton#dangerToggle { color: %1; background: transparent; border: none; padding: 8px; }"
        "#dangerCard { background: %3; border: 1px solid %4; border-radius: 12px; }"
        "QPushButton#rowItemDanger { color: #d83d54; background: transparent; border: 1px solid #d83d54; border-radius: 12px; padding: 8px 14px; font-size: 13px; }"
    ).arg(text.name(), background.name(), card.name(), border, input, accent.name(), buttonText)
        + style.themeControlStyleSheet(QStringLiteral("profile")));
    profilePicture->setStyleSheet(QString());
    Style::scaleUiTree(this);
    autoBackupToggle->setThemeColors(card, text, accent);
    updateResponsiveLayout();
}

void ProfileForm::updateResponsiveLayout()
{
    const qreal scale = Style::uiScaleFactor();
    const int width = bodyUI->scrollArea->viewport()->width();
    const bool narrow = width < qRound(400 * scale);
    auto* content = bodyUI->scrollArea->widget();
    if (!content) return;
    if (auto* layout = findChild<QVBoxLayout*>(QStringLiteral("profileContentLayout"))) {
        const int side = narrow ? 0 : qRound((width < 640 * scale ? 12 : 24) * scale);
        layout->setContentsMargins(side, qRound(16 * scale), side, qRound(16 * scale));
    }
    for (auto* layout : content->findChildren<QLayout*>()) {
        if (!layout->property("profileResponsivePadding").isValid()) continue;
        const int side = qRound((narrow ? 4 : layout->property("profileResponsivePadding").toInt()) * scale);
        const auto margins = layout->contentsMargins();
        layout->setContentsMargins(side, margins.top(), side, margins.bottom());
    }
    if (auto* form = findChild<QFormLayout*>(QStringLiteral("profileIdentityLayout")))
        form->setRowWrapPolicy(narrow ? QFormLayout::WrapAllRows : QFormLayout::WrapLongRows);
}

ProfileForm::~ProfileForm()
{
    bodyUI->scrollArea->viewport()->removeEventFilter(this);
    Translator::unregister(this);
    delete qr;
    delete bodyUI;
    bodyUI = nullptr;
}

bool ProfileForm::isShown() const
{
    if (profilePicture->isVisible()) {
        window()->windowHandle()->alert(0);
        return true;
    }

    return false;
}

void ProfileForm::show(ContentLayout* contentLayout)
{
    // stretch=1：mainContent 的多余宽度全部分给档案页，否则父容器按 sizeHint
    // 分配宽度、档案页撑不满，窗口缩小后右侧卡片落在可视区外被裁掉。
    // 已在布局里则不重复添加（对齐 genericchatform.cpp:891 的做法）。
    auto* contentVBox = qobject_cast<QVBoxLayout*>(contentLayout->mainContent->layout());
    if (contentVBox && contentVBox->indexOf(this) == -1) {
        contentVBox->addWidget(this, 1);
    }
    QWidget::show();
    // 挂载/显示后强制按当前视口宽度重排一次，让 scrollArea 重新计算内容宽度
    if (bodyUI->scrollArea) {
        bodyUI->scrollArea->updateGeometry();
    }

    const bool portable = settings.getMakeToxPortable();
    const QString defaultPath = QDir(settings.getPaths().getSettingsDirPath()).path().trimmed();
    const QString appPath = QApplication::applicationDirPath();
    const QString dirPath = portable ? appPath : defaultPath;

    bodyUI->userName->setFocus();
    bodyUI->userName->selectAll();

    // 【自定义】数据自动备份：每次进入档案页时回读开关状态与生效的备份位置
    if (autoBackupToggle != nullptr) {
        const bool blocked = autoBackupToggle->blockSignals(true);
        autoBackupToggle->setChecked(settings.getAutoBackupEnabled());
        autoBackupToggle->blockSignals(blocked);
    }
}

bool ProfileForm::eventFilter(QObject* object, QEvent* event)
{
    if (bodyUI && object == bodyUI->scrollArea->viewport()
        && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        updateResponsiveLayout();
    if (object == static_cast<QObject*>(profilePicture) && event->type() == QEvent::MouseButtonPress) {
        auto* mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::RightButton)
            return true;
    }
    // QR 缩略图点击放大
    if (object == qrThumbnail && event->type() == QEvent::MouseButtonRelease) {
        if (!qr) return false;
        QImage* img = qr->getImage();
        if (!img || img->isNull()) return false;
        auto* dlg = new QDialog(this);
        dlg->setWindowTitle(tr("Tox ID 二维码"));
        dlg->setMinimumSize(320, 340);
        dlg->setStyleSheet(styleSheet());
        QPalette palette = dlg->palette();
        palette.setColor(QPalette::Window, style.getColor(Style::ColorPalette::GroundBase));
        dlg->setPalette(palette);
        auto* lay = new QVBoxLayout(dlg);
        lay->setContentsMargins(20, 20, 20, 20);
        auto* imgLabel = new QLabel;
        imgLabel->setPixmap(QPixmap::fromImage(*img).scaled(260, 260, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        imgLabel->setAlignment(Qt::AlignCenter);
        imgLabel->setStyleSheet("background: #ffffff; border-radius: 16px; padding: 16px;");
        lay->addWidget(imgLabel);
        auto* qrActions = new FlowLayout(0, 8, 8);
        qrActions->setCentered(true);
        auto* save = new QPushButton(tr("保存二维码"), dlg);
        auto* copy = new QPushButton(tr("复制二维码"), dlg);
        for (auto* button : {save, copy}) {
            button->setObjectName("rowItemBtnSm");
            qrActions->addWidget(button);
        }
        connect(save, &QPushButton::clicked, this, &ProfileForm::onSaveQrClicked);
        connect(copy, &QPushButton::clicked, this, &ProfileForm::onCopyQrClicked);
        lay->addLayout(qrActions);
        auto* closeBtn = new QPushButton(tr("关闭"));
        closeBtn->setObjectName("rowItemBtnSm");
        closeBtn->setCursor(Qt::PointingHandCursor);
        connect(closeBtn, &QPushButton::clicked, dlg, &QDialog::accept);
        lay->addWidget(closeBtn, 0, Qt::AlignCenter);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->exec();
        return true;
    }
    return false;
}

void ProfileForm::showProfilePictureContextMenu(const QPoint& point)
{
    const QPoint pos = profilePicture->mapToGlobal(point);

    QMenu contextMenu;
    const QIcon icon = QWidget::style()->standardIcon(QStyle::SP_DialogCancelButton);
    const QAction* removeAction = contextMenu.addAction(icon, tr("移除"));
    const QAction* selectedItem = contextMenu.exec(pos);

    if (selectedItem == removeAction) {
        profileInfo->removeAvatar();
    }
}

void ProfileForm::copyIdClicked()
{
    profileInfo->copyId();
    QToolTip::showText(toxId->mapToGlobal(QPoint(toxId->width() / 2, toxId->height())),
                       tr("ID 已复制"), toxId, toxId->rect(), 1800);
    hasCheck = true;
    timer.start();
}

void ProfileForm::onUserNameEdited()
{
    profileInfo->setUsername(bodyUI->userName->text());
}

void ProfileForm::onStatusMessageEdited()
{
    profileInfo->setStatusMessage(bodyUI->statusMessage->text());
}

void ProfileForm::onSelfAvatarLoaded(const QPixmap& pic)
{
    profilePicture->setPixmap(pic);
}

void ProfileForm::setToxId(const ToxId& id)
{
    const QString idString = id.toString();
    const QString linkColor = style.getColor(Style::ColorPalette::Link).name();
    const QString subColor = style.getColor(Style::ColorPalette::StatusActive).name();
    const QString ToxIdColor = QStringLiteral("%1"
                                              "<span style='color:%4'>%2</span>"
                                              "<span style='color:%5'>%3</span>");
    toxId->setText(ToxIdColor.arg(idString.mid(0, 64), idString.mid(64, 8), idString.mid(72, 4),
                                  linkColor, subColor));

    delete qr;
    qr = new QRWidget();
    qr->setQRData("tox:" + idString);
    // QR 缩略图（40x40）
    if (qrThumbnail) {
        qrThumbnail->setPixmap(QPixmap::fromImage(qr->getImage()->scaledToWidth(36, Qt::SmoothTransformation)));
    }
}

QString ProfileForm::getSupportedImageFilter()
{
    QString res;
    for (auto type : QImageReader::supportedImageFormats()) {
        res += QString("*.%1 ").arg(QString::fromUtf8(type));
    }

    return tr("图片 (%1)", "filetype filter").arg(res.left(res.size() - 1));
}

/* 【已合并到 ContextMenu】原先自己档案头像与群头像两处菜单几乎逐字符相同
 * （自定义图片 / 清除头像），现统一走 ContextMenu::avatarMenu。
 * 选中之后的处理仍留在本类（自己档案要落盘并弹错误，与群头像不同）。 */
void ProfileForm::onAvatarClicked()
{
#ifdef Q_OS_ANDROID
    MobileAvatarPicker::show(this, profilePicture->mapToGlobal(QPoint(0, profilePicture->height())),
        &style, false, [this](const QPixmap& cropped) {
            const QString tmpPath = QDir::tempPath() + QStringLiteral("/qtox_avatar_tmp.png");
            if (!cropped.save(tmpPath, "PNG")) {
                messageBoxManager.showError(tr("错误"), tr("无法保存头像图片。"));
                return;
            }
            const auto result = profileInfo->setAvatar(tmpPath);
            QFile::remove(tmpPath);
            if (result != IProfileInfo::SetAvatarResult::OK)
                messageBoxManager.showError(tr("错误"), SET_AVATAR_ERROR[result]);
        }, [this] { profileInfo->removeAvatar(); });
#else
    /* IProfileInfo 没有"取头像"接口，无法判断当前是否已有头像，
     * 因此"清除头像"一律可用（点了没头像时 removeAvatar 也是空操作）。 */
    const ContextMenu::MenuDesc desc =
        ContextMenu::avatarMenu(/*withEmojiPrefix=*/false, /*canClear=*/true);

    switch (ContextMenu::exec(desc, this, profilePicture->mapToGlobal(QPoint(0, profilePicture->height())),
                              &style)) {
    case ContextMenu::Action::SetAvatar: {
        const QString filter = getSupportedImageFilter();
        const QString path = QFileDialog::getOpenFileName(Q_NULLPTR, tr("选择档案图片"),
                                                          QDir::homePath(), filter, nullptr);
        if (path.isEmpty()) {
            return;
        }
        QPixmap image(path);
        if (image.isNull()) {
            return;
        }
        AvatarEditorDialog editor(this, image, 512);
        if (editor.exec() != QDialog::Accepted) {
            return;
        }
        QPixmap cropped = editor.getCroppedPixmap();
        if (cropped.isNull()) {
            return;
        }
        QTemporaryFile temporary(QDir::tempPath() + QStringLiteral("/qtox_avatar_XXXXXX.png"));
        if (!temporary.open() || !cropped.save(&temporary, "PNG")) {
            messageBoxManager.showError(tr("错误"), tr("无法保存头像临时文件。"));
            return;
        }
        temporary.close();
        const IProfileInfo::SetAvatarResult result = profileInfo->setAvatar(temporary.fileName());
        if (result == IProfileInfo::SetAvatarResult::OK) {
            return;
        }
        messageBoxManager.showError(tr("错误"), SET_AVATAR_ERROR[result]);
        break;
    }
    case ContextMenu::Action::ClearAvatar:
        profileInfo->removeAvatar();
        break;
    default:
        break;
    }
#endif
}

void ProfileForm::onExportClicked()
{
#ifdef Q_OS_ANDROID
    profileInfo->syncForExport();
    QString failure;
    const auto result=MobileProfileExport::run(this,settings,profileInfo->getProfileName(),false,failure);
    if(result==MobileFileExport::Result::Failed)messageBoxManager.showWarning(tr("保存失败"),failure);
    else if(result==MobileFileExport::Result::Saved)QMessageBox::information(this,tr("保存完成"),tr("备份已保存到所选位置。"));
    return;
#endif
    const QString profileName = profileInfo->getProfileName();
    const QString settingsDir = settings.getPaths().getSettingsDirPath();

    // 创建临时目录，用于存放待打包的3个文件
    const QString tmpDirPath = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                   .filePath(QStringLiteral("qtox_export_%1")
                                                .arg(QDateTime::currentDateTime().toString(
                                                    QStringLiteral("yyyyMMdd_HHmmss"))));
    QDir tmpDir(tmpDirPath);
    if (!tmpDir.mkpath(QStringLiteral("."))) {
        messageBoxManager.showWarning(tr("导出数据库"), tr("无法创建临时目录，导出失败。"));
        return;
    }

    // 复制3个文件到临时目录
    bool hasAnyFile = false;
    for (const QString& ext :
         {QStringLiteral(".tox"), QStringLiteral(".ini"), QStringLiteral(".db")}) {
        const QString src = settingsDir + profileName + ext;
        const QString dest = tmpDir.filePath(profileName + ext);
        if (QFile::exists(src)) {
            QFile::remove(dest);
            if (QFile::copy(src, dest)) {
                hasAnyFile = true;
            }
        }
    }

    if (!hasAnyFile) {
        qWarning() << "[ExportProfile] 未找到任何可导出的档案文件";
        messageBoxManager.showWarning(tr("导出数据库"), tr("未找到可导出的档案文件。"));
        QDir(tmpDirPath).removeRecursively();
        return;
    }

    // 打包为 zip 到桌面
    const QString desktopDir =
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (desktopDir.isEmpty() || !QDir(desktopDir).exists()) {
        messageBoxManager.showWarning(tr("导出数据库"), tr("无法确定桌面路径，导出失败。"));
        QDir(tmpDirPath).removeRecursively();
        return;
    }

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString zipName = QStringLiteral("qtox_%1_%2.zip").arg(profileName, stamp);
    const QString zipPath = QDir(desktopDir).filePath(zipName);

    if (!qtox::createFolderZip(tmpDirPath, zipPath)) {
        qWarning() << "[ExportProfile] 打包 zip 失败";
        messageBoxManager.showWarning(tr("导出数据库"), tr("打包失败，请稍后重试。"));
        QDir(tmpDirPath).removeRecursively();
        return;
    }

    // 清理临时目录
    QDir(tmpDirPath).removeRecursively();

    qDebug() << "[ExportProfile] 导出成功:" << zipPath;
    QMessageBox::information(this, tr("导出数据库"),
                             tr("档案已导出到桌面：\n%1").arg(zipPath));

    // 打开桌面并定位到导出的 zip 文件
#if defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,") + QDir::toNativeSeparators(zipPath)});
#else
    // 【自定义】打开目录统一走公用组件，Linux/debian 多后端兜底
    Platform::openFolder(desktopDir);
#endif
}

void ProfileForm::onLogoutClicked()
{
    const QString title = tr("注销账号", "logout confirmation title");
    const QString question =
        tr("确定要退出当前登录吗？\n\n账户、聊天记录和设置都会保留，重新输入密码即可再次登录。", "logout confirmation text");
    if (!messageBoxManager.askQuestion(title, question)) {
        return;
    }

    profileInfo->logout();
}

void ProfileForm::onExitAppClicked()
{
    // 与托盘菜单 / 文件菜单的"退出程序"走同一条路: QApplication::quit()。
    // AppManager 已 connect(qapp, &QApplication::aboutToQuit, ...::cleanup),
    // 数据保存和断开都在那条链上, 这里不重复做任何清理。
    QApplication::quit();
}

void ProfileForm::onSelfDestructClicked()
{
    const QString title = tr("自毁");
    const QString message =
        tr("这将永久删除以下所有数据：\n"
           "- 与所有联系人的聊天记录\n"
           "- 语音消息 / 音频录音\n"
           "- 缓存的头像和应用缓存\n\n"
           "你的 Tox 账号（配置文件）和设置将被保留。\n\n"
           "此操作无法撤销！你确定吗？");
    if (!messageBoxManager.askQuestion(title, message)) {
        return;
    }

    const QString confirmTitle = tr("最终确认");
    const QString confirmMsg =
        tr("您真的确定吗？所有消息和语音录音将永久消失。");
    if (!messageBoxManager.askQuestion(confirmTitle, confirmMsg)) {
        return;
    }

    profileInfo->destroyAllLocalData();
}

void ProfileForm::setPasswordButtonsText()
{
    changePassButton->setText(tr("修改密码", "button text"));
    if (recoveryCodeButton) {
        recoveryCodeButton->setText(tr("创建恢复码", "button text"));
        recoveryCodeButton->setToolTip(
            tr("创建用于忘记密码后恢复档案的恢复码。请离线妥善保存，勿发送给任何人。", "tooltip"));
    }
    bodyUI->deletePassButton->setVisible(profileInfo->isEncrypted());
}

void ProfileForm::onCopyQrClicked()
{
    profileInfo->copyQr(*qr->getImage());
}

void ProfileForm::onSaveQrClicked()
{
    const QString current = profileInfo->getProfileName() + ".png";
    const QString path =
        QFileDialog::getSaveFileName(Q_NULLPTR, tr("保存", "save qr image"), current,
                                     tr("保存二维码 (*.png)", "save dialog filter"));
    if (path.isEmpty()) {
        return;
    }

    const IProfileInfo::SaveResult result = profileInfo->saveQr(*qr->getImage(), path);
    if (result == IProfileInfo::SaveResult::OK) {
        return;
    }

    const QPair<QString, QString> error = SAVE_ERROR[result];
    messageBoxManager.showWarning(error.first, error.second);
}

void ProfileForm::onDeletePassClicked()
{
    if (!profileInfo->isEncrypted()) {
        messageBoxManager.showInfo(tr("无可移除的内容"),
                                   tr("您的档案没有设置密码！"));
        return;
    }

    const QString title = tr("移除密码", "deletion confirmation title");
    const QString body = tr("您确定要移除密码吗？");
    if (!messageBoxManager.askQuestion(title, body)) {
        return;
    }

    if (!profileInfo->deletePassword()) {
        messageBoxManager.showInfo(CAN_NOT_CHANGE_PASSWORD.first, CAN_NOT_CHANGE_PASSWORD.second);
    }
}

void ProfileForm::onChangePassClicked()
{
    const QString title = tr("请输入新密码。");
    auto* dialog = new SetPasswordDialog(title, QString{}, this);
    if (dialog->exec() == QDialog::Rejected) {
        return;
    }

    const QString newPass = dialog->getPassword();
    if (profileInfo->canChangePasswordAfterRecovery()) {
        if (!profileInfo->setPasswordAfterRecovery(newPass)) {
            messageBoxManager.showInfo(CAN_NOT_CHANGE_PASSWORD.first, CAN_NOT_CHANGE_PASSWORD.second);
        }
        return;
    }
    bool ok = false;
    const QString currentPass = QInputDialog::getText(this, tr("确认当前密码"),
        tr("当前密码"), QLineEdit::Password, {}, &ok);
    if (!ok || !profileInfo->setPasswordWithCurrent(newPass, currentPass)) {
        messageBoxManager.showInfo(CAN_NOT_CHANGE_PASSWORD.first, CAN_NOT_CHANGE_PASSWORD.second);
    }
}

void ProfileForm::onCreateRecoveryCodeClicked()
{
    if (!profileInfo->isEncrypted()) {
        messageBoxManager.showInfo(tr("无法创建恢复码"), tr("请先为档案设置登录密码。"));
        return;
    }
    bool ok = false;
    const QString password = QInputDialog::getText(this, tr("创建恢复码"),
        tr("输入当前密码以创建恢复码"), QLineEdit::Password, {}, &ok);
    if (!ok) return;
    const auto code = profileInfo->createRecoveryCode(password);
    if (!code) {
        messageBoxManager.showWarning(tr("无法创建恢复码"), tr("当前密码不正确，或恢复记录无法安全保存。"));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("恢复码"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("请离线保存此恢复码。它可用于忘记密码后进入档案："), &dialog));
    auto* value = new QLineEdit(*code, &dialog);
    value->setReadOnly(true);
    layout->addWidget(value);
    auto* copy = new QPushButton(tr("复制恢复码"), &dialog);
    auto* close = new QPushButton(tr("完成"), &dialog);
    layout->addWidget(copy);
    layout->addWidget(close);
    connect(copy, &QPushButton::clicked, value, [value] { QApplication::clipboard()->setText(value->text()); });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
}

// 【自定义】数据自动备份：开关（默认关闭；关闭时完全不自动备份，手动备份仍可用）
void ProfileForm::onAutoBackupToggled(bool enabled)
{
    settings.setAutoBackupEnabled(enabled);
}

void ProfileForm::onChooseBackupDirClicked()
{
    const QString configured = settings.getAutoBackupDir().trimmed();
    const QString initialDirectory = configured.isEmpty()
        ? DataBackup::effectiveBackupDir(settings)
        : configured;
    const QString selected = QFileDialog::getExistingDirectory(
        this, tr("选择手动备份路径"), initialDirectory, QFileDialog::ShowDirsOnly);
    if (selected.isEmpty()) return;

    settings.setAutoBackupDir(QDir::cleanPath(selected));
    updateBackupPathButton();
}

// 【自定义】数据自动备份：立即手动全量备份一次（开关关闭时也始终可用）
void ProfileForm::onBackupNowClicked()
{
#ifdef Q_OS_ANDROID
    profileInfo->syncForExport();
    QString failure;
    const auto result=MobileProfileExport::run(this,settings,profileInfo->getProfileName(),true,failure);
    if(result==MobileFileExport::Result::Failed)messageBoxManager.showWarning(tr("保存失败"),failure);
    else if(result==MobileFileExport::Result::Saved)QMessageBox::information(this,tr("保存完成"),tr("备份已保存到所选位置。"));
    return;
#endif
    QString error;
    if (DataBackup::backupNow(settings, &error)) {
        onOpenBackupDirClicked();
    } else {
        messageBoxManager.showWarning(tr("备份失败"),
            tr("本次备份未完成：\n%1\n不影响正常使用，可稍后重试。").arg(error));
    }
}

// 【自定义】数据自动备份：打开备份文件夹（尚未生成过备份时先建目录再打开）
void ProfileForm::onOpenBackupDirClicked()
{
    const QString dir = DataBackup::effectiveBackupDir(settings);
    if (dir.isEmpty() || !QDir().mkpath(dir)) {
        QMessageBox::warning(this, tr("无法打开备份文件夹"),
            tr("无法创建或访问备份文件夹：\n%1\n请检查保存位置及目录权限。")
                .arg(QDir::toNativeSeparators(dir)));
        return;
    }
    // Debian 使用已清理私有库环境的异步公共入口，后续失败也由组件提示。
#ifdef Q_OS_LINUX
    Platform::openFolder(dir);
#else
    if (!Platform::openFolder(dir)) {
        QMessageBox msgBox(this);
        msgBox.setIcon(QMessageBox::Warning);
        msgBox.setWindowTitle(tr("无法打开备份文件夹"));
        msgBox.setText(tr("未能使用系统文件管理器打开备份文件夹。"));
        msgBox.setInformativeText(dir);
        msgBox.setStandardButtons(QMessageBox::Ok);
        QPushButton* copyBtn = msgBox.addButton(tr("复制路径"), QMessageBox::ActionRole);
        msgBox.exec();
        if (msgBox.clickedButton() == copyBtn) {
            QApplication::clipboard()->setText(dir);
        }
    }
#endif
}

void ProfileForm::updateBackupPathButton()
{
    if (!backupPathButton) return;
    const QString configured = settings.getAutoBackupDir().trimmed();
    const QString currentPath = configured.isEmpty()
        ? DataBackup::effectiveBackupDir(settings)
        : QDir::cleanPath(configured);
    backupPathButton->setText(configured.isEmpty() ? tr("选择手动备份路径")
                                             : tr("更改手动备份路径"));
    backupPathButton->setToolTip(
        tr("手动备份数据库将保存到：\n%1").arg(QDir::toNativeSeparators(currentPath)));
}

void ProfileForm::retranslateUi()
{
    bodyUI->retranslateUi(this);

    toxId->setToolTip(
        tr("点击即可复制这个 ID，其他 Tox 用户可用它添加你。\n"
           "把它分享给你的朋友即可开始聊天。\n\n"
           "这个 ID 包含 NoSpam 码（蓝色）和校验和（绿色）。"));

    // 段落标题
    if (accountSectionLabel) accountSectionLabel->setText(tr("账户信息").toUpper());
    if (toxIdSectionLabel) toxIdSectionLabel->setText(tr("Tox ID").toUpper());
    if (profileSectionLabel) profileSectionLabel->setText(tr("档案管理").toUpper());

    // 按钮文字

    if (exportButton) exportButton->setText(tr("导出数据库"));
    if (logoutProfileButton) logoutProfileButton->setText(tr("注销账号", "button text"));
    if (exitAppButton) exitAppButton->setText(tr("退出账号", "button text"));

    // 悬停提示随语言切换一起更新
    if (exportButton)
        exportButton->setToolTip(tr("把当前账户导出为压缩包存到桌面，换机或备份时使用。", "tooltip"));
    if (changePassButton)
        changePassButton->setToolTip(tr("修改当前账户的登录密码。", "tooltip"));
    if (logoutProfileButton)
        logoutProfileButton->setToolTip(
            tr("退出当前登录并返回登录界面。账户、聊天记录和设置都会保留，重新输入密码即可再次登录。", "tooltip"));
    if (exitAppButton)
        exitAppButton->setToolTip(tr("关闭 qTox 程序。聊天记录会先保存，下次启动可恢复未读消息。", "tooltip"));
    if (selfDestructButton) selfDestructButton->setText(tr("销毁数据库"));

    // 【自定义】数据自动备份按钮文字（说明文字在悬停提示里，见构造函数）
    if (autoBackupToggle) autoBackupToggle->setText(tr("自动备份数据"));
    updateBackupPathButton();
    if (backupNowButton) backupNowButton->setText(tr("手动备份数据库"));

    setPasswordButtonsText();
}
