/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "netcamview.h"

#include "camerasource.h"

#include "src/core/core.h"
#include "src/core/remotecontrolmanager.h"
#include "src/friendlist.h"
#include "src/nexus.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/video/cameradevice.h"
#include "src/video/videosurface.h"
#include "src/widget/style.h"
#include "src/widget/widget.h"
#include "src/widget/form/settings/avform.h"
#include "src/widget/tool/movablewidget.h"
#include "src/widget/tool/identicon.h"

#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QCloseEvent>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QInputDialog>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSizeGrip>
#include <QStackedWidget>
#include <QToolButton>
#include "src/widget/maskablepixmapwidget.h"
#ifdef Q_OS_ANDROID
#include "src/widget/widget.h"
#include "src/widget/form/settings/avform.h"
#include "src/widget/mobile/mobilesettings.h"
#include "src/widget/mobilepalette.h"
#include <QDialog>
#endif

#include <utility>

namespace {
QPixmap callAvatar(Profile& profile, const ToxPk& key, const QString& name)
{
    if (!profile.loadAvatarData(key).isEmpty()) return profile.loadAvatar(key, name);
    return generateLetterAvatar(name, 512, key.getByteArray());
}
}

NetCamView::NetCamView(ToxPk friendPk_, CameraSource& cameraSource_, Settings& settings_,
                       Style& style_, Profile& profile, QWidget* parent)
    : QWidget(parent)
    , selfFrame{nullptr}
    , friendPk{std::move(friendPk_)}
    , cameraSource{cameraSource_}
    , settings{settings_}
    , style{style_}
{
    setObjectName(QStringLiteral("callVideoView"));
    setWindowTitle(tr("通话"));
    verLayout = new QVBoxLayout(this);
    verLayout->setSizeConstraint(QLayout::SetNoConstraint);
    buttonLayout = new QHBoxLayout();
    callTitle = new QLabel(this);
    callTitle->setObjectName(QStringLiteral("callTitle"));
    callTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    callState = new QLabel(this);
    callState->setObjectName(QStringLiteral("callState"));
    buttonLayout->addWidget(callTitle);
    buttonLayout->addWidget(callState);
    buttonLayout->addStretch();
    toggleMessagesButton = createButton("callCompactButton", "compact");
    enterFullScreenButton = createButton("callFullScreenButton", "fullscreen");
    detachButton = createButton("callDetachButton", "detach");
    toggleMessagesButton->setToolTip(tr("缩小通话"));
    enterFullScreenButton->setToolTip(tr("全屏"));
    detachButton->setToolTip(tr("分离为独立窗口"));
    for (auto* button : {toggleMessagesButton, detachButton, enterFullScreenButton})
        buttonLayout->addWidget(button);
    connect(toggleMessagesButton, &QPushButton::clicked, this, [this] { setCompact(!compact); });
    connect(enterFullScreenButton, &QPushButton::clicked, this, &NetCamView::toggleFullScreen);
    connect(detachButton, &QPushButton::clicked, this, &NetCamView::detachRequested);
    verLayout->addLayout(buttonLayout);

    stage = new QStackedWidget(this);
    stage->setObjectName(QStringLiteral("callStage"));
    auto* voicePage = new QWidget(stage);
    auto* voiceLayout = new QVBoxLayout(voicePage);
    voiceLayout->setContentsMargins(0, 0, 0, 0);
    voiceLayout->addStretch();
    voiceAvatar = new MaskablePixmapWidget(voicePage, QSize(128, 128), QStringLiteral(":/img/avatar_mask.svg"));
    voiceAvatar->setObjectName(QStringLiteral("callVoiceAvatar"));
    const auto friendName = [&profile, this] {
        const QString alias = settings.getFriendAlias(friendPk);
        return alias.isEmpty() ? profile.getCore().getPeerName(friendPk) : alias;
    };
    const QPixmap avatar = callAvatar(profile, friendPk, friendName());
    voiceAvatar->setPixmap(avatar);
    voiceLayout->addWidget(voiceAvatar, 0, Qt::AlignCenter);
    voiceName = new QLabel(voicePage);
    voiceName->setObjectName(QStringLiteral("callVoiceName"));
    voiceName->setAlignment(Qt::AlignCenter);
    voiceName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    voiceState = new QLabel(voicePage);
    voiceState->setObjectName(QStringLiteral("callVoiceState"));
    voiceState->setAlignment(Qt::AlignCenter);
    voiceLayout->addWidget(voiceName);
    voiceLayout->addWidget(voiceState);
    voiceLayout->addStretch();
    stage->addWidget(voicePage);
    videoSurface = new VideoSurface(avatar, stage, true);
    videoSurface->setObjectName(QStringLiteral("callRemoteVideo"));
    videoSurface->setMinimumSize(0, 0);
    stage->addWidget(videoSurface);

    controlledBanner = new QFrame(this);
    controlledBanner->setObjectName(QStringLiteral("remoteControlledBanner"));
    controlledBanner->setStyleSheet(QStringLiteral(
        "QFrame#remoteControlledBanner { background-color: rgba(217, 119, 6, 232);"
        " border-radius: 8px; }"
        "QFrame#remoteControlledBanner QLabel { color: white; font-weight: 600; background: transparent; }"
        "QFrame#remoteControlledBanner QPushButton { background-color: #DC2626; color: white;"
        " border: none; border-radius: 6px; padding: 4px 10px; font-weight: 600; }"
        "QFrame#remoteControlledBanner QPushButton:hover { background-color: #B91C1C; }"));
    auto* bannerLayout = new QHBoxLayout(controlledBanner);
    bannerLayout->setContentsMargins(10, 6, 10, 6);
    controlledBannerLabel = new QLabel(tr("正在被对方远程控制"), controlledBanner);
    controlledStopButton = new QPushButton(tr("立即停止"), controlledBanner);
    controlledStopButton->setCursor(Qt::PointingHandCursor);
    bannerLayout->addWidget(controlledBannerLabel, 1);
    bannerLayout->addWidget(controlledStopButton);
    controlledBanner->hide();
    verLayout->addWidget(controlledBanner);

    remoteNoticeLabel = new QLabel(this);
    remoteNoticeLabel->setObjectName(QStringLiteral("remoteNoticeLabel"));
    remoteNoticeLabel->setAlignment(Qt::AlignCenter);
    remoteNoticeLabel->setWordWrap(true);
    remoteNoticeLabel->setStyleSheet(QStringLiteral(
        "QLabel#remoteNoticeLabel { background-color: rgba(15, 23, 42, 220); color: #F8FAFC;"
        " border-radius: 6px; padding: 5px 10px; font-size: 12px; }"));
    remoteNoticeLabel->hide();
    remoteNoticeTimer.setSingleShot(true);
    remoteNoticeTimer.setInterval(4000);
    connect(&remoteNoticeTimer, &QTimer::timeout, remoteNoticeLabel, &QWidget::hide);
    verLayout->addWidget(remoteNoticeLabel);

    verLayout->addWidget(stage, 1);

    controllerBar = new QFrame(this);
    controllerBar->setObjectName(QStringLiteral("remoteControllerBar"));
    controllerBar->setStyleSheet(QStringLiteral(
        "QFrame#remoteControllerBar { background-color: rgba(15, 23, 42, 215);"
        " border: 1px solid rgba(148, 163, 184, 80); border-radius: 8px; }"
        "QFrame#remoteControllerBar QLabel { color: #E2E8F0; font-size: 12px; background: transparent; }"
        "QFrame#remoteControllerBar QPushButton { background-color: rgba(51, 65, 85, 220); color: #F8FAFC;"
        " border: none; border-radius: 6px; padding: 4px 8px; font-size: 12px; }"
        "QFrame#remoteControllerBar QPushButton:hover { background-color: rgba(71, 85, 105, 240); }"));
    auto* ctrlLayout = new QHBoxLayout(controllerBar);
    ctrlLayout->setContentsMargins(10, 5, 10, 5);
    ctrlLayout->setSpacing(6);
    controllerStatusLabel = new QLabel(tr("远程控制已连接"), controllerBar);
    viewOnlyToggleButton = new QPushButton(tr("切换为仅查看"), controllerBar);
    shortcutMenuButton = new QPushButton(tr("快捷键"), controllerBar);
    syncClipboardButton = new QPushButton(tr("发送剪贴板"), controllerBar);
    virtualKeyboardButton = new QPushButton(tr("⌨ 键盘"), controllerBar);
    for (auto* b : {viewOnlyToggleButton, shortcutMenuButton, syncClipboardButton, virtualKeyboardButton}) {
        b->setCursor(Qt::PointingHandCursor);
    }
    ctrlLayout->addWidget(controllerStatusLabel);
    ctrlLayout->addStretch();
    ctrlLayout->addWidget(viewOnlyToggleButton);
    ctrlLayout->addWidget(shortcutMenuButton);
    ctrlLayout->addWidget(syncClipboardButton);
    ctrlLayout->addWidget(virtualKeyboardButton);
    controllerBar->hide();
    verLayout->addWidget(controllerBar);

    buttonPanel = new QFrame(this);
    buttonPanel->setObjectName(QStringLiteral("callControlTray"));
    auto* controls = new QHBoxLayout(buttonPanel);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->addStretch();
    volumeButton = createButton("callSpeakerButton", "speaker");
    microphoneButton = createButton("callMicrophoneButton", "microphone");
    selfPreviewToggle = createButton("selfPreviewToggle", "preview");
    screenShareButton = createButton("callScreenShareButton", "screenshare");
    remoteControlButton = createButton("callRemoteControlButton", "remotecontrol");
    endVideoButton = createButton("callHangupButton", "hangup");
    volumeButton->setToolTip(tr("静音扬声器"));
    microphoneButton->setToolTip(tr("静音麦克风"));
    screenShareButton->setToolTip(tr("共享屏幕（低带宽清晰桌面）"));
    remoteControlButton->setToolTip(tr("请求远程控制对方电脑"));
    endVideoButton->setToolTip(tr("挂断通话"));
    for (auto* button : {volumeButton, microphoneButton, selfPreviewToggle, screenShareButton,
                         remoteControlButton, endVideoButton})
        controls->addWidget(button);
#ifdef Q_OS_ANDROID
    auto* callSettings = createButton("callSettingsButton", "settings");
    callSettings->setText(QStringLiteral("⚙"));
    callSettings->setToolTip(tr("音视频设置"));
    controls->insertWidget(controls->count() - 1, callSettings);
    connect(callSettings, &QPushButton::clicked, this, [this, &profile] {
        auto* owner = Widget::getInstance();
        if (!owner || !profile.getCore().getAv()) return;
        auto* dialog = new QDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(tr("音视频设置"));
        dialog->setObjectName(QStringLiteral("mobileCallSettingsDialog"));
        const QPalette colors = MobilePalette::palette(style);
        dialog->setPalette(colors);
        dialog->setAttribute(Qt::WA_StyledBackground, true);
        dialog->setAutoFillBackground(true);
        dialog->setStyleSheet(QStringLiteral("QDialog#mobileCallSettingsDialog, QWidget#mobileCallSettingsForm, QScrollArea#mobileCallSettingsScroll { background-color: %1; color: %2; }")
                                  .arg(colors.color(QPalette::Window).name(), colors.color(QPalette::WindowText).name()));
        auto* layout = new QVBoxLayout(dialog);
        auto* scroll = new QScrollArea(dialog);
        scroll->setObjectName(QStringLiteral("mobileCallSettingsScroll"));
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setAutoFillBackground(true);
        scroll->viewport()->setPalette(colors);
        scroll->viewport()->setAutoFillBackground(true);
        scroll->setWidgetResizable(true);
        auto* form = new AVForm(owner->getAudio(), profile.getCore().getAv(), cameraSource, &settings, &settings, style);
        form->setObjectName(QStringLiteral("mobileCallSettingsForm"));
        form->setPalette(colors);
        form->setAutoFillBackground(true);
        MobileSettings::adapt(form);
        MobileSettings::applyInputMetrics(form, colors);
        scroll->setWidget(form);
        layout->addWidget(scroll);
        auto* close = new QPushButton(tr("完成"), dialog);
        connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
        layout->addWidget(close);
        if (auto* screen = dialog->screen()) {
            const QSize available = screen->availableGeometry().size();
            dialog->resize(qMin(420, available.width() - 24), qMin(650, available.height() - 24));
        }
        dialog->open();
    });
#else
        auto* layout = new QVBoxLayout(dialog);
        auto* scroll = new QScrollArea(dialog);
        scroll->setWidgetResizable(true);
        auto* form = new AVForm(owner->getAudio(), profile.getCore().getAv(), cameraSource,
                                &settings, &settings, style);
        scroll->setWidget(form);
        layout->addWidget(scroll);
        dialog->resize(560, 650);
        dialog->open();
    });
