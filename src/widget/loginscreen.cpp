/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "loginscreen.h"
#include "src/widget/tool/combopopuplayout.h"
#include "windowgeometrycontroller.h"

#include "src/core/core.h"
#include "src/core/toxid.h"
#include "src/ipc.h"
#include "src/net/toxuri.h"
#include "src/persistence/errorlogpath.h"
#include "src/persistence/profile.h"
#include "src/persistence/profilelocker.h"
#include "src/persistence/settings.h"
#include "src/widget/form/setpassworddialog.h"
#include "src/widget/passwordedit.h"
#include "src/widget/style.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/tool/profileimporter.h"
#include "src/widget/tool/themedcomboarrow.h"
#include "src/widget/translator.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QApplication>
#include <QPainter>
#include <QTimer>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFont>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWindow>
#include <QSettings>
#include <QByteArray>
#include <QGraphicsDropShadowEffect>
#include <QInputDialog>
#include <QScreen>
#include <QShowEvent>
#include <QHideEvent>
#include <QMoveEvent>
#include <QCursor>
#include <QDebug>
#include <climits>

static void crashLog(const char* msg)
{
    qtoxDiagnosticTrace("interaction", "%s", msg);
}

namespace {

constexpr int loginGeometryRevision = 3;
constexpr int defaultLoginWidth = 900;
constexpr int defaultLoginHeight = 500;

#ifndef Q_OS_ANDROID
void profileLoadFailure(QWidget* parent, const QString& message)
{
    QMessageBox msgBox(parent);
    msgBox.setIcon(QMessageBox::Critical);
    msgBox.setText(message);
    msgBox.exec();
}
#endif

QSettings rememberPassSettings(const Paths& paths)
{
    return QSettings(paths.getAppDataDirPath() + QLatin1String("qtox_remember.ini"), QSettings::IniFormat);
}

QString obfuscatePass(const QString& plain)
{
    QByteArray raw = plain.toUtf8();
    const quint8 key = 0x5A;
    for (int i = 0; i < raw.size(); ++i) {
        raw[i] = raw[i] ^ key;
    }
    return QString::fromLatin1(raw.toBase64());
}

QString deobfuscatePass(const QString& enc)
{
    if (enc.isEmpty()) {
        return QString();
    }
    QByteArray raw = QByteArray::fromBase64(enc.toLatin1());
    const quint8 key = 0x5A;
    for (int i = 0; i < raw.size(); ++i) {
        raw[i] = raw[i] ^ key;
    }
    return QString::fromUtf8(raw);
}

bool saveRememberedPass(const Paths& paths, const QString& profileName, bool remember, const QString& pass)
{
    QSettings s = rememberPassSettings(paths);
    const QString iniPath = paths.getAppDataDirPath() + QLatin1String("qtox.ini");
    s.beginGroup(QStringLiteral("rememberPass"));
    const QString key = profileName.trimmed();
    if (remember && !pass.isEmpty()) {
        s.setValue(key, obfuscatePass(pass));
    } else {
        s.remove(key);
    }
    s.endGroup();
    s.sync();
    const QString back = QSettings(iniPath, QSettings::IniFormat)
                             .value(QLatin1String("rememberPass/") + key).toString();
    crashLog(QString("remember: save name='%1' remember=%2 pass.size=%3 ini=%4 reRead.size=%5")
                 .arg(key).arg(remember).arg(pass.size()).arg(iniPath).arg(back.size())
                 .toUtf8().constData());
    return true;
}

QString loadRememberedPass(const Paths& paths, const QString& profileName)
{
    QSettings s = rememberPassSettings(paths);
    s.beginGroup(QStringLiteral("rememberPass"));
    const QString enc = s.value(profileName.trimmed()).toString();
    s.endGroup();
    const QString real = deobfuscatePass(enc);
    crashLog(QString("remember: load name='%1' stored.size=%2 got.size=%3")
                 .arg(profileName.trimmed()).arg(enc.size()).arg(real.size())
                 .toUtf8().constData());
    return real;
}

bool saveRememberState(const Paths& paths, const QString& profileName, bool remember)
{
    QSettings s = rememberPassSettings(paths);
    s.beginGroup(QStringLiteral("rememberState"));
    s.setValue(profileName.trimmed(), remember);
    s.endGroup();
    s.sync();
    return true;
}

bool loadRememberState(const Paths& paths, const QString& profileName, bool defaultVal)
{
    QSettings s = rememberPassSettings(paths);
    s.beginGroup(QStringLiteral("rememberState"));
    bool val = s.value(profileName.trimmed(), defaultVal).toBool();
    s.endGroup();
    return val;
}

} // namespace

// ═══════════════════════════════════════════════════════
//  Android UI（保持不变）
// ═══════════════════════════════════════════════════════
#ifdef Q_OS_ANDROID
#include <QSpacerItem>
#include <QScreen>
#include <QGuiApplication>
#include "mobilepalette.h"

