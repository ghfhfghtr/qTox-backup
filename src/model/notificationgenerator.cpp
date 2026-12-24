/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2020 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "notificationgenerator.h"
#include "src/persistence/errorlogpath.h"

#include "util/display.h"

namespace {

QPixmap getSenderAvatar(Profile* profile, const ToxPk& sender, const QString& name = {})
{
    if (!profile) return {};
    return name.isEmpty() ? profile->loadAvatar(sender) : profile->loadAvatar(sender, name);
}
} // namespace

NotificationGenerator::NotificationGenerator(const INotificationSettings& notificationSettings_,
                                             Profile* profile_)
    : notificationSettings(notificationSettings_)
    , profile(profile_)
{
}

NotificationGenerator::~NotificationGenerator() = default;

NotificationData NotificationGenerator::friendMessageNotification(const Friend* f, const QString& message)
{
    NotificationData ret;
    ret.category = "im.received";

    if (notificationSettings.getNotifyHide()) {
        ret.title = tr("新消息");
        return ret;
    }

    ret.title = f->getDisplayedName();
    ret.message = message;
    ret.pixmap = getSenderAvatar(profile, f->getPublicKey());

    return ret;
}

NotificationData NotificationGenerator::incomingCallNotification(const Friend* f)
{
    NotificationData ret;
    ret.category = "call.incoming";

    if (notificationSettings.getNotifyHide()) {
        ret.title = tr("来电");
        return ret;
    }

    ret.title = f->getDisplayedName();
    ret.message = tr("来电");
    ret.pixmap = getSenderAvatar(profile, f->getPublicKey());

    return ret;
}

NotificationData NotificationGenerator::conferenceMessageNotification(const Conference* c,
                                                                      const ToxPk& sender,
                                                                      const QString& message)
{
    QtoxDiagnosticScope diagnostic("生成群桌面通知", -1, c);
    NotificationData ret;
    ret.category = "transfer";
    if (c == nullptr) {
        qWarning() << "[GroupLifecycle] missing conference model for notification";
        return ret;
    }

    if (notificationSettings.getNotifyHide()) {
        ret.title = tr("新群聊消息");
        return ret;
    }

    diagnostic.stage("读取当前群标题和发送者名称");
    ret.title = c->getDisplayedName();
    // 只读取当前会话，不保存或遍历可能已经随退群释放的模型指针。
    const QString name = c->getPeerList().value(sender);
    const QString senderName = name.isEmpty() ? tr("群成员") : name;
    ret.message = senderName + ": " + message;
    diagnostic.stage("加载通知头像");
    ret.pixmap = getSenderAvatar(profile, sender, senderName);
    diagnostic.stage("通知数据已生成");

    return ret;
}

NotificationData NotificationGenerator::fileTransferNotification(const Friend* f,
                                                                 const QString& filename,
                                                                 size_t fileSize)
{
    NotificationData ret;
    ret.category = "transfer";

    if (notificationSettings.getNotifyHide()) {
        ret.title = tr("收到文件传输");
        return ret;
    }

    //: e.g. Bob - file transfer
    ret.title = tr("%1 - 文件传输").arg(f->getDisplayedName());
    ret.message = filename + " (" + getHumanReadableSize(fileSize) + ")";
    ret.pixmap = getSenderAvatar(profile, f->getPublicKey());

    return ret;
}

NotificationData NotificationGenerator::conferenceInvitationNotification(const Friend* from)
{
    NotificationData ret;
    ret.category = "im";

    if (notificationSettings.getNotifyHide()) {
        ret.title = tr("收到群聊邀请");
        return ret;
    }

    ret.title = tr("%1 邀请您加入群聊。").arg(from->getDisplayedName());
    ret.message = "";
    ret.pixmap = getSenderAvatar(profile, from->getPublicKey());

    return ret;
}

NotificationData NotificationGenerator::friendRequestNotification(const ToxPk& sender,
                                                                  const QString& message)
{
    NotificationData ret;
    ret.category = "im";

    if (notificationSettings.getNotifyHide()) {
        ret.title = tr("收到好友请求");
        return ret;
    }

    ret.title = tr("收到来自 %1 的好友请求").arg(sender.toString());
    ret.message = message;

    return ret;
}

void NotificationGenerator::onNotificationActivated()
{
    // 通知内容不缓存联系人或群模型，不再有需要清理的裸指针。
}