#endif
    controls->addStretch();
    verLayout->addWidget(buttonPanel);
    connect(volumeButton, &QPushButton::clicked, this, &NetCamView::volMuteToggle);
    connect(microphoneButton, &QPushButton::clicked, this, &NetCamView::micMuteToggle);
    connect(endVideoButton, &QPushButton::clicked, this, &NetCamView::endVideoCall);
    connect(selfPreviewToggle, &QPushButton::clicked, this, &NetCamView::toggleVideoPreview);
    connect(screenShareButton, &QPushButton::clicked, this, &NetCamView::toggleScreenShare);
    connect(remoteControlButton, &QPushButton::clicked, this, &NetCamView::onRemoteControlButtonClicked);
    connect(controlledStopButton, &QPushButton::clicked, this, [this] {
        if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
            remoteManager->stopControl(remoteFriendId, RemoteControl::StopReason::UserStopped);
        }
    });
    connect(viewOnlyToggleButton, &QPushButton::clicked, this, [this] {
        if (!remoteManager || remoteFriendId == std::numeric_limits<uint32_t>::max()) {
            return;
        }
        const auto st = remoteManager->statusForFriend(remoteFriendId);
        remoteManager->setViewOnly(remoteFriendId, !st.viewOnly);
    });
    connect(syncClipboardButton, &QPushButton::clicked, this, [this] {
        if (!remoteManager || remoteFriendId == std::numeric_limits<uint32_t>::max()) {
            return;
        }
        if (auto* cb = QGuiApplication::clipboard()) {
            remoteManager->sendClipboardNow(remoteFriendId, cb->text());
            showRemoteNotice(tr("已向对方同步当前剪贴板文本"));
        }
    });
    connect(virtualKeyboardButton, &QPushButton::clicked, this, [this] {
        if (videoSurface) {
            videoSurface->setFocus(Qt::MouseFocusReason);
            if (auto* im = QGuiApplication::inputMethod()) {
                im->show();
            }
        }
    });
    connect(shortcutMenuButton, &QPushButton::clicked, this, [this] {
        QMenu menu(this);
        menu.addAction(tr("切换窗口 (Alt+Tab)"), this, [this] {
            sendShortcutSequence({{Qt::Key_Alt, 0x04}, {Qt::Key_Tab, 0x04}});
        });
        menu.addAction(tr("打开系统菜单 (Win / Super)"), this, [this] {
            sendShortcutSequence({{Qt::Key_Super_L, 0x08}});
        });
        menu.addAction(tr("复制 (Ctrl+C)"), this, [this] {
            sendShortcutSequence({{Qt::Key_Control, 0x02}, {Qt::Key_C, 0x02}});
        });
        menu.addAction(tr("粘贴 (Ctrl+V)"), this, [this] {
            sendShortcutSequence({{Qt::Key_Control, 0x02}, {Qt::Key_V, 0x02}});
        });
        menu.addAction(tr("任务管理器 (Ctrl+Shift+Esc)"), this, [this] {
            sendShortcutSequence({{Qt::Key_Control, 0x02}, {Qt::Key_Shift, 0x03}, {Qt::Key_Escape, 0x03}});
        });
        menu.addSeparator();
        menu.addAction(tr("释放全部修饰键"), this, [this] {
            if (!remoteManager || remoteFriendId == std::numeric_limits<uint32_t>::max()) {
                return;
            }
            for (uint32_t modKey : {uint32_t(Qt::Key_Control), uint32_t(Qt::Key_Shift),
                                    uint32_t(Qt::Key_Alt), uint32_t(Qt::Key_Super_L)}) {
                remoteManager->sendKeyEvent(remoteFriendId, modKey, 0, false, false, QString());
            }
            showRemoteNotice(tr("已发送释放修饰键指令"));
        });
        menu.exec(shortcutMenuButton->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
    });
    connect(videoSurface, &VideoSurface::remoteMouseMoved, this, [this](uint16_t nx, uint16_t ny) {
        if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
            remoteManager->queueMouseMove(remoteFriendId, nx, ny);
        }
    });
    connect(videoSurface, &VideoSurface::remoteMouseButton, this,
            [this](uint16_t nx, uint16_t ny, uint8_t button, bool pressed) {
                if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
                    remoteManager->sendMouseButton(remoteFriendId, nx, ny, button, pressed);
                }
            });
    connect(videoSurface, &VideoSurface::remoteMouseWheel, this,
            [this](uint16_t nx, uint16_t ny, int16_t dx, int16_t dy) {
                if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
                    remoteManager->sendMouseWheel(remoteFriendId, nx, ny, dx, dy);
                }
            });
    connect(videoSurface, &VideoSurface::remoteKeyEvent, this,
            [this](uint32_t qtKey, uint16_t mods, bool pressed, bool autoRepeat, const QString& text) {
                if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
                    remoteManager->sendKeyEvent(remoteFriendId, qtKey, mods, pressed, autoRepeat, text);
                }
            });
    connect(videoSurface, &VideoSurface::remoteFocusLost, this, [this]() {
        if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
            remoteManager->releaseControllerModifiers(remoteFriendId);
        }
    });

    const ToxPk selfKey = profile.getCore().getSelfPublicKey();
    selfVideoSurface = new VideoSurface(callAvatar(profile, selfKey, profile.getName()), this, false);
    selfVideoSurface->setObjectName(QStringLiteral("CamVideoSurface"));
    selfFrame = new MovableWidget(this);
