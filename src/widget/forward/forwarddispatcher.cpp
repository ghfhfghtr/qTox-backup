/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "forwarddispatcher.h"

#include "src/core/core.h"
#include "src/core/receiptnum.h"
#include "src/model/chatmanager.h"
#include "src/model/conferencemessagedispatcher.h"
#include "src/model/friendmessagedispatcher.h"
#include "src/widget/widget.h"
#include "util/errorlog.h"

namespace Forward {

namespace {

/** 单条发送的内部结果 */
struct SingleResult {
    bool success = false; ///< 是否已送出
    bool viaDispatcher = false; ///< 是否走了分发器（false 表示退回了底层直连）
};

/** 兜底通道需要非 const 底层句柄，集中在这里做一次转换 */
Core& mutableCore(const Core& core)
{
    return const_cast<Core&>(core);
}

SingleResult sendToFriend(const Core& core, const Target& target, const QString& content)
{
    SingleResult result;

    // 走该好友自己的消息分发器：本地回显与历史落库都由它负责
    ChatManager* chatManager = Widget::getInstance() ? Widget::getInstance()->getChatManager() : nullptr;
    FriendMessageDispatcher* dispatcher = nullptr;
    if (chatManager != nullptr) {
        dispatcher = chatManager->getFriendDispatcher(target.friendPk);
    }

    if (dispatcher != nullptr) {
        dispatcher->sendMessage(/*isAction=*/false, content);
        result.success = true;
        result.viaDispatcher = true;
        return result;
    }

    // 兜底：分发器取不到时直连底层，保证内容能送达对方
    // （此时本端不会回显，属异常情况，记入错误日志便于排查）
    ReceiptNum receipt;
    result.success = mutableCore(core).sendMessage(target.friendNum, content, receipt);
    return result;
}

SingleResult sendToConference(const Core& core, const Target& target, const QString& content)
{
    SingleResult result;

    ChatManager* chatManager = Widget::getInstance() ? Widget::getInstance()->getChatManager() : nullptr;
    ConferenceMessageDispatcher* dispatcher = nullptr;
    if (chatManager != nullptr) {
        dispatcher = chatManager->getConferenceDispatcher(target.conferenceId);
    }

    if (dispatcher != nullptr) {
        dispatcher->sendMessage(/*isAction=*/false, content);
        result.success = true;
        result.viaDispatcher = true;
        return result;
    }

    // 兜底：直连底层，群消息能发出去但本端不回显
    mutableCore(core).sendConferenceMessage(target.conferenceNum, content);
    return result;
}

} // namespace

SendReport Dispatcher::sendTo(const Core& core, const Target& target, const QString& content)
{
    SendReport report;

    if (!target.isValid() || content.trimmed().isEmpty()) {
        ErrorLog::record(QStringLiteral("forward_send"),
                         QStringLiteral("目标无效或内容为空，未发送"), 1);
        report.allSkipped = true;
        return report;
    }

    const QString text = content.trimmed();
    const SingleResult result = (target.type == Target::Type::Friend)
                                    ? sendToFriend(core, target, text)
                                    : sendToConference(core, target, text);

    const QString detail =
        QStringLiteral("target=%1 type=%2 len=%3 viaDispatcher=%4")
            .arg(target.name,
                 target.type == Target::Type::Friend ? QStringLiteral("friend")
                                                     : QStringLiteral("conference"))
            .arg(text.size())
            .arg(result.viaDispatcher ? QStringLiteral("yes") : QStringLiteral("no"));

    if (result.success) {
        ++report.successCount;
        ErrorLog::recordOk(result.viaDispatcher ? QStringLiteral("forward_dispatcher")
                                                : QStringLiteral("forward_raw"),
                           result.viaDispatcher ? QStringLiteral("走消息分发器发送成功")
                                                : QStringLiteral("分发器缺失，已退回底层直发"),
                           detail);
    } else {
        ++report.failureCount;
        ErrorLog::record(QStringLiteral("forward_send"), QStringLiteral("发送失败"), 1, detail);
    }

    return report;
}

SendReport Dispatcher::send(const Core& core, const TargetList& targets,
                           const QStringList& contents)
{
    SendReport report;

    if (targets.isEmpty() || contents.isEmpty()) {
        ErrorLog::record(QStringLiteral("forward_send"),
                         QStringLiteral("没有选中目标或没有内容，未发送"), 2);
        report.allSkipped = true;
        return report;
    }

    for (const Target& target : targets) {
        for (const QString& content : contents) {
            const SendReport one = sendTo(core, target, content);
            report.successCount += one.successCount;
            report.failureCount += one.failureCount;
            report.allSkipped = report.allSkipped && one.allSkipped;
        }
    }

    return report;
}

} // namespace Forward