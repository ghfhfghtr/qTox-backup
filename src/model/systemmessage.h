/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2021 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>

#include <array>

enum class SystemMessageType
{
    // DO NOT CHANGE ORDER
    // These values are saved directly to the DB and read back, changing the
    // order will break persistence!
    fileSendFailed = 0,
    userJoinedConference,
    userLeftConference,
    peerNameChanged,
    peerStateChange,
    titleChanged,
    cleared,
    unexpectedCallEnd,
    outgoingCall,
    incomingCall,
    callEnd,
    messageSendFailed,
    selfJoinedConference,
    selfLeftConference,
    userWentOffline,
    voiceRecordStarted,   // <-- 录音开始提示（类似通话的 "Calling..."）
    voiceRecordFinished,  // <-- 录音结束提示（类似通话的 "Call ended"）
    voiceRecordFailed,    // <-- 录音失败提示
    voiceRecordCancelled, // <-- 取消录制提示
    historyRecoveryComplete, // <-- 离线消息恢复完成提示
    // 【自定义】群内私聊（仅双方可见），必须追加在末尾：
    // 这些值直接存库，插在中间会导致历史消息类型错乱
    groupPrivateMessage, // <-- 群内私聊（args: [0]=方向 [1]=对方名 [2]=正文）
    voiceConversionFailed, // 语音处理失败，仅追加以兼容旧历史编号。
};

struct SystemMessage
{
    using Args = std::array<QString, 4>;
    SystemMessageType messageType;
    QDateTime timestamp;
    Args args;

    QString toString() const
    {
        switch (messageType) {
        case SystemMessageType::voiceConversionFailed:
            return QObject::tr("语音处理失败：%1，未发送原声。").arg(args[0]);
        case SystemMessageType::fileSendFailed:
            return QObject::tr("发送文件“%1”失败").arg(args[0]);
        case SystemMessageType::userJoinedConference:
            return QObject::tr("%1 已加入群聊").arg(args[0]);
        case SystemMessageType::userLeftConference:
            return QObject::tr("%1 已离开群聊").arg(args[0]);
        case SystemMessageType::peerNameChanged:
            return QObject::tr("%1 现在被称为 %2").arg(args[0]).arg(args[1]);
        case SystemMessageType::titleChanged:
            return QObject::tr("%1 将标题设置为 %2").arg(args[0]).arg(args[1]);
        case SystemMessageType::cleared:
            return QObject::tr("已清除");
        case SystemMessageType::unexpectedCallEnd:
            return QObject::tr("与 %1 的通话意外结束。%2").arg(args[0]).arg(args[1]);
        case SystemMessageType::callEnd:
            return QObject::tr("与 %1 的通话已结束。%2").arg(args[0]).arg(args[1]);
        case SystemMessageType::peerStateChange:
            return QObject::tr("%1 现在是 %2", "例如“小杜现在是 在线”").arg(args[0]).arg(args[1]);
        case SystemMessageType::outgoingCall:
            return QObject::tr("正在呼叫 %1").arg(args[0]);
        case SystemMessageType::incomingCall:
            return QObject::tr("%1 正在呼叫").arg(args[0]);
        case SystemMessageType::messageSendFailed:
            return QObject::tr("消息发送失败");
        case SystemMessageType::selfJoinedConference:
            return QObject::tr("您已加入群聊");
        case SystemMessageType::selfLeftConference:
            return QObject::tr("您已离开群聊");
        case SystemMessageType::userWentOffline:
            return QObject::tr("%1 在通话尝试期间离线").arg(args[0]);
        case SystemMessageType::voiceRecordStarted:
            return QObject::tr("录音中...");
        case SystemMessageType::voiceRecordFinished:
            return QObject::tr("录音完成，正在等待发送");
        case SystemMessageType::voiceRecordFailed:
            return QObject::tr("录音失败，请检查麦克风权限和连接");
        case SystemMessageType::voiceRecordCancelled:
            return QObject::tr("已取消录音");
        case SystemMessageType::historyRecoveryComplete:
            return QObject::tr("%1").arg(args[0]);
        case SystemMessageType::groupPrivateMessage:
            // args[0] 为方向标记（发出/收到），args[1] 对方名，args[2] 正文
            return QObject::tr("%1私聊 %2：%3").arg(args[0], args[1], args[2]);
        }
        return {};
    }
};