#ifndef Q_OS_ANDROID
    selfFrame->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
#endif
    selfFrame->hide();
    auto* previewLayout = new QVBoxLayout(selfFrame);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    auto* previewActions = new QHBoxLayout();
    previewActions->addStretch();
    auto* smaller = new QToolButton(selfFrame);
    smaller->setObjectName(QStringLiteral("previewSmaller"));
    smaller->setText(QStringLiteral("−"));
    smaller->setToolTip(tr("缩小自己的预览"));
    auto* expandPreview = new QToolButton(selfFrame);
    expandPreview->setObjectName(QStringLiteral("previewExpand"));
    expandPreview->setText(QStringLiteral("□"));
    expandPreview->setToolTip(tr("放大或还原自己的预览"));
    auto* closePreview = new QToolButton(selfFrame);
    closePreview->setObjectName(QStringLiteral("previewClose"));
    closePreview->setText(QStringLiteral("×"));
    closePreview->setToolTip(tr("隐藏自己的预览，不关闭摄像头"));
    previewActions->addWidget(smaller);
    previewActions->addWidget(expandPreview);
    previewActions->addWidget(closePreview);
    previewLayout->addLayout(previewActions);
    previewLayout->addWidget(selfVideoSurface, 1);
    auto* gripRow = new QHBoxLayout;
    gripRow->addStretch();
    gripRow->addWidget(new QSizeGrip(selfFrame));
    previewLayout->addLayout(gripRow);
    selfFrame->setStyleSheet(QStringLiteral(
        "QToolButton { background: rgba(30, 35, 48, 210); color: white; border: none;"
        " border-radius: 12px; min-width: 24px; min-height: 24px; font-size: 16px; }"
        "QToolButton:hover { background: rgba(90, 100, 125, 230); }"));
    selfFrame->resize(180, 140);
    connect(smaller, &QToolButton::clicked, this, [this] {
        if (selfFrame->isFullScreen()) selfFrame->showNormal();
        selfFrame->resize(qRound(112 * Style::uiScaleFactor()), qRound(96 * Style::uiScaleFactor()));
    });
    connect(expandPreview, &QToolButton::clicked, this, [this] {
        if (selfFrame->isFullScreen()) selfFrame->showNormal();
        else selfFrame->showFullScreen();
    });
    connect(closePreview, &QToolButton::clicked, this, [this] { setSelfPreviewVisible(false); });
    updateRatio();
    connections += connect(selfVideoSurface, &VideoSurface::ratioChanged, this, &NetCamView::updateRatio);
    connections += connect(videoSurface, &VideoSurface::boundaryChanged, this, [this] {
        updatePreviewBoundary(false);
    });
    connections += connect(&profile, &Profile::selfAvatarChanged, this,
        [this, &profile, selfKey](const QPixmap&) {
            selfVideoSurface->setAvatar(callAvatar(profile, selfKey, profile.getName()));
        });
    connections += connect(&profile, &Profile::friendAvatarChanged, this,
        [this, &profile, friendName](ToxPk pk, const QPixmap&) {
            if (friendPk != pk) return;
            const QPixmap pixmap = callAvatar(profile, friendPk, friendName());
            videoSurface->setAvatar(pixmap);
            voiceAvatar->setPixmap(pixmap);
        });
    style.connectThemeReload(this, [this] { applyTheme(); });
    setVideoEnabled(true);
    setCallStatus(tr("通话中"));
    setSelfPreviewVisible(false);
    applyTheme();
}

