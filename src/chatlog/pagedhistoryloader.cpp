/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 *
 * ============================================================================
 * 组件：PagedHistoryLoader —— 聊天历史分页加载的策略中枢
 * 职责边界见同名头文件顶部说明。本文件只实现策略决策，不碰渲染与数据库。
 * ========================================================================== */

#include "src/chatlog/pagedhistoryloader.h"

#include <QDebug>

namespace {
/* 回收阈值滞回：达到 maxWindowRows 才触发回收，一路降到 minWindowRows 才停。
 * 滞回的作用是避免"刚好卡在边界上"时反复回收/加载，视觉上表现为滚动条抖动。
 *
 * 【根治·2026-10-10】由 100 提到 500。滞回太小是这次"消息区持续闪跳"的直接推手：
 * 触发线 500、回收目标 400，缓冲仅 100 条，刷屏时刚回收完立刻又越过触发线，
 * 每 3 秒一次"移除 240 条渲染行 + 整场重排"。
 * 滞回必须显著大于"两次回收之间可能涌入的条数"，否则形同虚设。 */
constexpr size_t kHysteresisRows = 500;
} // namespace

PagedHistoryLoader::PagedHistoryLoader(const Config &cfg, QObject *parent)
    : QObject(parent)
    , config_(cfg)
{
    if (!config_.isValid()) {
        qWarning() << "[PagedLog] 配置非法(min<=max, pageSize>0)，已修正为";
        // 修正为合法值而不是直接丢弃调用方意图：min 收到 max 以下即可
        config_.minWindowRows = std::min(config_.minWindowRows, config_.maxWindowRows);
        if (config_.pageSize == 0) {
            config_.pageSize = 100;
        }
        qWarning() << "[PagedLog] max=" << config_.maxWindowRows
                   << "min=" << config_.minWindowRows
                   << "pageSize=" << config_.pageSize;
    }
}

void PagedHistoryLoader::attach(IChatLog *log)
{
    log_ = log;
    rowsAtLastCheck_ = windowRows();
    qDebug().nospace() << "[PagedLog] attach: 当前窗口" << rowsAtLastCheck_
                       << "条, 上限" << config_.maxWindowRows
                       << ", 单页" << config_.pageSize;
}

void PagedHistoryLoader::detach()
{
    log_ = nullptr;
    rowsAtLastCheck_ = 0;
}

size_t PagedHistoryLoader::windowRows() const
{
    if (log_ == nullptr) {
        return 0;
    }
    const ChatLogIdx first = log_->getFirstIdx();
    const ChatLogIdx next = log_->getNextIdx();
    if (next <= first) {
        return 0;
    }
    return static_cast<size_t>(next.get() - first.get());
}

bool PagedHistoryLoader::shouldLoadOlder(int distanceFromTop) const
{
    if (log_ == nullptr) {
        return false;
    }
    if (!hasMoreOlder()) {
        return false;
    }
    return distanceFromTop <= config_.loadTriggerPixels;
}

bool PagedHistoryLoader::hasMoreOlder() const
{
    if (log_ == nullptr) {
        return false;
    }
    // 最早一条已经是 idx 0，说明数据库里没有更早的了
    return log_->getFirstIdx().get() > 0;
}

void PagedHistoryLoader::onLoaded(size_t loadedCount)
{
    Q_UNUSED(loadedCount)
    rowsAtLastCheck_ = windowRows();
    // 加载完成后立刻检查是否需要回收：加载得多说明用户正在向上翻，
    // 此时窗口必然超过上限，不回收就等于分页没生效。
    enforceWindowLimit();
}

bool PagedHistoryLoader::windowExceedsLimit() const
{
    /* 打一行诊断：这是"该不该回收"的唯一判定点，线上排查分页不回收时
     * 先看这行 —— 若它没出现，说明维护逻辑没被触发（渲染队列未排空）；
     * 若出现但没回收，说明 windowRows() 与上限的比较有问题。 */
    const bool exceeds = log_ != nullptr && windowRows() > config_.maxWindowRows;
    if (log_ != nullptr) {
        qDebug().nospace() << "[PagedLog] 窗口检查:" << windowRows()
                           << "条(上限" << config_.maxWindowRows << ") -> "
                           << (exceeds ? "超限" : "正常");
    }
    return exceeds;
}

