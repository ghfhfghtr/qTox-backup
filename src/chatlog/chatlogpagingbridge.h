/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 *
 * ============================================================================
 * 组件：ChatLogPagingBridge —— 消息区分页加载与 ChatWidget 的桥接层
 *
 * 存在的理由（为什么不让 ChatWidget 直接管这些）：
 * ChatWidget 有 3900+ 行，里面已有渲染、排版、选择、搜索、贴底等一大堆关注点。
 * 分页加载的「何时触发 / 何时回收 / 收到回收信号后怎么清渲染行」是一组
 * 独立的策略性逻辑，塞进去会让该文件继续膨胀且难以单独阅读。
 * 本组件把「策略触发」与「渲染层动作」之间的桥接集中到一处：
 *
 *   ChatWidget            本组件                    PagedHistoryLoader
 *   ──────────            ──────────                ──────────────────
 *   scrollContentsBy  ─▶  onScrolled()          ─▶  shouldLoadOlder()
 *                          │                           loadOlder()
 *                          ▼                              │
 *   renderMessages  ◀──  renderLoadedRange()  ◀────────────┘
 *                          │
 *                          ▼
 *                     onLoaded() ──────────────▶  onLoaded() ─▶ enforceWindowLimit()
 *                                                                │
 *                          ◀──────── onWindowEvicted(idx, n) ────┘
 *                          │
 *                          ▼
 *                     dropRenderedLines() ─▶ ChatWidget::removeLines()
 *
 * 职责边界（改代码时请守住）：
 *   · 决定「何时加载 / 何时回收」—— 但阈值本身属于 PagedHistoryLoader；
 *   · 把策略事件翻译成 ChatWidget 的渲染动作（渲染范围、清行、重排）；
 *   · 绝不做排版计算，绝不直接碰 QGraphicsScene；
 *   · 不访问 SQLite —— 取数一律经 IChatLog::loadOlderMessages()。
 *
 * 线程约束：与 ChatWidget 同线程（Qt 主线程）。
 * ========================================================================== */

#pragma once

#include "src/model/ichatlog.h"

#include <QObject>

class ChatWidget;
class PagedHistoryLoader;

/* 注：PagedHistoryLoader 只在 .cpp 里使用，本头文件仅前向声明即可，
 * 避免把策略组件的实现细节泄进所有包含者。 */

/// 分页桥接所需的窗口参数（避免桥接层直接读 ChatWidget 私有成员）
struct PagingWindowState
{
    /// 当前内存窗口起点
    ChatLogIdx firstIdx;
    /// 当前内存窗口终点（下一条新消息的 idx）
    ChatLogIdx nextIdx;
    /// 视口左上角在场景坐标里的 y（距顶像素）
    qreal distanceFromTop;
};

class ChatLogPagingBridge : public QObject
{
    Q_OBJECT
public:
    ChatLogPagingBridge(ChatWidget *chatWidget, PagedHistoryLoader *loader, QObject *parent = nullptr);

    /// 向上滚动后调用：判断是否该装回更早一批，是则取数并让 ChatWidget 渲染
    void onScrolled(const PagingWindowState &state);

    /// 取数并渲染完成后调用：转交 loader 做窗口上限检查
    void onLoaded(size_t loadedCount);

    /// 渲染彻底收尾后调用：处理挂起的加载请求 + 超限回收
    void onRenderIdle();

    /// 请求一次排队执行的分页维护（供不经由滚动的路径使用，如引用跳转）
    void requestMaintenance();

    /// 是否已启用分页
    bool isEnabled() const { return loader_ != nullptr; }

    /// 是否还有更早的历史可装回
    bool hasMoreOlder() const;

    /// 单次装回的条数
    size_t pageSize() const;

    /// 装回历史并把新行纳入渲染窗口（引用跳转等非滚动路径使用）
    size_t loadOlderAndRender(size_t rows);

private:
    /// 真正执行维护（可能因渲染未收尾而推迟）
    void runMaintenance();
    /// 从 loader 接到窗口回收信号后清理渲染行
    void onWindowEvicted(ChatLogIdx firstEvictedIdx, size_t count);

    ChatWidget *chatWidget_;
    PagedHistoryLoader *loader_;
    /// 渲染/排版期间推迟的加载请求
    bool pendingLoadOlder_ = false;
    /// 防止重复排队维护
    bool maintenanceScheduled_ = false;
};