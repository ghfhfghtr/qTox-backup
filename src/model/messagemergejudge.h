/*
 * 长文本消息分段合并的唯一判定组件
 *
 * 背景
 * ----
 * 超过单条协议上限的长文会被 splitMessage() 切成 N 段发送。发送方侧 N 段在
 * 组装阶段被合成一条，所以显示为一个完整气泡；接收方侧则按段到达，直接渲染
 * 就成了 N 个分段气泡 —— 两端显示不一致。
 *
 * 为什么必须独立成组件
 * --------------------
 * 合并有两条入口，二者必须使用完全相同的判据：
 *   1) 实时接收：SessionChatLog::onMessageReceived()
 *   2) 历史重载：ChatHistory::loadHistoryIntoSessionChatLog() -> insertCompleteMessageAtIdx()
 * 此前判据只写死在 (1) 内部（局部 constexpr），(2) 拿不到，于是"刚收到时已合并、
 * 重启软件后又变回分段"。判据与执行分离正是这类 bug 的根源，故抽到此处。
 */
#ifndef MESSAGEMERGEJUDGE_H
#define MESSAGEMERGEJUDGE_H

#include <QDateTime>
#include <QString>

#include "src/core/toxpk.h"

class Message;

/**
 * @brief 判定"新到达的一段"是否应并入前一段已存在的消息
 *
 * 纯函数，不持有状态，可被任意入口安全复用。
 */
class MessageMergeJudge
{
public:
    /* 同一条逻辑消息的分段由同一条消息流连续送达，间隔仅十几到一百多毫秒
     * （用户日志实测 12/14/19/60/73/144ms，跨分段 411/328ms）；真人连发两条
     * 独立消息几乎不可能落在 1500ms 内。取 1500ms：对实测 411ms 有 3.6 倍余量，
     * 同时远小于真人手动连发的典型间隔。 */
    static constexpr qint64 kMergeGapMs = 1500;

    /* 前一段至少 200 字节才允许并入下一段。真人手打短消息（你好/收到/嗯）远小于此，
     * 不会被粘进上一条；被切分的长文每段必然接近单条上限，天然满足。
     * 方向上仍是"宁可漏合并，不可误合并"。 */
    static constexpr int kMinPartBytes = 200;

    /* 单条日志项允许合并到的最大字节数（约 512KB）。纯粹防止异常对端用海量分段
     * 把单条日志撑成无界大小。 */
    static constexpr int kMaxMergedLongMsgBytes = 512 * 1024;

    /**
     * @brief 判断 @p incoming 是否应并入前一段已存在的消息
     *
     * @param lastSender    前一段的发送者
     * @param incomingSender 新到达这一段的发送者（Message 本身不含发送者）
     * @param lastContent   前一段的正文（用于长度闸）
     * @param lastTimestamp 前一段的时间戳
     * @param lastIsAction  前一段是否 /me 动作消息
     * @param lastIsEdited  前一段是否已被编辑（编辑过的不能被后续段污染）
     * @param incoming      新到达的一段
     * @return true 表示应并入前一段
     */
    static bool shouldMerge(const ToxPk& lastSender,
                            const ToxPk& incomingSender,
                            const QString& lastContent,
                            const QDateTime& lastTimestamp,
                            bool lastIsAction,
                            bool lastIsEdited,
                            const Message& incoming);

    /**
     * @brief 生成合并诊断行，供调用方输出
     * @param sender      发送者
     * @param gapMs       到达间隔
     * @param lastBytes   合并前前一段的字节数
     * @param mergedBytes 合并后总字节数
     * @return "merged part sender=... gapMs=... lastBytes=... mergedBytes=..."
     */
    static QString describe(const ToxPk& sender, qint64 gapMs, int lastBytes, int mergedBytes);
};

#endif // MESSAGEMERGEJUDGE_H