void LoginScreen::setupAndroidUi()
{
    using MobilePalette::Mode;
    const Mode mode = MobilePalette::currentMode(style);
    const QColor winBg = MobilePalette::windowBackground(mode);
    const QColor surfElev = MobilePalette::surfaceElevated(mode);
    const QColor text = MobilePalette::primaryText(mode);
    const QColor sub = MobilePalette::secondaryText(mode);
    const QColor line = MobilePalette::border(mode);
    const QColor accent = MobilePalette::accent();
    const QColor accentPressed = MobilePalette::accentPressed();

    QLayout* oldLayout = layout();
    if (oldLayout) {
        QLayoutItem* item;
        while ((item = oldLayout->takeAt(0)) != nullptr) {
            if (item->widget()) item->widget()->setParent(nullptr);
            delete item;
        }
        delete oldLayout;
    }

    setStyleSheet("");
    setWindowFlags(Qt::FramelessWindowHint);
    showFullScreen();

    QScreen* screen = QGuiApplication::primaryScreen();
    int screenW = screen ? screen->size().width() : 400;
    int screenH = screen ? screen->size().height() : 700;
    int sideMargin = qMax(32, screenW / 10);
    int topMargin = qMax(40, screenH / 8);

    QWidget* container = new QWidget(this);
    QVBoxLayout* mainLayout = new QVBoxLayout(container);
    mainLayout->setContentsMargins(sideMargin, topMargin, sideMargin, 0);
    mainLayout->setSpacing(0);
    setLayout(mainLayout);

    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, winBg);
    setPalette(pal);
    setStyleSheet(QStringLiteral(
                      "QWidget#LoginScreen { background: %1; }"
                      "QLabel { background: transparent; color: %2; }")
                      .arg(winBg.name(), text.name()));

    QLabel* logo = new QLabel(container);
    logo->setPixmap(QPixmap(":/img/login_logo.svg"));
    logo->setScaledContents(true);
    logo->setFixedSize(72, 72);
    logo->setAlignment(Qt::AlignCenter);
    mainLayout->addWidget(logo, 0, Qt::AlignCenter);
    mainLayout->addSpacing(16);

    QLabel* title = new QLabel("qTox", container);
    QFont titleFont = title->font();
    titleFont.setPixelSize(28);
    titleFont.setBold(true);
    title->setFont(titleFont);
    title->setAlignment(Qt::AlignCenter);
    QPalette titlePal = title->palette();
    titlePal.setColor(QPalette::WindowText, text);
    title->setPalette(titlePal);
    mainLayout->addWidget(title);
    mainLayout->addSpacing(topMargin / 2);

    androidStacked = new QStackedWidget(container);
    androidStacked->setAutoFillBackground(false);
    mainLayout->addWidget(androidStacked, 1);

    const QString inputSS = QStringLiteral(
        "QLineEdit { border: 1px solid %1; border-radius: 10px; padding: 12px 16px;"
        "  font-size: 15px; background: %2; color: %3; }"
        "QLineEdit:focus { border: 2px solid %4; }"
        "QLineEdit::placeholder { color: %5; }"
    ).arg(line.name(), surfElev.name(), text.name(), accent.name(), sub.name());
    const QString comboSS = QStringLiteral(
        "QComboBox { border: 1px solid %1; border-radius: 10px; padding: 12px 16px;"
        "  font-size: 15px; background: %2; color: %3; }"
        "QComboBox:focus { border: 2px solid %4; }"
        "QComboBox::drop-down { border: none; width: 40px; }"
        "QComboBox::down-arrow { image: url(\"%5\"); width: 12px; height: 12px; }"
    ).arg(line.name(), surfElev.name(), text.name(), accent.name(),
          style.getImagePath("ui/comboDownArrow.svg", themeColor));
    const QString primaryBtnSS = QStringLiteral(
        "QPushButton { background: %1; color: #ffffff; border: none; border-radius: 24px;"
        "  font-size: 16px; font-weight: bold; }"
        "QPushButton:pressed { background: %2; }"
    ).arg(accent.name(), accentPressed.name());
    const QString textBtnSS = QStringLiteral(
        "QPushButton { background: transparent; color: %1; border: none; font-size: 14px; }"
        "QPushButton:pressed { color: %2; }"
    ).arg(accent.name(), accentPressed.name());

    QWidget* newPage = new QWidget();
    QVBoxLayout* newLayout = new QVBoxLayout(newPage);
    newLayout->setContentsMargins(0, 0, 0, 0);
    newLayout->setSpacing(12);
    newLayout->addSpacing(8);

    androidNewUser = new QLineEdit(newPage);
    androidNewUser->setPlaceholderText(tr("用户名"));
    androidNewUser->setMaxLength(64);
    androidNewUser->setMinimumHeight(52);
    androidNewUser->setStyleSheet(inputSS);
    newLayout->addWidget(androidNewUser);

    androidNewPass = new QLineEdit(newPage);
    androidNewPass->setEchoMode(QLineEdit::Password);
    androidNewPass->setPlaceholderText(tr("密码（可选，至少 6 个字符）"));
    androidNewPass->setMinimumHeight(52);
    androidNewPass->setStyleSheet(inputSS);
    newLayout->addWidget(androidNewPass);

    androidNewPassConfirm = new QLineEdit(newPage);
    androidNewPassConfirm->setEchoMode(QLineEdit::Password);
    androidNewPassConfirm->setPlaceholderText(tr("确认密码"));
    androidNewPassConfirm->setMinimumHeight(52);
    androidNewPassConfirm->setStyleSheet(inputSS);
    newLayout->addWidget(androidNewPassConfirm);

    androidPassStrength = new QProgressBar(newPage);
    androidPassStrength->setRange(0, 100);
    androidPassStrength->setValue(0);
    androidPassStrength->setTextVisible(false);
    androidPassStrength->setFixedHeight(6);
    androidPassStrength->setStyleSheet(QStringLiteral(
        "QProgressBar { border: none; background: %1; border-radius: 3px; }"
        "QProgressBar::chunk { background: %2; border-radius: 3px; }"
    ).arg(line.name(), accent.name()));
    newLayout->addWidget(androidPassStrength);
    newLayout->addSpacing(8);

    androidCreateBtn = new QPushButton(tr("创建档案"), newPage);
    androidCreateBtn->setMinimumHeight(52);
    androidCreateBtn->setStyleSheet(primaryBtnSS);
    newLayout->addWidget(androidCreateBtn);
    newLayout->addStretch(1);

    androidGoLoginBtn = new QPushButton(tr("已有档案？加载它"), newPage);
    androidGoLoginBtn->setStyleSheet(textBtnSS);
    newLayout->addWidget(androidGoLoginBtn, 0, Qt::AlignCenter);
    newLayout->addSpacing(8);
    connect(androidGoLoginBtn, &QPushButton::clicked, this, &LoginScreen::onLoginPageClicked);
    androidStacked->addWidget(newPage);

    QWidget* loginPage = new QWidget();
    QVBoxLayout* loginLayout = new QVBoxLayout(loginPage);
    loginLayout->setContentsMargins(0, 0, 0, 0);
    loginLayout->setSpacing(12);
    loginLayout->addSpacing(8);

    androidUsernames = new QComboBox(loginPage);
    androidUsernames->setMinimumHeight(52);
    androidUsernames->setStyleSheet(comboSS);
    loginLayout->addWidget(androidUsernames);

    androidLoginPass = new QLineEdit(loginPage);
    androidLoginPass->setEchoMode(QLineEdit::Password);
    androidLoginPass->setPlaceholderText(tr("密码"));
    androidLoginPass->setMinimumHeight(52);
    androidLoginPass->setStyleSheet(inputSS);
    loginLayout->addWidget(androidLoginPass);

    androidAutoLogin = new QCheckBox(tr("自动加载"), loginPage);
    androidAutoLogin->setStyleSheet(QStringLiteral("QCheckBox { font-size: 14px; color: %1; spacing: 8px; }")
                                        .arg(sub.name()));
    loginLayout->addWidget(androidAutoLogin);
    loginLayout->addSpacing(8);

    androidLoginBtn = new QPushButton(tr("登录"), loginPage);
    androidLoginBtn->setMinimumHeight(52);
    androidLoginBtn->setStyleSheet(primaryBtnSS);
    loginLayout->addWidget(androidLoginBtn);
    loginLayout->addSpacing(4);

    androidImportBtn = new QPushButton(tr("导入档案"), loginPage);
    androidImportBtn->setStyleSheet(textBtnSS);
    loginLayout->addWidget(androidImportBtn, 0, Qt::AlignCenter);
    loginLayout->addSpacing(4);

    androidGoNewBtn = new QPushButton(tr("创建新档案"), loginPage);
    androidGoNewBtn->setStyleSheet(textBtnSS);
    loginLayout->addWidget(androidGoNewBtn, 0, Qt::AlignCenter);
    loginLayout->addSpacing(8);
    connect(androidGoNewBtn, &QPushButton::clicked, this, &LoginScreen::onNewProfilePageClicked);
    loginLayout->addStretch(1);
    androidStacked->addWidget(loginPage);

    connect(androidCreateBtn, &QPushButton::clicked, this, &LoginScreen::onCreateNewProfile);
    connect(androidNewUser, &QLineEdit::returnPressed, this, &LoginScreen::onCreateNewProfile);
    connect(androidNewPass, &QLineEdit::returnPressed, this, &LoginScreen::onCreateNewProfile);
    connect(androidNewPassConfirm, &QLineEdit::returnPressed, this, &LoginScreen::onCreateNewProfile);
    connect(androidLoginBtn, &QPushButton::clicked, this, &LoginScreen::onLogin);
    connect(androidUsernames, &QComboBox::currentTextChanged, this, &LoginScreen::onLoginUsernameSelected);
    connect(androidLoginPass, &QLineEdit::returnPressed, this, &LoginScreen::onLogin);
    connect(androidNewPass, &QLineEdit::textChanged, this, &LoginScreen::onPasswordEdited);
    connect(androidNewPassConfirm, &QLineEdit::textChanged, this, &LoginScreen::onPasswordEdited);
    connect(androidAutoLogin, &QCheckBox::checkStateChanged, this,
            [this](Qt::CheckState state) { emit autoLoginChanged(state == Qt::CheckState::Checked); });
    connect(androidImportBtn, &QPushButton::clicked, this, &LoginScreen::onImportProfile);
}
#endif

// ═══════════════════════════════════════════════════════
//  构造 / 析构
// ═══════════════════════════════════════════════════════
LoginScreen::LoginScreen(Paths& paths_, Style& style, int themeColor,
                         const QString& initialProfileName, QWidget* parent)
    : QDialog(parent)
    , quitShortcut{QKeySequence(Qt::CTRL | Qt::Key_Q), this}
    , paths{paths_}
    , style{style}
    , themeColor{themeColor}
{
    WindowGeometryController::installDiagnostics(this);
#ifdef Q_OS_ANDROID
    setupAndroidUi();
#else
    setupDesktopUi();
#endif

    connect(&quitShortcut, &QShortcut::activated, this, &LoginScreen::close);
    style.connectThemeReload(this, [this] { reloadTheme(); });

    reset(initialProfileName);
    retranslateUi();
    reloadTheme();
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        if (isVisible()) saveLoginPosition();
    });
    // 在首次显示前完整恢复位置和客户区大小，避免先显示再跳动。
    restoreLoginPosition();
    Translator::registerHandler([this] { retranslateUi(); }, this);
}