NetCamView::~NetCamView()
{
    if (localScreenActive) {
        stopScreenShare(settings.getRemoteControlRestoreCamera());
    }
    for (const QMetaObject::Connection& conn : remoteConnections)
        disconnect(conn);
    for (const QMetaObject::Connection& conn : connections)
        disconnect(conn);
}

void NetCamView::show(VideoSource* source, const QString& title)
{
    setSource(source);
    if (selfPreviewVisible()) selfVideoSurface->setSource(&cameraSource);

    setTitle(title);
    QWidget::show();
}

void NetCamView::hide()
{
    setSource(nullptr);
    selfVideoSurface->setSource(nullptr);

    setSelfPreviewVisible(false);

    QWidget::hide();
}

void NetCamView::setSource(VideoSource* s)
{
    incomingSource = s;
    videoSurface->setSource(videoMode ? s : nullptr);
}

void NetCamView::setFriendId(uint32_t friendId, RemoteControlManager* manager)
{
    for (const QMetaObject::Connection& conn : remoteConnections) {
        disconnect(conn);
    }
    remoteConnections.clear();

    remoteFriendId = friendId;
    remoteManager = manager;
    if (!remoteManager || remoteFriendId == std::numeric_limits<uint32_t>::max()) {
        updateRemoteControlUi();
        return;
    }

    remoteConnections += connect(remoteManager, &RemoteControlManager::peerStatusChanged, this,
                                 [this](uint32_t id) {
                                     if (id == remoteFriendId) {
                                         updateRemoteControlUi();
                                     }
                                 });
    remoteConnections += connect(remoteManager, &RemoteControlManager::controlNotice, this,
                                 [this](uint32_t id, const QString& msg) {
                                     if (id == remoteFriendId) {
                                         showRemoteNotice(msg);
                                     }
                                 });

    localScreenActive = cameraSource.isScreenActive();
    if (localScreenActive) {
        const VideoMode cur = cameraSource.currentMode();
        remoteManager->setLocalScreenSharing(remoteFriendId, true,
                                             QRect(cur.x, cur.y, cur.width, cur.height));
    }
    updateRemoteControlUi();
}