void PagedHistoryLoader::enforceWindowLimit()
{
    if (log_ == nullptr) {
        return;
    }

const size_t rows = windowRows();

  // 未达上限：什么都不做。这是最常见的路径，保持零开销。
  if (rows <= config_.maxWindowRows) {
      rowsAtLastCheck_ = rows;
      stuckWindowRows_ = 0;  // 窗口已回到上限内，解除卡住状态
      return;
  }

    /* 【根治·节流】两次回收之间至少间隔这么久。
     *
     * 回收要移除成百上千条渲染行并触发整场重排，是**重操作**；
     * 而刷屏时窗口条数会持续越过上限，若不节流就会变成
     * "回收 → 立刻又超限 → 再回收"的高频循环，日志实测每 3 秒一次，
     * 用户看到的就是消息区永远在闪跳。
     *
     * 配合放大的上限与滞回（3000 / 2000 / 500），
     * 节流只是兜底，正常情况下根本不会走到这里。
     */
    constexpr qint64 kMinEvictIntervalMs = 60 * 1000;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (lastEvictAtMs_ != 0 && (nowMs - lastEvictAtMs_) < kMinEvictIntervalMs) {
        rowsAtLastCheck_ = rows;
        return;
    }

  /* 【防死循环】已经因"回收无进展"停过手，且窗口规模没变 → 不再重试。
   * 强行反复重试只会空转，每轮都触发 UI 移除渲染行 + 重新布局，
   * 表现为消息区不停跳动闪屏。窗口规模变了说明情况已变化，允许重新尝试。 */
  if (stuckWindowRows_ != 0 && rows == stuckWindowRows_) {
      rowsAtLastCheck_ = rows;
      return;
  }

    // 计算要回收多少：落到滞回下限即可，避免一次砍太多导致用户又得往回滚
    const size_t targetRows = std::max(config_.minWindowRows,
                                       config_.maxWindowRows - kHysteresisRows);
    if (rows <= targetRows) {
        rowsAtLastCheck_ = rows;
        return;
    }

    const ChatLogIdx first = log_->getFirstIdx();
    const size_t toEvict = rows - targetRows;
    // idx 从 0 起连续递增，回收 toEvict 条即把边界推到 first + toEvict。
    // 即使 first 非 0（之前已回收过），这个算式同样正确。
    const ChatLogIdx evictBefore(static_cast<size_t>(first.get() + toEvict));

    qDebug().nospace() << "[PagedLog] 窗口超限" << rows << "条(上限"
                       << config_.maxWindowRows << "), 回收" << toEvict
                       << "条, 保留[" << evictBefore.get() << "," << log_->getNextIdx().get() << ")";

    const size_t evicted = log_->evictBefore(evictBefore);
    if (evicted > 0) {
        lastEvictAtMs_ = QDateTime::currentMSecsSinceEpoch();
        rowsAtLastCheck_ = windowRows();
        // 转发给 UI：UI 需要移除对应渲染行。
        // 注意这里不直接连 chatLog 的信号 —— loaders 可能被复用/更换会话，
        // 显式由策略对象转发更可控，也便于将来加入"跳过正在显示的行"等策略。
        //
        // 【关键】firstEvictedIdx 是**回收前的窗口起点 first**，而不是 evictBefore。
        // evictBefore(b) 的语义是"删掉 idx < b 的消息"，所以真正被删的区间是
        // [first, b)；UI 要移除的渲染行也正是这个区间。
// 误传 evictBefore 会让 UI 去删 [b, b+evicted) —— 那里面的消息
      // 还活着，于是 chatLineStorage 残留指向已回收 idx 的 ChatLine，
      // 之后 layout() 读到已销毁的 ChatLogItem，访问违规 0xC0000005。
      emit windowEvicted(first, evicted);
  } else {
      /* 【防死循环·2026-10-10】回收请求了但一条都没回收成功，必须停手。
       *
       * evictBefore() 会主动跳过两类条目：正在传输的文件、待发送但未收到回执的消息。
       * 一旦窗口里存在这类条目，它就把边界前移并直接 break，返回 0。
       *
       * 旧实现这里什么都不做，而 windowExceedsLimit() 下一帧照旧返回 true
       * → 同一个请求被无限重试。日志实测（qtox.log）：
       *   窗口超限589条(上限500), 回收189条, 保留[189,589)
       * 连续重复 8 次，末索引始终停在 588，一条都没真删掉。
       * 每一次重试都会连带触发 UI 移除渲染行 → 重新布局 → 高度补偿，
       * 这就是用户看到的"消息区不停跳动闪屏"。
       *
       * 记忆"已卡住"状态：只要回收没有进展，本会话就不再重试，
       * 等消息窗口因新消息/上翻加载自然变化后再由 rowsAtLastCheck_ 解除。
       */
      stuckWindowRows_ = rows;
      rowsAtLastCheck_ = rows;
      lastEvictAtMs_ = nowMs;
      qWarning().nospace() << "[PagedLog] 窗口超限但无法回收(疑似存在传输中文件)，本会话停止重试";
      return;
  }

  // 本轮有进展：解除"卡住"标记
  stuckWindowRows_ = 0;
}