LoginScreen::~LoginScreen()
{
    WindowGeometryController::stopDiagnostics(this);
    Translator::unregister(this);
}

// ═══════════════════════════════════════════════════════
//  桌面端 UI 构建（左右分栏）
// ═══════════════════════════════════════════════════════
void LoginScreen::setupDesktopUi()
{
    setProperty("qtoxPreserveWindowGeometry", true);
    setWindowFlags(windowFlags() & ~Qt::WindowMaximizeButtonHint);
    // 窗口独立记忆，界面缩放只影响滚动区内部的内容。
    const qreal scale = Style::uiScaleFactor();
    const auto sv = [&scale](int v) -> int { return qRound(v * scale); };

    // 主横向布局
    auto* windowLayout = new QVBoxLayout(this);
    windowLayout->setContentsMargins(0, 0, 0, 0);
    windowLayout->setSizeConstraint(QLayout::SetNoConstraint);
    desktopScroll = new QScrollArea(this);
    desktopScroll->setFrameShape(QFrame::NoFrame);
    desktopScroll->setWidgetResizable(true);
    desktopScroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    desktopScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    desktopScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    desktopContent = new QWidget;
    desktopScroll->setWidget(desktopContent);
    windowLayout->addWidget(desktopScroll);
    QHBoxLayout* mainLayout = new QHBoxLayout(desktopContent);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // ── 左侧品牌区 ──
    leftPanel = new QWidget(this);
    leftPanel->setObjectName("leftPanel");
    leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(sv(20), 0, sv(20), sv(20));
    leftLayout->setAlignment(Qt::AlignCenter);

    leftLayout->addStretch(3);

    // Logo — 无背景框，直接显示白色锁头 SVG
    logoLabel = new QLabel(leftPanel);
    logoLabel->setObjectName("logoLabel");
    logoLabel->setAlignment(Qt::AlignCenter);
    QPixmap logoPixmap(QStringLiteral(":/img/login_logo.svg"));
    if (!logoPixmap.isNull()) {
        logoLabel->setPixmap(logoPixmap.scaled(108, 108, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        QFont logoFont = logoLabel->font();
        logoFont.setPixelSize(48);
        logoFont.setBold(true);
        logoLabel->setFont(logoFont);
        logoLabel->setText("q");
    }
    leftLayout->addWidget(logoLabel, 0, Qt::AlignCenter);
    leftLayout->addSpacing(sv(12));

    // 标语
    taglineLabel = new QLabel(tr("端到端加密\n去中心化通信"), leftPanel);
    taglineLabel->setObjectName("taglineLabel");
    QFont tagFont = taglineLabel->font();
    tagFont.setPixelSize(sv(12));
    Style::setScaledFont(taglineLabel, tagFont);
    taglineLabel->setAlignment(Qt::AlignCenter);
    leftLayout->addWidget(taglineLabel);
    leftLayout->addStretch(4);

    mainLayout->addWidget(leftPanel);

    // ── 右侧表单区 ──
    rightPanel = new QWidget(this);
    rightPanel->setObjectName("rightPanel");
    QVBoxLayout* rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);

    // Tab 栏
    tabBar = new QWidget(rightPanel);
    tabBar->setObjectName("tabBar");
    tabBar->setMinimumHeight(sv(46));
    QHBoxLayout* tabLayout = new QHBoxLayout(tabBar);
    tabLayout->setContentsMargins(0, 0, 0, 0);
    tabLayout->setSpacing(0);

    tabLogin = new QPushButton(tr("登录"), tabBar);
    tabLogin->setObjectName("tabLogin");
    tabRegister = new QPushButton(tr("注册"), tabBar);
    tabRegister->setObjectName("tabRegister");
    for (auto* button : {tabLogin, tabRegister}) style.applyCapsuleHover(button);
    tabLayout->addWidget(tabLogin);
    tabLayout->addWidget(tabRegister);
    rightLayout->addWidget(tabBar);

    // 表单堆叠
    formStack = new QStackedWidget(rightPanel);
    formStack->setObjectName("formStack");

    // ── 登录页 ──
    QWidget* loginPage = new QWidget();
    loginFormLayout = new QVBoxLayout(loginPage);
    loginFormLayout->setContentsMargins(sv(36), sv(18), sv(36), sv(16));
    loginFormLayout->setSpacing(0);

    // 用户名
    QLabel* userLabel = new QLabel(tr("用户名"), loginPage);
    userLabel->setObjectName("fieldLabel");
    loginFormLayout->addWidget(userLabel);
    loginFormLayout->addSpacing(sv(5));

    loginUsernames = new QComboBox(loginPage);
    loginUsernames->setObjectName("loginUsernames");
    loginUsernames->setEditable(true);
    if (QLineEdit* le = loginUsernames->lineEdit()) {
        le->setMinimumHeight(sv(36));
    }
    loginFormLayout->addWidget(loginUsernames);
    loginFormLayout->addSpacing(sv(13));

    // 密码
    loginPasswordLabel = new QLabel(tr("密码"), loginPage);
    loginPasswordLabel->setObjectName("fieldLabel");
    loginFormLayout->addWidget(loginPasswordLabel);
    loginFormLayout->addSpacing(sv(5));

    loginPassword = new PasswordEdit(loginPage);
    loginPassword->setObjectName("loginPassword");
    loginPassword->setPlaceholderText(tr("输入密码（无密码可留空）"));
    loginFormLayout->addWidget(loginPassword);
    loginFormLayout->addSpacing(sv(14));

    // Toggle 行：记住密码 + 自动加载（同一排）
    QWidget* toggleRow = new QWidget(loginPage);
    QHBoxLayout* toggleLayout = new QHBoxLayout(toggleRow);
    toggleLayout->setContentsMargins(0, 0, 0, 0);
    toggleLayout->setSpacing(20);

    // 记住密码 toggle
    rememberToggle = new QWidget(toggleRow);
    QHBoxLayout* remLayout = new QHBoxLayout(rememberToggle);
    remLayout->setContentsMargins(0, 0, 0, 0);
    remLayout->setSpacing(7);
    remBtn = new ToggleSwitch(rememberToggle);
    remBtn->setObjectName("rememberToggleBtn");
    remBtn->setChecked(true);
    QLabel* remLabel = new QLabel(tr("记住密码"), rememberToggle);
    remLabel->setObjectName("toggleLabel");
    remLayout->addWidget(remBtn);
    remLayout->addWidget(remLabel);

    // 自动加载 toggle
    autoLoginToggle = new QWidget(toggleRow);
    QHBoxLayout* autoLayout = new QHBoxLayout(autoLoginToggle);
    autoLayout->setContentsMargins(0, 0, 0, 0);
    autoLayout->setSpacing(7);
    autoBtn = new ToggleSwitch(autoLoginToggle);
    autoBtn->setObjectName("autoLoginToggleBtn");
    autoBtn->setChecked(false);
    QLabel* autoLabel = new QLabel(tr("自动加载"), autoLoginToggle);
    autoLabel->setObjectName("toggleLabel");
    autoLayout->addWidget(autoBtn);
    autoLayout->addWidget(autoLabel);

    toggleLayout->addWidget(rememberToggle);
    toggleLayout->addStretch(1);
    toggleLayout->addWidget(autoLoginToggle);
    loginFormLayout->addWidget(toggleRow);
    loginFormLayout->addSpacing(sv(14));

    // 登录按钮
    loginButton = new QPushButton(tr("登 录"), loginPage);
    loginButton->setObjectName("loginButton");
    loginFormLayout->addWidget(loginButton);
    loginFormLayout->addSpacing(sv(12));

    // 底部链接行：导入档案 | 忘记密码?
    QWidget* bottomRow = new QWidget(loginPage);
    QHBoxLayout* bottomLayout = new QHBoxLayout(bottomRow);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(0);
    bottomLayout->addStretch(1);

    importLinkBtn = new QPushButton(tr("导入档案"), bottomRow);
    importLinkBtn->setObjectName("linkBtn");
    importLinkBtn->setFlat(true);
    importLinkBtn->setCursor(Qt::PointingHandCursor);
    QLabel* sepLabel = new QLabel("|", bottomRow);
    sepLabel->setObjectName("sepLabel");
    forgotPassBtn = new QPushButton(tr("忘记密码?"), bottomRow);
    forgotPassBtn->setObjectName("linkBtn");
    forgotPassBtn->setFlat(true);
    forgotPassBtn->setCursor(Qt::PointingHandCursor);

    bottomLayout->addWidget(importLinkBtn);
    bottomLayout->addSpacing(sv(14));
    bottomLayout->addWidget(sepLabel);
    bottomLayout->addSpacing(sv(14));
    bottomLayout->addWidget(forgotPassBtn);
    bottomLayout->addStretch(1);
    loginFormLayout->addWidget(bottomRow);
    loginFormLayout->addStretch(1);

    formStack->addWidget(loginPage);

    // ── 注册页 ──
    QWidget* registerPage = new QWidget();
    regFormLayout = new QVBoxLayout(registerPage);
    regFormLayout->setContentsMargins(sv(36), sv(18), sv(36), sv(16));
    regFormLayout->setSpacing(0);

    QLabel* regUserLabel = new QLabel(tr("用户名"), registerPage);
    regUserLabel->setObjectName("fieldLabel");
    regFormLayout->addWidget(regUserLabel);
    regFormLayout->addSpacing(sv(5));

    newUsername = new QLineEdit(registerPage);
    newUsername->setObjectName("newUsername");
    newUsername->setMaxLength(64);
    newUsername->setPlaceholderText(tr("输入新档案名"));
    regFormLayout->addWidget(newUsername);
    regFormLayout->addSpacing(sv(13));

    QLabel* regPassLabel = new QLabel(tr("密码"), registerPage);
    regPassLabel->setObjectName("fieldLabel");
    regFormLayout->addWidget(regPassLabel);
    regFormLayout->addSpacing(sv(5));

    newPass = new PasswordEdit(registerPage);
    newPass->setObjectName("newPass");
    newPass->setPlaceholderText(tr("可选，至少 6 个字符"));
    regFormLayout->addWidget(newPass);
    regFormLayout->addSpacing(sv(6));

    QLabel* regPassConfirmLabel = new QLabel(tr("确认密码"), registerPage);
    regPassConfirmLabel->setObjectName("fieldLabel");
    regFormLayout->addWidget(regPassConfirmLabel);
    regFormLayout->addSpacing(sv(5));

    newPassConfirm = new PasswordEdit(registerPage);
    newPassConfirm->setObjectName("newPassConfirm");
    newPassConfirm->setPlaceholderText(tr("再次输入密码"));
    regFormLayout->addWidget(newPassConfirm);
    regFormLayout->addSpacing(sv(22));

    createAccountButton = new QPushButton(tr("创建档案"), registerPage);
    createAccountButton->setObjectName("createAccountButton");
    regFormLayout->addWidget(createAccountButton);
    regFormLayout->addStretch(1);

    formStack->addWidget(registerPage);
    rightLayout->addWidget(formStack, 1);

    mainLayout->addWidget(rightPanel, 1);

    // ── 信号连接 ──
    connect(tabLogin, &QPushButton::clicked, this, &LoginScreen::onLoginPageClicked);
    connect(tabRegister, &QPushButton::clicked, this, &LoginScreen::onNewProfilePageClicked);

    connect(loginButton, &QPushButton::clicked, this, &LoginScreen::onLogin);
    connect(loginPassword, &QLineEdit::returnPressed, this, &LoginScreen::onLogin);
    connect(loginUsernames, &QComboBox::currentTextChanged, this, &LoginScreen::onLoginUsernameSelected);

    connect(importLinkBtn, &QPushButton::clicked, this, &LoginScreen::onImportProfile);
    connect(forgotPassBtn, &QPushButton::clicked, this, &LoginScreen::onForgotPassword);

    connect(createAccountButton, &QPushButton::clicked, this, &LoginScreen::onCreateNewProfile);
    connect(newUsername, &QLineEdit::returnPressed, this, &LoginScreen::onCreateNewProfile);
    connect(newPass, &QLineEdit::returnPressed, this, &LoginScreen::onCreateNewProfile);
    connect(newPassConfirm, &QLineEdit::returnPressed, this, &LoginScreen::onCreateNewProfile);
    connect(newPass, &QLineEdit::textChanged, this, &LoginScreen::onPasswordEdited);
    connect(newPassConfirm, &QLineEdit::textChanged, this, &LoginScreen::onPasswordEdited);

    // 状态与外观统一由公用胶囊开关处理，恢复状态不会触发自动登录操作。
    connect(autoBtn, &ToggleSwitch::clicked, this, [this](bool checked) {
        emit autoLoginChanged(checked);
    });

    // 【自定义修复】构建完成后统一按当前缩放刷新一次布局尺寸
    applyDesktopScale();
}

/**
 * @brief 按界面缩放档位统一刷新桌面登录界面的固定尺寸、间距与字号。
 *
 * 【自定义修复·界面放大后登录界面显示异常】
 * 登录窗口随表单大小调整，超出可用屏幕时通过滚动区保持控件可访问。
 * 此前只有窗口和样式表字号随缩放变化，而左侧栏宽度、Logo 尺寸、输入框/
 * 按钮高度、布局边距、开关滑块尺寸等全部写死，放大后字体变大就会把文字
 * 顶出输入框、按钮被裁切。现在所有这些几何量都在此集中按缩放换算，
 * 由 setupDesktopUi() 与 reloadTheme() 调用，保证随缩放档位实时一致。
 */
void LoginScreen::applyDesktopScale()
{
    if (leftPanel == nullptr)
        return;

    const qreal scale = Style::uiScaleFactor();
    const auto sv = [&scale](int v) -> int { return qRound(v * scale); };

    // 左侧品牌区
    leftPanel->setFixedWidth(sv(210));
    leftLayout->setContentsMargins(sv(20), 0, sv(20), sv(20));
    logoLabel->setFixedSize(sv(120), sv(120));
    QFont tagFont = taglineLabel->font();
    tagFont.setPixelSize(sv(12));
    Style::setScaledFont(taglineLabel, tagFont);

    // Tab 栏
    tabBar->setMinimumHeight(sv(46));

    // 表单页边距
    loginFormLayout->setContentsMargins(sv(36), sv(18), sv(36), sv(16));
    regFormLayout->setContentsMargins(sv(36), sv(18), sv(36), sv(16));

    // 输入框高度
    // 【自定义修复·用户名跑到输入框底部 / 输入框变窄】
    // loginUsernames 是可编辑下拉框(QComboBox)，其可见文字由内部 QLineEdit 承载。
    // 之前只给内部 QLineEdit 设最小高度、又给它单独加内边距，导致它与下拉框外框的
    // 垂直对齐错位：文字被顶到底部，且整框看起来变矮。这里改为给**下拉框本身**设
    // 最小高度（内部行编辑自动居中），并把边框/内边距统一放在下拉框上（见 reloadTheme），
    // 内部行编辑保持无边框、透明、零内边距，文字即可居中显示。
    if (loginUsernames) {
        loginUsernames->setMinimumHeight(sv(40));
        if (loginUsernames->lineEdit())
            loginUsernames->lineEdit()->setMinimumHeight(0);
    }
    for (QLineEdit* le : {static_cast<QLineEdit*>(loginPassword),
                          static_cast<QLineEdit*>(newUsername),
                          static_cast<QLineEdit*>(newPass),
                          static_cast<QLineEdit*>(newPassConfirm)}) {
        if (le)
            le->setMinimumHeight(sv(36));
    }

    // 按钮高度
    if (loginButton)
        loginButton->setMinimumHeight(sv(30));
    if (createAccountButton)
        createAccountButton->setMinimumHeight(sv(28));

    for (auto* toggle : {remBtn, autoBtn}) {
        if (toggle) {
            toggle->setFixedSize(toggle->sizeHint());
            toggle->update();
        }
    }

    // 链接按钮字号
    QFont linkFont;
    linkFont.setPixelSize(sv(12));
    for (QPushButton* b : {importLinkBtn, forgotPassBtn}) {
        if (b)
            Style::setScaledFont(b, linkFont);
    }
    // 开关标签字号
    for (QWidget* w : {rememberToggle, autoLoginToggle}) {
        if (!w)
            continue;
        for (QLabel* lbl : w->findChildren<QLabel*>("toggleLabel"))
            Style::setScaledFont(lbl, linkFont);
    }
}

// ═══════════════════════════════════════════════════════
//  功能方法
// ═══════════════════════════════════════════════════════
void LoginScreen::selectProfile(const QString& name)
{
#ifdef Q_OS_ANDROID
    androidUsernames->setCurrentText(name);
    androidStacked->setCurrentIndex(1);
    androidLoginPass->setFocus();
#else
    loginUsernames->setCurrentText(name);
    formStack->setCurrentIndex(0);
    loginPassword->setFocus();
#endif
}

void LoginScreen::initAutoLoginState(bool enabled)
{
#ifndef Q_OS_ANDROID
    if (autoBtn) autoBtn->setChecked(enabled);
#endif
}

void LoginScreen::reset(const QString& initialProfileName)
{
    loginPending = false;
    loginSucceeded = false;
#ifndef Q_OS_ANDROID
    if (loginButton) loginButton->setEnabled(true);
#endif
#ifdef Q_OS_ANDROID
    androidNewUser->clear();
    androidNewPass->clear();
    androidNewPassConfirm->clear();
    androidLoginPass->clear();
    androidUsernames->clear();
#else
    newUsername->clear();
    newPass->clear();
    newPassConfirm->clear();
    loginPassword->clear();
    loginUsernames->clear();
#endif

    const QStringList allProfileNames = Profile::getAllProfileNames(paths);

    if (allProfileNames.isEmpty()) {
#ifdef Q_OS_ANDROID
        androidStacked->setCurrentIndex(0);
        androidNewUser->setFocus();
#else
        formStack->setCurrentIndex(1);
        newUsername->setFocus();
#endif
    } else {
        for (const QString& profileName : allProfileNames) {
#ifdef Q_OS_ANDROID
            androidUsernames->addItem(profileName);
#else
            loginUsernames->addItem(profileName);
#endif
        }

#ifdef Q_OS_ANDROID
        androidUsernames->setCurrentText(initialProfileName);
        androidStacked->setCurrentIndex(1);
        androidLoginPass->setFocus();
#else
        loginUsernames->setCurrentText(initialProfileName);
        formStack->setCurrentIndex(0);
        loginPassword->setFocus();
#endif
    }
}

void LoginScreen::onProfileLoaded()
{
    loginSucceeded = true;
    loginPending = false;
    crashLog("onProfileLoaded: entry");
#ifdef Q_OS_ANDROID
    setResult(QDialog::Accepted);
    QTimer::singleShot(0, this, [this]() {
        crashLog("onProfileLoaded timer: hiding dialog");
        hide();
        crashLog("onProfileLoaded timer: emitting finished");
        emit finished(QDialog::Accepted);
        crashLog("onProfileLoaded timer: done");
    });
#else
    accept();
#endif
    crashLog("onProfileLoaded: done");
}

void LoginScreen::onProfileLoadFailed()
{
    if (loginSucceeded || !loginPending) return;
    loginPending = false;
#ifndef Q_OS_ANDROID
    loginButton->setEnabled(true);
#else
    androidLoginBtn->setEnabled(true);
#endif
#ifdef Q_OS_ANDROID
    emit failure(tr("登录"), tr("密码错误。"));
    androidLoginPass->setFocus();
    androidLoginPass->selectAll();
#else
    profileLoadFailure(this, tr("密码错误。"));
    loginPassword->setFocus();
    loginPassword->selectAll();
#endif
}

void LoginScreen::onAutoLoginChanged(bool state)
{
#ifdef Q_OS_ANDROID
    androidAutoLogin->setChecked(state);
#else
    if (autoBtn) autoBtn->setChecked(state);
#endif
}

bool LoginScreen::event(QEvent* event)
{
    switch (event->type()) {
#ifdef Q_OS_MAC
    case QEvent::WindowActivate:
    case QEvent::WindowStateChange:
        emit windowStateChanged(windowState());
        break;
#endif
    default:
        break;
    }
    return QWidget::event(event);
}

// 无历史位置时，在首次显示前按当前屏幕居中。
void LoginScreen::centerOnScreen()
{
#ifndef Q_OS_ANDROID
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    if (screen == nullptr) {
        qDebug() << "[LoginPos] centerOnScreen: no screen found";
        return;
    }
    const QRect avail = screen->availableGeometry();
    const QRect frame = frameGeometry();
    const QPoint targetTopLeft =
        avail.topLeft()
        + QPoint((avail.width() - frame.width()) / 2, (avail.height() - frame.height()) / 2);
    if (targetTopLeft != frame.topLeft()) {
        qDebug() << "[LoginPos] centerOnScreen: screen=" << screen->name()
                 << " primary=" << QGuiApplication::primaryScreen()->name()
                 << " avail=" << avail << " frame=" << frame << " target=" << targetTopLeft;
        move(targetTopLeft);
    } else {
        qDebug() << "[LoginPos] centerOnScreen: already centered at" << targetTopLeft;
    }
#endif
}

void LoginScreen::restoreLoginPosition()
{
#ifndef Q_OS_ANDROID
    // 独立小文件记录登录窗位置：Settings::saveGlobal() 会执行 s.clear() 重写 qtox.ini，
    // 写入 qtox.ini 的键会被清掉，故不能放进去。
    // 用自定义 "x,y,w,h" 字符串存储，绕开 QSettings 对 QRect(@Rect) 序列化的不确定性。
    QSettings s(paths.getAppDataDirPath() + QLatin1String("loginpos.ini"), QSettings::IniFormat);
    const QString raw = s.value("windowGeometry").toString();
    const int savedRevision = s.value("geometryRevision", 0).toInt();
    WindowGeometryController::traceGeometry(this, QStringLiteral("读取登录位置 文件=%1 原值=%2").arg(s.fileName(), raw));

    QRect saved;
    const QStringList parts = raw.split(u',');
    if (parts.size() == 4) {
        bool ok0 = false, ok1 = false, ok2 = false, ok3 = false;
        const int x = parts[0].toInt(&ok0);
        const int y = parts[1].toInt(&ok1);
        const int w = parts[2].toInt(&ok2);
        const int h = parts[3].toInt(&ok3);
        if (ok0 && ok1 && ok2 && ok3 && w > 0 && h > 0) {
            saved = QRect(x, y, w, h);
        }
    }
    if (saved.isNull() || saved.width() <= 0 || saved.height() <= 0
        || savedRevision < loginGeometryRevision) {
        qDebug() << "[LoginPos] restoreLoginPosition: no/empty saved geometry (raw='" << raw
                 << "') -> centerOnScreen";
        // 首次按内容确定紧凑高度，空间足够时完整显示表单；后续尊重用户记忆的尺寸。
        // 文本、字体和样式都就绪后再测量，避免沿用更新前的内容尺寸。
        if (desktopContent && desktopContent->layout()) {
            desktopContent->ensurePolished();
            desktopContent->layout()->activate();
        }
        const QSize content = desktopContent
            ? desktopContent->minimumSizeHint().expandedTo(desktopContent->minimumSize())
            : QSize();
        const qreal scale = Style::uiScaleFactor();
        const int layoutAllowance = qRound(8 * scale);
        const QSize preferred(qMax(qRound(defaultLoginWidth * scale), content.width() + layoutAllowance),
                              qMax(qRound(defaultLoginHeight * scale), content.height() + layoutAllowance));
        Style::fitWindowToScreen(this, preferred, false);
        centerOnScreen();
        s.setValue("geometryRevision", loginGeometryRevision);
        s.sync();
        WindowGeometryController::traceGeometry(this, QStringLiteral("登录窗口首次使用初始大小"));
        return;
    }
    qDebug() << "[LoginPos] restoreLoginPosition: saved geometry from loginpos.ini:" << saved;

    const QRect target = WindowGeometryController::reachableGeometryFor(this, saved);
    WindowGeometryController::applyWindowGeometry(this, target);
    WindowGeometryController::traceGeometry(this, QStringLiteral("登录窗口已恢复记忆大小和位置"));
#endif
}

void LoginScreen::saveLoginPosition()
{
#ifndef Q_OS_ANDROID
    const QRect g(pos(), size());
    if (isMinimized() || !WindowGeometryController::isReachableGeometry(this, g)) {
        return;
    }
    const QString raw = QStringLiteral("%1,%2,%3,%4")
                            .arg(g.x())
                            .arg(g.y())
                            .arg(g.width())
                            .arg(g.height());
    QSettings s(paths.getAppDataDirPath() + QLatin1String("loginpos.ini"), QSettings::IniFormat);
    s.setValue("windowGeometry", raw);
    s.setValue("geometryRevision", loginGeometryRevision);
    s.sync();
    WindowGeometryController::traceGeometry(this, QStringLiteral("写入登录位置 文件=%1 原值=%2 状态=%3").arg(s.fileName(), raw).arg(int(s.status())));
    qDebug() << "[LoginPos] saveLoginPosition:" << g;
#endif
}

void LoginScreen::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    qDebug() << "[LoginPos] showEvent: screens count=" << QGuiApplication::screens().size()
             << " current=" << (screen() != nullptr ? screen()->name() : "(none)")
             << " this(frame=" << frameGeometry() << ")";
}