void NetCamView::setTitle(const QString& title)
{
    setWindowTitle(title);
    callTitle->setText(title);
    voiceName->setText(title);
}

void NetCamView::showEvent(QShowEvent* event)
{
    std::ignore = event;
    updatePreviewBoundary(true);
}

void NetCamView::updatePreviewBoundary(bool reset)
{
    if (!selfFrame) return;
#ifdef Q_OS_ANDROID
    const QRect bounds = contentsRect();
#else
    QScreen* screen = QGuiApplication::screenAt(mapToGlobal(rect().center()));
    if (!screen) screen = QGuiApplication::primaryScreen();
    const QRect bounds = screen ? screen->availableGeometry() : QRect();
#endif
    if (bounds.isEmpty()) return;
    updateFrameSize(contentsRect().size());
    if (reset) selfFrame->resetBoundary(bounds);
    else selfFrame->setBoundary(bounds);
}

void NetCamView::updateRatio()
{
    selfFrame->setMinimumWidth(selfFrame->minimumHeight() * selfVideoSurface->getRatio());
    selfFrame->setRatio(selfVideoSurface->getRatio());
}

void NetCamView::updateFrameSize(QSize size)
{
#ifndef Q_OS_ANDROID
    Q_UNUSED(size)
    selfFrame->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
#else
    selfFrame->setMaximumSize(qMax(112, size.width() / 3), qMax(96, size.height() / 3));

    if (selfFrame->maximumWidth() > selfFrame->maximumHeight())
        selfFrame->setMaximumWidth(selfFrame->maximumHeight() * selfVideoSurface->getRatio());
    else
        selfFrame->setMaximumHeight(selfFrame->maximumWidth() / selfVideoSurface->getRatio());
#endif
}

QSize NetCamView::getSurfaceMinSize()
{
    return QSize(qRound(280 * Style::uiScaleFactor()), qRound(180 * Style::uiScaleFactor()));
}

