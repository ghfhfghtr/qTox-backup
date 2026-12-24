/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "util/interface.h"

#include <QRect>
#include <QString>

class IVideoSettings
{
public:
    IVideoSettings() = default;
    virtual ~IVideoSettings();
    IVideoSettings(const IVideoSettings&) = default;
    IVideoSettings& operator=(const IVideoSettings&) = default;
    IVideoSettings(IVideoSettings&&) = default;
    IVideoSettings& operator=(IVideoSettings&&) = default;

    virtual QString getVideoDev() const = 0;
    virtual void setVideoDev(const QString& deviceSpecifier) = 0;

    virtual QRect getScreenRegion() const = 0;
    virtual void setScreenRegion(const QRect& value) = 0;

    virtual bool getScreenGrabbed() const = 0;
    virtual void setScreenGrabbed(bool value) = 0;

    virtual QRect getCamVideoRes() const = 0;
    virtual void setCamVideoRes(QRect newValue) = 0;

    virtual float getCamVideoFPS() const = 0;
    virtual void setCamVideoFPS(float newValue) = 0;

    virtual bool getRemoteControlEnabled() const = 0;
    virtual void setRemoteControlEnabled(bool enabled) = 0;

    virtual int getRemoteControlAuthMode() const = 0;
    virtual void setRemoteControlAuthMode(int mode) = 0;

    virtual QString getRemoteControlPasscode() const = 0;
    virtual void setRemoteControlPasscode(const QString& passcode) = 0;

    virtual bool getRemoteControlAllowClipboard() const = 0;
    virtual void setRemoteControlAllowClipboard(bool enabled) = 0;

    virtual bool getRemoteControlBlockDangerousHotkeys() const = 0;
    virtual void setRemoteControlBlockDangerousHotkeys(bool enabled) = 0;

    virtual bool getRemoteControlRestoreCamera() const = 0;
    virtual void setRemoteControlRestoreCamera(bool enabled) = 0;

    DECLARE_SIGNAL(videoDevChanged, const QString& device);
    DECLARE_SIGNAL(screenRegionChanged, const QRect& region);
    DECLARE_SIGNAL(screenGrabbedChanged, bool enabled);
    DECLARE_SIGNAL(camVideoResChanged, const QRect& region);
    DECLARE_SIGNAL(camVideoFPSChanged, unsigned short fps);
    DECLARE_SIGNAL(remoteControlEnabledChanged, bool enabled);
    DECLARE_SIGNAL(remoteControlAuthModeChanged, int mode);
    DECLARE_SIGNAL(remoteControlPasscodeChanged, const QString& passcode);
    DECLARE_SIGNAL(remoteControlAllowClipboardChanged, bool enabled);
    DECLARE_SIGNAL(remoteControlBlockDangerousHotkeysChanged, bool enabled);
    DECLARE_SIGNAL(remoteControlRestoreCameraChanged, bool enabled);
};
