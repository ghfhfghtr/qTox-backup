/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 *
 * ============================================================================
 * 组件：PagedHistoryLoader —— 聊天历史分页加载的策略中枢
 *
 * 职责（且仅负责这些）：
 *   1. 决定「当前内存窗口该保留多少条」—— 上限与下限策略；
 *   2. 决定「什么时候该加载更早一批」—— 供 UI 在接近顶部时查询；
 *   3. 执行 LRU 回收 —— 调用 IChatLog::evictBefore() 把窗口外的消息还给数据库；
 *   4. 发出「还需要加载更早历史」的信号，供 UI 决定是否触发。
 *
 * 明确不做的事（边界很重要，改动时请守住）：
 *   · 不碰 QGraphicsScene、不碰 ChatLine、不做任何排版计算；
 *   · 不直接访问 SQLite —— 取数一律通过 ChatHistory 暴露的接口；
 *   · 不决定「加载多少条」以外的任何 UI 行为（滚动位置、动画等）。
 *
 * 与 Signal 的对应关系：
 *   Signal 的滚动分页由 UI 直接驱动；这里多一层策略对象，是为了让
 *   「窗口大小 / 触发阈值」这些魔数集中在一处，便于调参和单元测试。
 *
 * 线程约束：与 UI 同线程使用（Qt 主线程），不做线程保护。
 * ========================================================================== */

#pragma once

#include "src/model/ichatlog.h"

#include <QObject>

class QTimer;

/**
 * @brief 历史消息分页加载策略
 *
 * 使用方式：
 *   1. 会话建立时 attach()，加载器记录初始已加载数量；
 *   2. UI 在 scrollContentsBy 里调 shouldLoadOlder() 判断是否该拉更早一批；
 *   3. UI 拿到 requestLoadOlder() 信号后自己去 ChatHistory 取数并插入；
 *   4. 插入完成后调 onLoaded()，加载器据此调整窗口并决定是否回收。
 *
 * 取数与渲染都由 UI 侧驱动，本类只做策略决策与回收执行 —— 这样即使 UI
 * 出问题，也不会出现"数据被清掉但没重新加载"的静默消息丢失。
 */
class PagedHistoryLoader : public QObject
{
    Q_OBJECT
public:
    /**
     * @brief 分页参数
     * @note 默认值按桌面端常见会话规模选取：一屏约 10-15 条消息。
     */
    struct Config
    {
        /* 【根治·2026-10-10】原来的 max=500 / min=300 / 滞回=100 组合有致命缺陷：
         *
         * 回收目标 = max(minWindowRows, maxWindowRows - kHysteresisRows)
         *          = max(300, 500 - 100) = 400
         * 而触发线是 500 —— 中间只有 100 条的缓冲。
         *
         * 群聊刷屏时新消息持续涌入，回收速度追不上涌入速度：
         * 日志实测条数 603→604→605→… 每过约 3 秒就又越过 500 触发一次回收，
         * **每次回收都要移除 240 条渲染行 + 整场重排**，用户看到的就是
         * 消息区持续闪跳跳动，且永远停不下来。
         *
         * 现在改为"一次回收到位"的大缓冲策略：
         *   上限 3000（远大于单屏可见的十几条，用户根本感知不到上限）
         *   下限 2000 / 滞回 500 → 回收目标 2500，缓冲有 500 条
         * 即使刷屏极快，也不会几秒就触发一次回收。
         */
        /// 窗口内消息条数上限，超过则从最旧开始回收
        size_t maxWindowRows = 3000;
        /// 窗口内消息条数下限，低于此值不回收（避免频繁抖动）
        size_t minWindowRows = 2000;
        /// 向上滚动到距顶部这么多像素以内时触发加载更早一批（提前预加载，避免撞顶等待）
        int loadTriggerPixels = 1200;
        /// 单次加载多少条（小步分批，避免单次大批量同步渲染卡顿或猛然弹出）
        size_t pageSize = 30;

        /// 校验：min <= max，否则回收逻辑会失效
        bool isValid() const { return minWindowRows <= maxWindowRows && pageSize > 0; }
    };

    explicit PagedHistoryLoader(const Config &cfg, QObject *parent = nullptr);

    /**
     * @brief 绑定到某个会话的日志
     * @param log 会话日志（ChatHistory 或 SessionChatLog 均可）
     * @note 会话切换时必须重新 attach，会重置内部计数
     */
    void attach(IChatLog *log);

    /// 解除绑定（如会话销毁）
    void detach();

    /// 当前配置（可在运行时调整，adjust 后立即生效）
    void setConfig(const Config &cfg) { config_ = cfg; }
    const Config &config() const { return config_; }

    /// 当前窗口内消息数（idx 区间长度）
    size_t windowRows() const;

    /**
     * @brief 是否应该加载更早一批
     * @param distanceFromTop 滚动条距顶部的像素距离
     * @note UI 在 scrollContentsBy 中调用
     */
    bool shouldLoadOlder(int distanceFromTop) const;

    /// 是否还有更早的历史可以加载（最旧一条 idx 已经到达 0）
    bool hasMoreOlder() const;

    /**
     * @brief 通知加载器「已经又加载了一批」
     * @param loadedCount 本次实际加载的条数
     * @post 若窗口超上限，会触发一次回收并发出 itemsEvicted 转发信号
     */
    void onLoaded(size_t loadedCount);

/**
 * @brief 手动触发一次回收检查
 * @post 窗口超上限时回收，并向 UI 转发 chatLog 的 itemsEvicted 信号
 */
void enforceWindowLimit();

/**
 * @brief 供 UI 与测试主动询问「当前窗口是否已超限」
 * @note 窗口大小可以在 ChatWidget 之外被改动（例如引用跳转时逐页装回），
 *       那些路径不会经过 onLoaded()，需要调用方自行检查一次。
 */
bool windowExceedsLimit() const;

signals:
    /**
     * @brief 请求 UI 去加载更早一批历史
     * @note UI 应据此调用 ChatHistory 的取数接口，插入完成后回调 onLoaded()
     */
    void requestLoadOlder(size_t pageSize);

    /**
     * @brief 窗口回收完成，UI 应移除对应渲染行
     * @param firstEvictedIdx 第一个被回收的 idx
     * @param count 回收条数
     */
    void windowEvicted(ChatLogIdx firstEvictedIdx, size_t count);

private:
    Config config_;
    IChatLog *log_ = nullptr;

    /// 上一次 onLoaded/onMore 之后窗口的条数基线，用于增量计算
    size_t rowsAtLastCheck_ = 0;

    /// 【防死循环】因"回收请求无进展"（evictBefore 返回 0，通常是窗口里存在
    /// 传输中文件或待发送消息，被 evictBefore 主动跳过）而停手时的窗口规模。
    /// 非 0 且当前窗口规模与它相同，就说明情况没变，不再重复重试。
    /// 否则同一请求会被无限重试，每轮都触发 UI 移除渲染行 + 重新布局，
    /// 用户看到的就是消息区不停跳动闪屏。窗口规模变化时自动解除。
    size_t stuckWindowRows_ = 0;

    /// 【根治】上一次成功回收的时刻，用于给回收操作加节流。
    /// 回收是重操作（移除大量渲染行 + 整场重排），不能因窗口刚过线就连续触发。
    qint64 lastEvictAtMs_ = 0;
};