void NetCamView::setShowMessages(bool show, bool notify)
{
    std::ignore = show;
    toggleMessagesButton->setAccessibleName(compact ? tr("展开通话") : tr("缩小通话"));
    toggleMessagesButton->setToolTip(compact ? tr("铺满消息区域") : tr("缩小视频，继续查看消息"));
    std::ignore = notify;
}

void NetCamView::toggleFullScreen()
{
    // 全屏由独立视频宿主管理，避免嵌入窗口修改原生标志后丢失布局。
    if (!detached) emit detachRequested();
    emit fullScreenToggleRequested();
}

void NetCamView::setDetached(bool detached)
{
    this->detached = detached;
    if (detached && embeddedHost) embeddedHost->removeEventFilter(this);
    if (detached) {
        setMinimumSize(0, 0);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    }
    toggleMessagesButton->setVisible(!detached);
    detachButton->setVisible(!detached);
    enterFullScreenButton->setVisible(!detached);
    applyTheme();
}

void NetCamView::endVideoCall()
{
    emit videoCallEnd();
}

void NetCamView::toggleVideoPreview()
{
    setSelfPreviewVisible(!selfPreviewVisible());
}

void NetCamView::attachToChat(QWidget* host)
{
    if (!host) return;
    if (embeddedHost) embeddedHost->removeEventFilter(this);
    embeddedHost = host;
    setDetached(false);
    setParent(host);
    host->installEventFilter(this);
    updateEmbeddedGeometry();
    QWidget::show();
    raise();
}

void NetCamView::setCompact(bool value)
{
    compact = value;
    setShowMessages(value);
    applyTheme();
}

void NetCamView::updateAvatarSize()
{
    if (!voiceAvatar) return;
    const qreal scale = Style::uiScaleFactor();
    const bool small = compact && !detached;
    const int remaining = height() - qRound((small ? 140 : 220) * scale);
    const int side = qMin(qRound((small ? 48 : 128) * scale), qMax(qRound(32 * scale), remaining));
    voiceAvatar->setSize(QSize(side, side));
}

void NetCamView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateAvatarSize();
    updatePreviewBoundary(false);
}

void NetCamView::updateEmbeddedGeometry()
{
    if (!embeddedHost || detached) return;
    const QRect area = embeddedHost->contentsRect();
    if (!compact) {
        setGeometry(area);
    } else {
        const qreal scale = Style::uiScaleFactor();
        const int margin = qRound(8 * scale);
        const int width = qMin(area.width(), qRound(300 * scale));
        const int height = qMin(area.height(), qRound(width * 0.65));
        setGeometry(area.right() - width + 1 - qMin(margin, qMax(0, area.width() - width)),
                    area.top() + qMin(margin, qMax(0, area.height() - height)), width, height);
    }
    raise();
}

