/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "groupprivatemessage.h"

#include "src/core/core.h"

#include <QCoreApplication>

namespace Group {

namespace {

/// 取翻译文本
const QString T(const char* text)
{
    return QCoreApplication::translate("GroupPrivateMessage", text);
}

}  // namespace

size_t PrivateMessage::byteLength(const QString& content)
{
    // UTF-8 字节数，与协议层实际长度判定一致。
    // QString::size() 返回的是 UTF-16 码元数，中文一字算 1，
    // 而协议看到的是 3 字节 —— 用 size() 判断超长会漏掉三分之二的超长情况。
    return static_cast<size_t>(content.toUtf8().size());
}

bool PrivateMessage::isTooLong(const QString& content, size_t* outBytes)
{
    const size_t bytes = byteLength(content);
    if (outBytes != nullptr) {
        *outBytes = bytes;
    }
    return bytes > MaxBytes;
}

int PrivateMessage::remainingBytes(const QString& content)
{
    const size_t bytes = byteLength(content);
    if (bytes >= MaxBytes) {
        return 0;
    }
    return static_cast<int>(MaxBytes - bytes);
}

PrivateMessage::Result PrivateMessage::send(Core& core, uint32_t groupId, uint32_t peerNumber,
                                            const QString& content, QString* reason)
{
    const auto fail = [reason](Result r, const QString& why) {
        if (reason != nullptr) {
            *reason = why;
        }
        return r;
    };

    const QString trimmed = content.trimmed();
    if (trimmed.isEmpty()) {
        return fail(Result::Empty, T("消息内容为空"));
    }

    /* 长度校验必须在调用协议之前做。
     * 否则超长时协议只会回一个枚举值 7，而界面上呈现出来就是
     * "发送失败 错误码7"，用户完全看不懂自己发了什么、为什么发不出去。 */
    const size_t bytes = byteLength(trimmed);
    if (bytes > MaxBytes) {
        return fail(Result::TooLong,
                    T("消息太长：当前 %1 字节，上限 %2 字节（约 %3 个汉字）。请缩短后重试。")
                        .arg(bytes)
                        .arg(MaxBytes)
                        .arg(MaxBytes / 3));
    }

    QString coreError;
    if (core.sendGroupPrivateMessage(groupId, peerNumber, trimmed, /*isAction=*/false,
                                     &coreError)) {
        return Result::Sent;
    }

    // 核心已经给出了中文原因，这里按需补一句更具体的
    if (coreError.contains(T("群不存在"))) {
        return fail(Result::GroupNotFound, coreError);
    }
    if (coreError.contains(T("不在群里"))) {
        return fail(Result::PeerNotFound, coreError);
    }
    if (coreError.contains(T("已断开"))) {
        return fail(Result::Disconnected, coreError);
    }
    if (coreError.isEmpty()) {
        return fail(Result::Failed, T("发送失败，请稍后重试。"));
    }
    return fail(Result::Failed, coreError);
}

}  // namespace Group