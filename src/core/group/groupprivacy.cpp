/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "groupprivacy.h"

#include "groupmoderation.h"

#include "src/core/core.h"

#include <QObject>

namespace Group {

QString PrivacySettings::validateName(const QString& name)
{
    if (name.trimmed().isEmpty()) return QObject::tr("请输入群组名称");
    if (name.toUtf8().size() > TOX_GROUP_MAX_GROUP_NAME_LENGTH)
        return QObject::tr("群组名称过长，最多支持 %1 字节（中文通常每字占 3 字节）")
            .arg(TOX_GROUP_MAX_GROUP_NAME_LENGTH);
    return {};
}

QString PrivacySettings::validatePassword(const QString& password)
{
    if (password.toUtf8().size() > TOX_GROUP_MAX_PASSWORD_SIZE)
        return QObject::tr("群密码过长，最多支持 %1 字节（中文通常每字占 3 字节）")
            .arg(TOX_GROUP_MAX_PASSWORD_SIZE);
    return {};
}

Tox_Group_Privacy_State PrivacySettings::toToxState(Privacy privacy)
{
    switch (privacy) {
    case Privacy::Private:
        return TOX_GROUP_PRIVACY_STATE_PRIVATE;
    case Privacy::Public:
        break;
    }
    return TOX_GROUP_PRIVACY_STATE_PUBLIC;
}

QString PrivacySettings::displayName(Privacy privacy)
{
    switch (privacy) {
    case Privacy::Public:
        return QObject::tr("公开");
    case Privacy::Private:
        return QObject::tr("私密");
    }
    return QObject::tr("公开");
}

ModerationResult PrivacySettings::applyPassword(Core& core, uint32_t groupId,
                                                const QString& password)
{
    const QString validation = validatePassword(password);
    if (!validation.isEmpty()) return ModerationResult::fail(validation);
    const Decision own = Permissions::checkOwnAction(core, groupId, Action::SetPassword);
    if (!own.allowed) {
        return ModerationResult::fail(own.reason);
    }

    QString error;
    if (!core.setGroupPassword(groupId, password, &error)) {
        return ModerationResult::fail(error);
    }
    return ModerationResult::ok();
}

ModerationResult PrivacySettings::applyPeerLimit(Core& core, uint32_t groupId, uint16_t peerLimit)
{
    const Decision own = Permissions::checkOwnAction(core, groupId, Action::SetPeerLimit);
    if (!own.allowed) {
        return ModerationResult::fail(own.reason);
    }

    QString error;
    if (!core.setGroupPeerLimit(groupId, peerLimit, &error)) {
        return ModerationResult::fail(error);
    }
    return ModerationResult::ok();
}

ModerationResult PrivacySettings::applyTopicLock(Core& core, uint32_t groupId, bool enabled)
{
    const Decision own = Permissions::checkOwnAction(core, groupId, Action::SetTopicLock);
    if (!own.allowed) {
        return ModerationResult::fail(own.reason);
    }

    QString error;
    if (!core.setGroupTopicLockEnabled(groupId, enabled, &error)) {
        return ModerationResult::fail(error);
    }
    return ModerationResult::ok();
}

} // namespace Group