bool NetCamView::eventFilter(QObject* object, QEvent* event)
{
    if (object == embeddedHost && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        updateEmbeddedGeometry();
    return QWidget::eventFilter(object, event);
}

bool NetCamView::selfPreviewVisible() const
{
    return selfFrame && !selfFrame->isHidden();
}

void NetCamView::setSelfPreviewVisible(bool visible)
{
    if (!selfFrame) return;
    visible = visible && videoMode;
#ifndef Q_OS_ANDROID
    if (visible && selfFrame->isHidden()) {
        updatePreviewBoundary(true);
        const QPoint topRight = mapToGlobal(QPoint(width() - selfFrame->width() - 8, 8));
        selfFrame->move(topRight);
    }
#endif
    selfFrame->setVisible(visible);
    selfVideoSurface->setSource(visible ? &cameraSource : nullptr);
    if (visible) selfFrame->raise();
    selfPreviewToggle->setToolTip(visible ? tr("隐藏自己的预览，不停止视频发送") : tr("显示自己的预览"));
    selfPreviewToggle->setProperty("qtoxCallMuted", !visible);
    applyVideoTheme(this);
}

void NetCamView::setVideoEnabled(bool enabled)
{
    videoMode = enabled;
    stage->setCurrentIndex(enabled ? 1 : 0);
    selfPreviewToggle->setVisible(enabled);
    if (!enabled) setSelfPreviewVisible(false);
    videoSurface->setSource(enabled ? incomingSource.data() : nullptr);
    applyTheme();
}

void NetCamView::setCallStatus(const QString& status)
{
    callState->setText(status);
    voiceState->setText(status);
}

void NetCamView::mouseReleaseEvent(QMouseEvent* event)
{
    if (compact && !detached && event->button() == Qt::LeftButton) {
        setCompact(false);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void NetCamView::applyTheme()
{
    const bool small = compact && !detached;
    setProperty("qtoxCallCompact", small);
    callTitle->setVisible(videoMode);
    callState->setVisible(videoMode && !small);
    updateAvatarSize();
    const int margin = qRound((small ? 8 : 16) * Style::uiScaleFactor());
    verLayout->setContentsMargins(margin, margin, margin, margin);
    verLayout->setSpacing(qRound((small ? 4 : 12) * Style::uiScaleFactor()));
    applyVideoTheme(this);
    updateEmbeddedGeometry();
    emit appearanceChanged();
}

void NetCamView::applyVideoTheme(QWidget* root)
{
    style.applyThemeToVideoWindow(root);
}

QPushButton* NetCamView::createButton(const QString& name, const QString& state)
{
    auto* btn = new QPushButton(this);
    btn->setObjectName(name);
    btn->setFlat(true);
    btn->setProperty("qtoxManagedGeometryStyle", true);
    btn->setProperty("qtoxCallAction", state);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
}

void NetCamView::updateMuteVolButton(bool isMuted)
{
    updateButtonState(volumeButton, !isMuted);
}

void NetCamView::updateMuteMicButton(bool isMuted)
{
    updateButtonState(microphoneButton, !isMuted);
}

void NetCamView::updateButtonState(QPushButton* btn, bool active)
{
    btn->setProperty("qtoxCallMuted", !active);
    btn->setToolTip(btn == volumeButton ? (active ? tr("静音扬声器") : tr("恢复扬声器"))
                                      : (active ? tr("静音麦克风") : tr("恢复麦克风")));
    applyVideoTheme(this);
}

void NetCamView::toggleScreenShare()
{
    if (localScreenActive || cameraSource.isScreenActive()) {
        stopScreenShare(settings.getRemoteControlRestoreCamera());
        return;
    }

    const QList<QScreen*> screens = QGuiApplication::screens();
    if (screens.size() > 1) {
        QMenu menu(this);
        for (int i = 0; i < screens.size(); ++i) {
            QScreen* s = screens.at(i);
            const QRect g = s->geometry();
            const QString label = QStringLiteral("%1 (%2×%3)")
                                      .arg(i == 0 ? tr("主屏幕") : tr("屏幕 %1").arg(i + 1))
                                      .arg(g.width())
                                      .arg(g.height());
            menu.addAction(label, this, [this, s] { startScreenShareForScreen(s); });
        }
        menu.exec(screenShareButton->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
        return;
    }

    startScreenShareForScreen(screens.isEmpty() ? QGuiApplication::primaryScreen() : screens.first());
}

void NetCamView::startScreenShareForScreen(QScreen* screen)
{
    if (!screen) {
        showRemoteNotice(tr("未检测到可共享的显示器"));
        return;
    }

    QString screenDev;
    const auto devices = CameraDevice::getDeviceList();
    for (const auto& pair : devices) {
        if (CameraDevice::isScreen(pair.first)) {
            screenDev = pair.first;
            break;
        }
    }
#ifdef Q_OS_WIN
    if (screenDev.isEmpty()) {
        screenDev = QStringLiteral("gdigrab#desktop");
    }
#endif
    if (screenDev.isEmpty()) {
        showRemoteNotice(tr("当前平台暂未检测到可用的桌面采集源"));
        return;
    }

    if (!cameraSource.isScreenActive()) {
        savedDeviceBeforeScreen = cameraSource.currentDeviceName();
        savedModeBeforeScreen = cameraSource.currentMode();
    }

    const QRect geo = screen->geometry();
    const qreal dpr = screen->devicePixelRatio();
    const int physW = qMax(2, qRound(geo.width() * dpr) & ~1);
    const int physH = qMax(2, qRound(geo.height() * dpr) & ~1);
    const QRect region(qRound(geo.x() * dpr), qRound(geo.y() * dpr), physW, physH);
    VideoMode mode(region);
    mode.fps = 24.0f;
    cameraSource.setupDevice(screenDev, mode);
    localScreenActive = true;

    if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
        remoteManager->setLocalScreenSharing(remoteFriendId, true, region);
    }
    if (screenShareButton) {
        screenShareButton->setProperty("qtoxCallActive", true);
        screenShareButton->setToolTip(tr("停止屏幕共享"));
        applyVideoTheme(this);
    }
    showRemoteNotice(tr("已切换为低带宽清晰屏幕共享"));
}

void NetCamView::stopScreenShare(bool restorePrevious)
{
    localScreenActive = false;
    if (restorePrevious && !savedDeviceBeforeScreen.isEmpty()
        && !CameraDevice::isScreen(savedDeviceBeforeScreen)
        && savedDeviceBeforeScreen != CameraDevice::NONE) {
        cameraSource.setupDevice(savedDeviceBeforeScreen, savedModeBeforeScreen);
    } else if (cameraSource.isScreenActive()) {
        cameraSource.setupDevice(CameraDevice::NONE, VideoMode());
    }
    savedDeviceBeforeScreen.clear();

    if (remoteManager && remoteFriendId != std::numeric_limits<uint32_t>::max()) {
        remoteManager->setLocalScreenSharing(remoteFriendId, false, QRect());
    }
    if (screenShareButton) {
        screenShareButton->setProperty("qtoxCallActive", false);
        screenShareButton->setToolTip(tr("共享屏幕（低带宽清晰桌面）"));
        applyVideoTheme(this);
    }
}

void NetCamView::onRemoteControlButtonClicked()
{
    if (!remoteManager || remoteFriendId == std::numeric_limits<uint32_t>::max()) {
        return;
    }
    const auto status = remoteManager->statusForFriend(remoteFriendId);
    if (status.controlling || status.awaitingAuth) {
        remoteManager->stopControl(remoteFriendId, RemoteControl::StopReason::UserStopped);
        return;
    }

    QString passcode;
    if (status.capabilitiesKnown && !status.remoteCaps.enabled) {
        showRemoteNotice(tr("对方未开启远程控制（可在「设置 → 音视频」开启）"));
        return;
    }
    if (status.remoteCaps.authMode == RemoteControl::AuthMode::Passcode) {
        bool ok = false;
        passcode = QInputDialog::getText(this, tr("输入协助口令"),
                                         tr("请输入对方设置的远程协助口令："),
                                         QLineEdit::Normal, QString(), &ok);
        if (!ok) {
            return;
        }
    }
    remoteManager->requestControl(remoteFriendId, passcode.trimmed(), false);
}

void NetCamView::updateRemoteControlUi()
{
    if (!remoteManager || remoteFriendId == std::numeric_limits<uint32_t>::max()) {
        if (controlledBanner) controlledBanner->hide();
        if (controllerBar) controllerBar->hide();
        if (videoSurface) {
            videoSurface->setRemoteInputEnabled(false);
            videoSurface->setFitEntireFrame(localScreenActive);
        }
        return;
    }

    const auto status = remoteManager->statusForFriend(remoteFriendId);
    const QString peerName = callTitle ? callTitle->text() : tr("好友");

    if (controlledBanner) {
        controlledBannerLabel->setText(tr("正在被 %1 远程控制").arg(peerName));
        controlledBanner->setVisible(status.beingControlled);
    }

    if (remoteControlButton) {
        if (status.controlling) {
            remoteControlButton->setProperty("qtoxCallActive", true);
            remoteControlButton->setToolTip(tr("停止远程控制对方电脑"));
            remoteControlButton->setEnabled(true);
        } else if (status.awaitingAuth) {
            remoteControlButton->setProperty("qtoxCallActive", true);
            remoteControlButton->setToolTip(tr("正在等待对方确认，点击取消控制请求"));
            remoteControlButton->setEnabled(true);
        } else {
            remoteControlButton->setProperty("qtoxCallActive", false);
            const bool peerDisabled = status.capabilitiesKnown
                && (!status.remoteCaps.enabled || !status.remoteCaps.canReceiveInput);
            remoteControlButton->setEnabled(!peerDisabled);
            remoteControlButton->setToolTip(
                peerDisabled ? (!status.remoteCaps.enabled
                                    ? tr("对方未开启远程控制（可在「设置 → 音视频」开启）")
                                    : stopReasonText(RemoteControl::StopReason::PlatformUnsupported))
                             : tr("请求远程控制对方电脑"));
        }
        applyVideoTheme(this);
    }
    if (screenShareButton) {
        const bool sharingNow = localScreenActive || cameraSource.isScreenActive();
        localScreenActive = sharingNow;
        screenShareButton->setProperty("qtoxCallActive", sharingNow);
        screenShareButton->setToolTip(sharingNow ? tr("停止屏幕共享") : tr("共享屏幕（低带宽清晰桌面）"));
        applyVideoTheme(this);
    }

    if (controllerBar) {
        controllerBar->setVisible(status.controlling || status.awaitingAuth);
        if (status.awaitingAuth) {
            controllerStatusLabel->setText(tr("正在等待对方确认控制请求..."));
            viewOnlyToggleButton->hide();
            shortcutMenuButton->hide();
            syncClipboardButton->hide();
            virtualKeyboardButton->hide();
        } else if (status.controlling) {
            controllerStatusLabel->setText(status.viewOnly ? tr("仅查看模式") : tr("桌面操控已激活"));
            viewOnlyToggleButton->setText(status.viewOnly ? tr("恢复操控") : tr("切换为仅查看"));
            viewOnlyToggleButton->show();
            shortcutMenuButton->setVisible(!status.viewOnly);
            syncClipboardButton->setVisible(!status.viewOnly && status.clipboardAllowed);
            virtualKeyboardButton->setVisible(!status.viewOnly);
        }
    }

    if (videoSurface) {
        const bool fitDesktop = status.controlling || status.remoteCaps.sharingScreen || localScreenActive;
        videoSurface->setFitEntireFrame(fitDesktop);
        const bool inputOn = status.controlling && !status.viewOnly;
        videoSurface->setRemoteInputEnabled(inputOn);
        if (inputOn) {
            videoSurface->setFocus(Qt::OtherFocusReason);
        }
    }
}

void NetCamView::showRemoteNotice(const QString& message)
{
    if (!remoteNoticeLabel || message.isEmpty()) {
        return;
    }
    remoteNoticeLabel->setText(message);
    remoteNoticeLabel->show();
    remoteNoticeTimer.start();
}

void NetCamView::sendShortcutSequence(const QVector<QPair<uint32_t, uint16_t>>& keys)
{
    if (!remoteManager || remoteFriendId == std::numeric_limits<uint32_t>::max()) {
        return;
    }
    for (const auto& pair : keys) {
        remoteManager->sendKeyEvent(remoteFriendId, pair.first, pair.second, true, false, QString());
    }
    for (int i = keys.size() - 1; i >= 0; --i) {
        const auto& pair = keys.at(i);
        remoteManager->sendKeyEvent(remoteFriendId, pair.first, pair.second, false, false, QString());
    }
}

void NetCamView::closeEvent(QCloseEvent* event)
{
    event->ignore();
}
