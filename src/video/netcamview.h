/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/toxpk.h"
#include "src/video/videomode.h"

#include <QPair>
#include <QPointer>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <cstdint>
#include <limits>

class QHBoxLayout;
class QLabel;
class QStackedWidget;
class MaskablePixmapWidget;
struct vpx_image;
class VideoSource;
class QFrame;
class MovableWidget;
class QVBoxLayout;
class VideoSurface;
class QPushButton;
class QKeyEvent;
class QCloseEvent;
class QScreen;
class QShowEvent;
class CameraSource;
class Settings;
class Style;
class Profile;
class RemoteControlManager;

class NetCamView : public QWidget
{
    Q_OBJECT

public:
    NetCamView(ToxPk friendPk_, CameraSource& cameraSource, Settings& settings, Style& style,
               Profile& profile, QWidget* parent = nullptr);
    ~NetCamView() override;

    virtual void show(VideoSource* source, const QString& title);
    virtual void hide();
    void setDetached(bool detached);
    void attachToChat(QWidget* host);
    void setCompact(bool compact);
    void setVideoEnabled(bool enabled);
    bool videoEnabled() const { return videoMode; }
    void setCallStatus(const QString& status);
    bool isCompact() const { return compact; }
    void setSelfPreviewVisible(bool visible);
    bool selfPreviewVisible() const;
    void applyTheme();
    void applyVideoTheme(QWidget* root);

    void setSource(VideoSource* s);
    void setFriendId(uint32_t friendId, RemoteControlManager* manager);
    void setTitle(const QString& title);
    QSize getSurfaceMinSize();

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    QVBoxLayout* verLayout;
    VideoSurface* videoSurface;
    QPushButton* enterFullScreenButton = nullptr;

signals:
    void appearanceChanged();
    void videoCallEnd();
    void volMuteToggle();
    void micMuteToggle();
    void detachRequested();
    void fullScreenToggleRequested();

public slots:
    void setShowMessages(bool show, bool notify = false);
    void updateMuteVolButton(bool isMuted);
    void updateMuteMicButton(bool isMuted);

private slots:
    void updateRatio();

private:
    void updateFrameSize(QSize size);
    void updateEmbeddedGeometry();
    void updateAvatarSize();
    void updatePreviewBoundary(bool reset);
    QPushButton* createButton(const QString& name, const QString& state);
    void toggleFullScreen();
    void endVideoCall();
    void toggleVideoPreview();
    void toggleScreenShare();
    void startScreenShareForScreen(QScreen* screen);
    void stopScreenShare(bool restorePrevious);
    void onRemoteControlButtonClicked();
    void updateRemoteControlUi();
    void showRemoteNotice(const QString& message);
    void sendShortcutSequence(const QVector<QPair<uint32_t, uint16_t>>& keys);
    void updateButtonState(QPushButton* btn, bool active);
    void closeEvent(QCloseEvent* event) override;
    VideoSurface* selfVideoSurface;
    MovableWidget* selfFrame;
    ToxPk friendPk;
    uint32_t remoteFriendId = std::numeric_limits<uint32_t>::max();
    QPointer<RemoteControlManager> remoteManager;
    QVector<QMetaObject::Connection> connections;
    QVector<QMetaObject::Connection> remoteConnections;
    QHBoxLayout* buttonLayout = nullptr;
    QPushButton* toggleMessagesButton = nullptr;
    QPushButton* detachButton = nullptr;
    QFrame* buttonPanel = nullptr;
    QFrame* controlledBanner = nullptr;
    QLabel* controlledBannerLabel = nullptr;
    QPushButton* controlledStopButton = nullptr;
    QFrame* controllerBar = nullptr;
    QLabel* controllerStatusLabel = nullptr;
    QPushButton* viewOnlyToggleButton = nullptr;
    QPushButton* shortcutMenuButton = nullptr;
    QPushButton* syncClipboardButton = nullptr;
    QPushButton* virtualKeyboardButton = nullptr;
    QLabel* remoteNoticeLabel = nullptr;
    QTimer remoteNoticeTimer;
    QString savedDeviceBeforeScreen;
    VideoMode savedModeBeforeScreen;
    bool localScreenActive = false;
    QLabel* callTitle = nullptr;
    QLabel* callState = nullptr;
    QLabel* voiceName = nullptr;
    QLabel* voiceState = nullptr;
    QStackedWidget* stage = nullptr;
    MaskablePixmapWidget* voiceAvatar = nullptr;
    QPointer<VideoSource> incomingSource;
    bool videoMode = true;
    QPushButton* selfPreviewToggle = nullptr;
    QPointer<QWidget> embeddedHost;
    bool compact = false;
    bool detached = false;
    QPushButton* volumeButton = nullptr;
    QPushButton* microphoneButton = nullptr;
    QPushButton* screenShareButton = nullptr;
    QPushButton* remoteControlButton = nullptr;
    QPushButton* endVideoButton = nullptr;
    CameraSource& cameraSource;
    Settings& settings;
    Style& style;
};
