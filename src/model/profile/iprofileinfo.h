/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "util/interface.h"

#include <QObject>
#include <optional>

class ToxId;

class IProfileInfo
{
public:
    enum class RenameResult
    {
        OK,
        EmptyName,
        ProfileAlreadyExists,
        Error
    };

    enum class SaveResult
    {
        OK,
        EmptyPath,
        NoWritePermission,
        Error
    };

    enum class SetAvatarResult
    {
        OK,
        EmptyPath,
        CanNotOpen,
        CanNotRead,
        TooLarge
    };

    IProfileInfo() = default;
    virtual ~IProfileInfo();
    IProfileInfo(const IProfileInfo&) = default;
    IProfileInfo& operator=(const IProfileInfo&) = default;
    IProfileInfo(IProfileInfo&&) = default;
    IProfileInfo& operator=(IProfileInfo&&) = default;

    virtual bool setPassword(const QString& password) = 0;
    virtual bool setPasswordWithCurrent(const QString& password, const QString& currentPassword)
    {
        Q_UNUSED(currentPassword)
        return setPassword(password);
    }
    virtual bool canChangePasswordAfterRecovery() const { return false; }
    virtual bool setPasswordAfterRecovery(const QString& password)
    {
        Q_UNUSED(password)
        return false;
    }
    virtual std::optional<QString> createRecoveryCode(const QString& currentPassword)
    {
        Q_UNUSED(currentPassword)
        return {};
    }
    virtual bool deletePassword() = 0;
    virtual bool isEncrypted() const = 0;

    virtual void copyId() const = 0;

    virtual void setUsername(const QString& name) = 0;
    virtual void setStatusMessage(const QString& status) = 0;

    virtual QString getProfileName() const = 0;
    virtual RenameResult renameProfile(const QString& name) = 0;
    virtual SaveResult exportProfile(const QString& path) const = 0;
#ifdef Q_OS_ANDROID
    virtual void syncForExport() const = 0;
#endif
    virtual QStringList removeProfile() = 0;
    virtual void logout() = 0;
    virtual void destroyAllLocalData() = 0; // 阅后自焚：立即销毁所有本地数据

    virtual void copyQr(const QImage& image) const = 0;
    virtual SaveResult saveQr(const QImage& image, const QString& path) const = 0;

    virtual SetAvatarResult setAvatar(const QString& path) = 0;
    virtual void removeAvatar() = 0;

    DECLARE_SIGNAL(idChanged, const ToxId&);
    DECLARE_SIGNAL(usernameChanged, const QString&);
    DECLARE_SIGNAL(statusMessageChanged, const QString&);
};
