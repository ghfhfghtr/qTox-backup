/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "forwardtargets.h"

#include "src/conferencelist.h"
#include "src/friendlist.h"
#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/persistence/profile.h"
#include "src/widget/tool/identicon.h"

#include <QPainter>
#include <QPainterPath>

namespace Forward {

QPixmap TargetBuilder::makeCircleAvatar(const QPixmap& src, int size)
{
    QPixmap result(size, size);
    result.fill(Qt::transparent);

    if (src.isNull()) {
        return result;
    }

    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    // 按短边居中裁成方形后再切圆，保证头像不变形
    const QSize scaled = src.size().scaled(size, size, Qt::KeepAspectRatio);
    const QRect target(QPoint((size - scaled.width()) / 2, (size - scaled.height()) / 2), scaled);

    QPainterPath clip;
    clip.addEllipse(QRectF(0, 0, size, size));
    painter.setClipPath(clip);
    painter.drawPixmap(target, src);

    return result;
}

TargetList TargetBuilder::collect(FriendList& friendList, ConferenceList& conferenceList,
                                  Profile& profile, int avatarSize)
{
    TargetList targets;

    for (Friend* f : friendList.getAllFriends()) {
        if (f == nullptr) {
            continue;
        }
        Target target;
        target.type = Target::Type::Friend;
        target.name = f->getDisplayedName();
        target.friendPk = f->getPublicKey();
        target.friendNum = f->getId();
        target.avatar = makeCircleAvatar(profile.loadAvatar(target.friendPk, target.name), avatarSize);
        targets.append(std::move(target));
    }

    // 群聊放在好友之后，列表本身带"好友"/"群聊"两个分组标题
    for (Conference* conf : conferenceList.getAllConferences()) {
        if (conf == nullptr) {
            continue;
        }
        // 群名兜底：优先保存的群名，没有标题才用默认显示名
        const QString savedName = conf->getName().trimmed();
        Target target;
        target.type = Target::Type::Conference;
        target.name = savedName.isEmpty() ? conf->getDisplayedName() : savedName;
        target.conferenceNum = conf->getId();
        target.conferenceId = conf->getPersistentId();
        QPixmap avatar = profile.loadConferenceAvatar(target.conferenceId);
        if (avatar.isNull())
            avatar = generateLetterAvatar(target.name, avatarSize, target.conferenceId.getByteArray());
        target.avatar = makeCircleAvatar(avatar, avatarSize);
        targets.append(std::move(target));
    }

    (void)avatarSize;
    return targets;
}

} // namespace Forward
