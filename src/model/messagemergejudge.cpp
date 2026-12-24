#include "messagemergejudge.h"

#include "message.h"

bool MessageMergeJudge::shouldMerge(const ToxPk& lastSender,
                                    const ToxPk& incomingSender,
                                    const QString& lastContent,
                                    const QDateTime& lastTimestamp,
                                    bool lastIsAction,
                                    bool lastIsEdited,
                                    const Message& incoming)
{
    // 同发送者才可能是同一条逻辑消息。
    if (lastSender != incomingSender) {
        return false;
    }
    // /me 动作消息不参与合并，避免改变既有语义。
    if (lastIsAction || incoming.isAction) {
        return false;
    }
    // 已编辑的消息不参与合并：编辑后的正文与后续分段拼接会得到错误内容。
    if (lastIsEdited) {
        return false;
    }
    // 到达间隔必须落在 [0, kMergeGapMs]。gapMs >= 0 排除时钟回拨/乱序造成的负间隔。
    const qint64 gapMs = lastTimestamp.msecsTo(incoming.timestamp);
    if (gapMs < 0 || gapMs > kMergeGapMs) {
        return false;
    }
    // 长度闸：前一段必须已经是"长文的一个分段"才允许继续并入。
    const int lastBytes = lastContent.toUtf8().size();
    if (lastBytes < kMinPartBytes || lastBytes >= kMaxMergedLongMsgBytes) {
        return false;
    }
    return true;
}

QString MessageMergeJudge::describe(const ToxPk& sender,
                                    qint64 gapMs,
                                    int lastBytes,
                                    int mergedBytes)
{
    return QStringLiteral("merged part sender=%1 gapMs=%2 lastBytes=%3 mergedBytes=%4")
        .arg(sender.toString(), QString::number(gapMs), QString::number(lastBytes),
             QString::number(mergedBytes));
}