void LoginScreen::hideEvent(QHideEvent* event)
{
    saveLoginPosition();
    QDialog::hideEvent(event);
}

void LoginScreen::moveEvent(QMoveEvent* event)
{
    QDialog::moveEvent(event);
#ifndef Q_OS_ANDROID
    if (event->pos() != lastLoggedMovePos) {
        lastLoggedMovePos = event->pos();
        qDebug() << "[LoginPos] moveEvent -> pos=" << event->pos()
                 << " frame=" << frameGeometry() << " visible=" << isVisible();
    }
#endif
}

void LoginScreen::onNewProfilePageClicked()
{
#ifdef Q_OS_ANDROID
    androidStacked->setCurrentIndex(0);
#else
    formStack->setCurrentIndex(1);
    tabLogin->setProperty("active", false);
    tabRegister->setProperty("active", true);
    reloadTheme();
#endif
}

void LoginScreen::onLoginPageClicked()
{
#ifdef Q_OS_ANDROID
    androidStacked->setCurrentIndex(1);
#else
    formStack->setCurrentIndex(0);
    tabLogin->setProperty("active", true);
    tabRegister->setProperty("active", false);
    reloadTheme();
#endif
}

void LoginScreen::onCreateNewProfile()
{
    if (loginPending || loginSucceeded) return;
#ifdef Q_OS_ANDROID
    const QString name = androidNewUser->text();
    const QString pass = androidNewPass->text();
#else
    const QString name = newUsername->text();
    const QString pass = newPass->text();
#endif
    const QString failureTitle = tr("无法创建新档案");

    if (name.isEmpty()) {
        emit failure(failureTitle, tr("用户名不能为空。"));
        return;
    }

    if (pass.size() != 0 && pass.size() < 6) {
        emit failure(failureTitle, tr("密码长度必须至少为 6 个字符。"));
        return;
    }

#ifdef Q_OS_ANDROID
    if (androidNewPassConfirm->text() != pass) {
#else
    if (newPassConfirm->text() != pass) {
#endif
        emit failure(failureTitle, tr("两次输入的密码不一致。\n"
                                      "请确保两次输入相同的密码。"));
        return;
    }

    if (Profile::exists(name, paths)) {
        emit failure(failureTitle, tr("已存在同名档案。"));
        return;
    }

    loginPending = true;
    emit createNewProfile(name, pass);
}

void LoginScreen::onLoginUsernameSelected(const QString& name)
{
    if (name.isEmpty())
        return;

#ifdef Q_OS_ANDROID
    androidLoginPass->clear();
    if (Profile::isEncrypted(name, paths)) {
        androidLoginPass->show();
        androidAutoLogin->hide();
    } else {
        androidLoginPass->hide();
        androidAutoLogin->show();
    }
#else
    loginPassword->clear();
    if (Profile::isEncrypted(name, paths)) {
        loginPasswordLabel->show();
        loginPassword->show();
        const QString saved = loadRememberedPass(paths, name);
        if (!saved.isEmpty()) {
            loginPassword->setText(saved);
        }
    } else {
        loginPasswordLabel->hide();
        loginPassword->hide();
    }
    // 恢复该配置文件的"记住密码"开关状态
    bool rememberOn = loadRememberState(paths, name, true);
    if (remBtn) remBtn->setChecked(rememberOn);
#endif
}

void LoginScreen::onLogin()
{
    if (loginPending || loginSucceeded) return;
    crashLog("onLogin: entry");
#ifdef Q_OS_ANDROID
    const QString name = androidUsernames->currentText();
    const QString pass = androidLoginPass->text();
#else
    const QString name = loginUsernames->currentText();
    const QString pass = loginPassword->text();
    crashLog(QString("remember: onLogin visible=%1")
                 .arg(rememberToggle->isVisible())
                 .toUtf8().constData());
#endif
    crashLog(QString("onLogin: name='%1' pass.size=%2").arg(name).arg(pass.size()).toUtf8().constData());

    if (name.isEmpty()) {
        crashLog("onLogin: name empty");
#ifdef Q_OS_ANDROID
        emit failure(tr("登录"), tr("没有选中的配置文件。\n\n"
                                     "你可能需要创建一个。"));
#else
        profileLoadFailure(this, tr("没有选中的配置文件。\n\n"
                                    "你可能需要创建一个。"));
#endif
        return;
    }

    if (!ProfileLocker::isLockable(name, paths)) {
        crashLog("onLogin: not lockable");
#ifdef Q_OS_ANDROID
        emit failure(tr("登录"), tr("此档案已被使用。"));
#else
        profileLoadFailure(this, tr("此档案已被使用。"));
#endif
        return;
    }

    // 记住密码
#ifndef Q_OS_ANDROID
    if (remBtn && rememberToggle->isVisible()) {
        bool checked = remBtn->isChecked();
        saveRememberedPass(paths, name, checked, pass);
        saveRememberState(paths, name, checked);
    }
#endif

    loginPending = true;
#ifndef Q_OS_ANDROID
    loginButton->setEnabled(false);
#else
    androidLoginBtn->setEnabled(false);
#endif
    crashLog("onLogin: emitting loadProfile");
    emit loadProfile(name, pass);
    crashLog("onLogin: loadProfile emitted");
}

void LoginScreen::onPasswordEdited()
{
#ifdef Q_OS_ANDROID
    androidPassStrength->setValue(SetPasswordDialog::getPasswordStrength(androidNewPass->text()));
#endif
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
void LoginScreen::onAutoLoginCheckboxChanged(Qt::CheckState state)
{
    emit autoLoginChanged(state == Qt::CheckState::Checked);
}
#else
void LoginScreen::onAutoLoginCheckboxChanged(int state)
{
    auto cstate = static_cast<Qt::CheckState>(state);
    emit autoLoginChanged(cstate == Qt::CheckState::Checked);
}
#endif

void LoginScreen::retranslateUi()
{
#ifdef Q_OS_ANDROID
    if (!androidNewUser) return;
    androidNewUser->setPlaceholderText(tr("用户名"));
    androidNewPass->setPlaceholderText(tr("密码（可选，至少 6 个字符）"));
    androidNewPassConfirm->setPlaceholderText(tr("确认密码"));
    androidCreateBtn->setText(tr("创建档案"));
    androidUsernames->setAccessibleName(tr("档案列表"));
    androidLoginPass->setPlaceholderText(tr("密码"));
    androidAutoLogin->setText(tr("自动加载"));
    androidLoginBtn->setText(tr("登录"));
    androidImportBtn->setText(tr("导入档案"));
    androidGoLoginBtn->setText(tr("已有档案？加载它"));
    androidGoNewBtn->setText(tr("创建新档案"));
#else
    if (!tabLogin) return;
    tabLogin->setText(tr("登录"));
    tabRegister->setText(tr("注册"));
    loginUsernames->setAccessibleName(tr("档案列表"));
    loginPassword->setPlaceholderText(tr("输入密码（无密码可留空）"));
    loginPasswordLabel->setText(tr("密码"));
    loginButton->setText(tr("登 录"));
    importLinkBtn->setText(tr("导入档案"));
    forgotPassBtn->setText(tr("忘记密码?"));
    newUsername->setPlaceholderText(tr("输入新档案名"));
    newPass->setPlaceholderText(tr("可选，至少 6 个字符"));
    newPassConfirm->setPlaceholderText(tr("再次输入密码"));
    createAccountButton->setText(tr("创建档案"));
    // toggle labels
    if (QLabel* lbl = rememberToggle->findChild<QLabel*>()) lbl->setText(tr("记住密码"));
    if (QLabel* lbl = autoLoginToggle->findChild<QLabel*>()) lbl->setText(tr("自动加载"));
#endif
}

// ═══════════════════════════════════════════════════════
//  主题 & 缩放
// ═══════════════════════════════════════════════════════
void LoginScreen::reloadTheme()
{
#ifdef Q_OS_ANDROID
    return;
#else
    style.setThemeColor(themeColor, themeColor);

    const qreal scale = Style::uiScaleFactor();
    const auto scaleVal = [&scale](int v) -> int { return qRound(v * scale); };
    const auto scaleSs = [scale](const QString& ss) {
        return Style::scaleStyleSheet(ss, scale);
    };

    // ── 调色板 ──
    // 【修复】用 GroundBase（背景主色）判断明暗，而非 ThemeDark（侧栏深色在浅色主题也是暗的）
    const QColor groundBase = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(groundBase);
    const bool defaultTheme = style.isDefaultTheme();
    const bool coordinated = style.controlThemeColors() != nullptr;
    const auto& defaultColors = coordinated ? *style.controlThemeColors() : Style::defaultThemeColors();
    const QColor cardBg = groundBase;
    const QColor cardText = style.getColor(Style::ColorPalette::MainText);
    const QColor cardBorder = style.getColor(Style::ColorPalette::CardBorder);
    QColor btnHl = style.getButtonHighlight();
    if (!btnHl.isValid()) btnHl = style.getColor(Style::ColorPalette::Action);
    const QColor btnHlHover = coordinated ? defaultColors.accentHover : btnHl.lighter(115);
    const QColor btnHlPressed = coordinated ? defaultColors.accentPressed : btnHl.darker(112);
    const double btnHlLum = (0.299 * btnHl.red() + 0.587 * btnHl.green() + 0.114 * btnHl.blue()) / 255.0;
    const QString btnText = btnHlLum > 0.62 ? QStringLiteral("#1c1c1c") : QStringLiteral("#ffffff");
    const QColor cardInputBg = [&]() {
        QColor base = style.getColor(Style::ColorPalette::GroundExtra);
        if (btnHl.isValid()) {
            int h, s, v, bh, bs, bv;
            base.getHsv(&h, &s, &v);
            btnHl.getHsv(&bh, &bs, &bv);
            int newH = bh;
            int newS = qMin(6, bs / 8);
            int newV = light ? qMin(248, v + 35) : qMin(50, v + 10);
            return QColor::fromHsv(newH, newS, newV);
        }
        return base;
    }();
    const QColor sideText = coordinated ? defaultColors.navigationText
                                        : light ? QColor(40, 40, 50) : QColor(230, 230, 230);
    // 输入框边框：降低饱和度
    const QColor cardBorderSoft = [&]() {
        int h, s, v;
        cardBorder.getHsv(&h, &s, &v);
        return QColor::fromHsv(h, qMin(8, s), v);
    }();

    // ── 左栏渐变 ──
    // 【自定义】根据当前主题色动态生成，不再硬编码固定颜色
    const QColor themeCol = style.getCurrentThemeColor();
    QString leftGrad;
    if (themeCol.isValid()) {
        const int lh = themeCol.hue();
        const int ls = qMin(200, qMax(18, themeCol.saturation()));
        if (light) {
            // 浅色主题：同色相柔和渐变（亮底 + 低饱和主题色点缀）
            leftGrad = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                "stop:0 %1, stop:0.5 %2, stop:1 %3)")
                .arg(QColor::fromHsl(lh, ls, 238).name(),
                     QColor::fromHsl(lh, qMax(8, ls - 10), 245).name(),
                     QColor::fromHsl((lh + 15) % 360, qMax(8, ls - 5), 240).name());
        } else {
            // 深色主题：同色相深色渐变
            leftGrad = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                "stop:0 %1, stop:0.5 %2, stop:1 %3)")
                .arg(themeCol.darker(180).name(),
                     themeCol.darker(200).name(),
                     QColor::fromHsl((lh + 15) % 360, qMin(200, ls + 10), 40).name());
        }
    } else {
        // 无主题色（默认）：绿色系渐变
        if (light) {
            leftGrad = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                                      "stop:0 #e8e0f8, stop:0.5 #f0eef8, stop:1 #d8f0f0)");
        } else {
            leftGrad = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                                      "stop:0 #231854, stop:0.5 #181930, stop:1 #0c3340)");
        }
    }

    if (coordinated) leftGrad = defaultColors.navigation.name();
    // ── 窗口尺寸 ──
    // 窗口大小受屏幕限制，表单内容保持完整；空间不足时由滚动区承接。
    setMinimumSize(280, 220);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    // 【自定义修复】缩放档位可能运行期变化，这里同步刷新布局内各控件的固定尺寸
    applyDesktopScale();

    // ── 主样式表 ──
    const QString mainSS = scaleSs(QStringLiteral(
        /* 左栏 — 渐变背景（使用 leftGrad 变量，跟随明暗主题） */
        "#leftPanel { background: __LEFTGRAD__; border: none; }"
        "#logoLabel {"
        "  background: transparent;"
        "  color: __SIDETEXT__; }"
        "#titleLabel { color: __SIDETEXT__; background: transparent; }"
        "#taglineLabel { color: __TAGLINE__; background: transparent; }"
        /* 右栏 */
        "#rightPanel { background: __CARDBG__; border: none; }"
        /* Tab 栏 */
        "#tabBar { background: __CARDBG__; border-bottom: 1px solid __CARDBD__; }"
        "#tabLogin, #tabRegister {"
        "  background: transparent; border: none; border-bottom: 2px solid transparent;"
        "  color: __TABINAC__; font-size: __FONTSZ__pt; font-weight: 600; padding: 12px 0; }"
        "#tabLogin:hover, #tabRegister:hover { color: __TABHOVER__; }"
        /* 选中态由 property 控制，下面单独处理 */
        "#tabLogin[active=\"true\"], #tabRegister[active=\"true\"] {"
        "  color: __ACCENT__; border-bottom-color: __ACCENT__; }"
        "#tabLogin[active=\"false\"], #tabRegister[active=\"false\"] {"
        "  color: __TABINAC__; border-bottom-color: transparent; }"
        /* 字段标签 */
        "#fieldLabel { color: __FIELDLBL__; background: transparent; font-size: __FONTSZ__pt; font-weight: 600;"
        "  text-transform: uppercase; letter-spacing: 1px; }"
        /* 输入框 */
        "#loginUsernames, #loginPassword, #newUsername, #newPass, #newPassConfirm {"
        "  background: __INPUTBG__; border: 1.5px solid __CARDBDSOFT__; border-radius: 8px;"
        "  color: __CARDTEXT__; font-size: __FONTSZ__pt; }"
        /* 可编辑下拉框：内边距放在外框上，内部行编辑透明无边框，保证文字垂直居中 */
        "#loginUsernames { padding-left: 8px; padding-right: 30px; }"
        "#loginUsernames:focus, #loginPassword:focus,"
        "#newUsername:focus, #newPass:focus, #newPassConfirm:focus {"
        "  border-color: __ACCENT__; }"
        "#loginUsernames::drop-down {"
        "  border: none; width: 28px; subcontrol-position: right center; }"
        "#loginUsernames::down-arrow {"
        "  image: none; width: 10px; height: 10px;"
        "  margin-right: 8px; }"
        "#loginUsernames QAbstractItemView {"
        "  background: __CARDBG__; color: __CARDTEXT__; border: 1px solid __CARDBD__; selection-background-color: __ACCENT__; }"
        "#toggleLabel { color: __TOGTXT__; background: transparent; }"
        /* 主按钮 */
        "#loginButton, #createAccountButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:0,"
        "    stop:0 __ACCENT__, stop:1 __BTNGRAD2__);"
        "  color: __BTNTXT__; border: none; border-radius: 10px;"
        "  font-size: __FONTSZ__pt; font-weight: 700; }"
        "#loginButton:hover, #createAccountButton:hover {"
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:0,"
        "    stop:0 __BTNHOVER__, stop:1 __BTNPRESS__); }"
        /* 链接按钮 */
        "#linkBtn { background: transparent; border: none; color: __BTNPRESS__; font-size: __FONTSZ__pt; }"
        "#linkBtn:hover { color: __ACCENT__; }"
        "#sepLabel { color: __CARDBD__; background: transparent; }"
    ).replace("__LEFTGRAD__", leftGrad)
          .replace("__SIDETEXT__", sideText.name())
          .replace("__CARDTEXT__", cardText.name())
          .replace("__TAGLINE__", (coordinated ? defaultColors.navigationMuted : light ? QColor(120,120,140) : QColor(138,122,191)).name())
          .replace("__CARDBG__", cardBg.name())
          .replace("__CARDBD__", cardBorder.name())
          .replace("__CARDBDSOFT__", (coordinated ? defaultColors.border : cardBorderSoft).name())
          .replace("__TABINAC__", (coordinated ? defaultColors.secondary : light ? QColor(170,170,180) : QColor(90,90,122)).name())
          .replace("__TABHOVER__", (light ? QColor(100,100,120) : QColor(150,150,170)).name())
          .replace("__ACCENT__", btnHl.name())
          .replace("__FIELDLBL__", (coordinated ? defaultColors.text : light ? QColor(140,140,155) : QColor(106,106,138)).name())
          .replace("__INPUTBG__", (coordinated ? defaultColors.input : cardInputBg).name())
          .replace("__TOGTXT__", (coordinated ? defaultColors.secondary : light ? QColor(120,120,140) : QColor(122,122,154)).name())
          .replace("__BTNHOVER__", btnHlHover.name())
          .replace("__BTNPRESS__", btnHlPressed.name())
          .replace("__BTNGRAD2__", (coordinated ? btnHl : btnHl.lighter(110)).name())
          .replace("__BTNTXT__", btnText)
          .replace("__LOGOGRAD1__", (light ? QColor(0,201,167) : QColor(0,212,170)).name())
          .replace("__LOGOGRAD2__", (light ? QColor(0,168,204) : QColor(0,180,216)).name())
          .replace("__BORDERR__", QString::number(scaleVal(18)))
          .replace("__FONTSZ__", QString::number(scale > 1.3 ? 11 : (scale > 1.0 ? 10 : 9)))
    );

    setStyleSheet(mainSS + style.themeControlStyleSheet(QStringLiteral("login")));
    for (auto* toggle : {remBtn, autoBtn}) {
        if (toggle) toggle->setThemeColors(cardBg, cardText, btnHl);
    }

    // 按钮颜色程序化设置（CSS qlineargradient 在 QPushButton 上不可靠）
    const QString btnSS = QStringLiteral(
        "#loginButton, #createAccountButton {"
        "  background-color: %1; color: %2; border: none;"
        "  border-radius: 10px; font-weight: 700; }"
        "#loginButton:hover, #createAccountButton:hover {"
        "  background-color: %3; }"
        "#loginButton:pressed, #createAccountButton:pressed {"
        "  background-color: %4; }"
    ).arg(btnHl.name(), btnText, btnHlHover.name(), btnHlPressed.name())
        + style.themeControlStyleSheet(QStringLiteral("loginActions"));
    loginButton->setStyleSheet(btnSS);
    createAccountButton->setStyleSheet(btnSS);
    for (auto* link : {importLinkBtn, forgotPassBtn})
        link->setStyleSheet(style.themeControlStyleSheet(QStringLiteral("loginLinks")));

    // Logo 着色：将白色 SVG 用主题色着色，使其更醒目
    if (logoLabel) {
        const qreal logoSize = 108 * scale;
        QPixmap logoBase(QStringLiteral(":/img/login_logo.svg"));
        if (!logoBase.isNull()) {
            QPixmap logoScaled = logoBase.scaled(qRound(logoSize), qRound(logoSize),
                Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QPixmap tinted(logoScaled.size());
            tinted.fill(Qt::transparent);
            QPainter p(&tinted);
            p.setRenderHint(QPainter::Antialiasing, true);
            // 绘制主题色底色
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            p.fillRect(tinted.rect(), (coordinated && Style::isLightColor(defaultColors.canvas)
                && !Style::isLightColor(defaultColors.navigation)) || defaultTheme || style.controlThemeColors() == &Style::roseThemeColors()
                ? defaultColors.navigationText : btnHl);
            // 用原始白色 alpha 作为蒙版，只在 logo 有像素的区域着色
            p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            p.drawPixmap(0, 0, logoScaled);
            p.end();
            logoLabel->setPixmap(tinted);
        }
    }

    // 输入框固定 padding（不受 scaleSs 缩放影响，防止 placeholder 被裁切）
    const QString inputPadSS = QStringLiteral(
        "padding: %1px 12px %1px 8px;").arg(qRound(8 * scale));
    for (QLineEdit* le : {loginPassword, newUsername,
                          qobject_cast<QLineEdit*>(newPass),
                          qobject_cast<QLineEdit*>(newPassConfirm)}) {
        if (le) le->setStyleSheet(inputPadSS);
    }
    // 【自定义修复】可编辑下拉框的内部行编辑：去边框、透明、零内边距，让文字在下拉框
    // 内垂直居中；边框与内边距统一由 #loginUsernames 规则承担（见上方样式表）。
    if (loginUsernames && loginUsernames->lineEdit()) {
        loginUsernames->lineEdit()->setStyleSheet(QStringLiteral(
            "QLineEdit { border: none; background: transparent; padding: 0; "
            "color: __CARDTEXT__; }").replace("__CARDTEXT__", cardText.name()));
    }

    // Tab active 状态通过 property 设置
    tabLogin->setProperty("active", formStack->currentIndex() == 0);
    tabRegister->setProperty("active", formStack->currentIndex() == 1);
    // 触发样式刷新
    tabLogin->style()->unpolish(tabLogin);
    tabLogin->style()->polish(tabLogin);
    tabRegister->style()->unpolish(tabRegister);
    tabRegister->style()->polish(tabRegister);
    if (desktopContent) {
        Style::ensureReadableControls(desktopContent);
        desktopContent->setMinimumSize(0, 0);
        desktopContent->layout()->activate();
        const QSize required = desktopContent->minimumSizeHint();
        desktopContent->setMinimumSize(required);
        // 内容通过滚动区承接，主题与缩放刷新不改写登录窗口几何。
    }
    ThemedComboArrow::apply(loginUsernames, style);
    ComboPopupLayout::apply(loginUsernames, style);
#endif
}

void LoginScreen::onImportProfile()
{
    ProfileImporter pi(paths, this);
    if (pi.importProfile()) {
        reset();
    }
}

void LoginScreen::onForgotPassword()
{
 #ifdef Q_OS_ANDROID
    const QString name = androidUsernames->currentText();
 #else
    const QString name = loginUsernames->currentText();
 #endif
    if (name.isEmpty() || !Profile::exists(name, paths)) {
        QMessageBox::warning(this, tr("恢复码"), tr("请选择一个现有档案。"));
        return;
    }
    bool ok = false;
    const QString code = QInputDialog::getText(this, tr("使用恢复码"),
        tr("输入创建档案时保存的恢复码"), QLineEdit::Password, {}, &ok);
    if (!ok || code.isEmpty()) return;
    const QStringList candidates = Profile::passwordsFromRecoveryCode(name, code, paths);
    if (candidates.isEmpty()) {
        QMessageBox::warning(this, tr("恢复码"), tr("恢复码无效，或该档案尚未创建恢复码。"));
        return;
    }
    for (const QString& candidate : candidates) {
        if (!ProfileLocker::isLockable(name, paths)) break;
        emit loadProfile(name, candidate, true);
        return;
    }
}
