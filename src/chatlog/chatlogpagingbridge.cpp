/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 *
 * ============================================================================
 * 组件：ChatLogPagingBridge —— 消息区分页加载与 ChatWidget 的桥接层
 * 职责边界见同名头文件顶部说明。
 * ========================================================================== */

#include "chatlogpagingbridge.h"

#include "chatwidget.h"
#include "pagedhistoryloader.h"

#include <QDebug>
#include <QMetaObject>
#include <QScrollBar>

namespace {
/* 与 ChatWidget 的排版状态相关的判断集中在这里，便于调整策略 */
bool layoutBusy(ChatWidget *w)
{
    return w->hasPendingRender() || w->workerTimerBusy() || w->renderSliceBusy();
}
} // namespace

bool ChatLogPagingBridge::hasMoreOlder() const
{
    return loader_ != nullptr && loader_->hasMoreOlder();
}

size_t ChatLogPagingBridge::pageSize() const
{
    return loader_ != nullptr ? loader_->config().pageSize : 0;
}

ChatLogPagingBridge::ChatLogPagingBridge(ChatWidget *chatWidget, PagedHistoryLoader *loader,
                                         QObject *parent)
    : QObject(parent)
    , chatWidget_(chatWidget)
    , loader_(loader)
{
    if (loader_ != nullptr) {
        connect(loader_, &PagedHistoryLoader::windowEvicted, this,
                &ChatLogPagingBridge::onWindowEvicted);
    }
}

/**
 * @brief 向上滚动后检查并装回更早一批历史
 *
 * 何时不做任何事（本方法最重要的三条早退）：
 *  1. 未启用分页 —— 纯内存会话（无历史库）保持旧的全量行为；
 *  2. 排版/渲染进行中 —— 此时 storage 处于中间态，插入新行会让布局基准失效，
 *     正是消息区黑屏忽闪的高发场景。改为记下请求，等 onRenderIdle() 再补。
 *  3. 距顶还不够近 或 已无更早历史 —— 正常聊天时保持零开销。
 */
void ChatLogPagingBridge::onScrolled(const PagingWindowState &state)
{
    if (loader_ == nullptr) {
        return;
    }

    if (layoutBusy(chatWidget_)) {
        pendingLoadOlder_ = true;
        return;
    }

    const int distanceFromTop = static_cast<int>(qMax<qreal>(state.distanceFromTop, 0.0));
    if (!loader_->shouldLoadOlder(distanceFromTop)) {
        return;
    }

    const size_t loaded = chatWidget_->log().loadOlderMessages(loader_->config().pageSize);
    if (loaded == 0) {
        return;
    }

    /* 记下滚动条相对位置：装回的历史会让场景变长、range 变化，
     * 直接 setValue(max) 会把用户的视口推走（看着像"自己往上跑"）。 */
    QScrollBar *bar = chatWidget_->verticalScrollBar();
    const int barValue = bar->value();
    const int barMax = bar->maximum();

    /* 让新装回的行进入渲染窗口 */
    chatWidget_->renderMessages(state.firstIdx, state.nextIdx);

    /* range 已变，保持当前视口距原内容的精确像素偏移不变（避免按比例换算导致猛跳） */
    const int newMax = bar->maximum();
    const int delta = newMax - barMax;
    if (delta > 0) {
        bar->setValue(barValue + delta);
    }

    onLoaded(loaded);
}

void ChatLogPagingBridge::onLoaded(size_t loadedCount)
{
    if (loader_ == nullptr) {
        return;
    }
    loader_->onLoaded(loadedCount);
}

/**
 * @brief 装回一批更早历史，并把新行纳入渲染窗口
 * @param rows 要装回的条数
 * @return 实际装回条数
 * @note 供引用跳转这类「不经由滚动」的路径使用。
 */
size_t ChatLogPagingBridge::loadOlderAndRender(size_t rows)
{
    if (loader_ == nullptr || rows == 0) {
        return 0;
    }
    const size_t loaded = chatWidget_->log().loadOlderMessages(rows);
    if (loaded > 0) {
        chatWidget_->renderMessages(chatWidget_->log().getFirstIdx(),
                                    chatWidget_->log().getNextIdx());
        onLoaded(loaded);
    }
    return loaded;
}

/**
 * @brief 渲染彻底收尾后的分页维护
 *
 * 由 ChatWidget::onRenderFinished() 调用。两件事：
 *   1. 补执行之前因排版忙碌而推迟的加载请求；
 *   2. 若窗口已超上限，触发一次回收。
 *
 * 为什么必须等"彻底收尾"：排版进行中增删行会让布局基准失效，
 * 直接后果就是黑屏 + 跳屏。
 */
void ChatLogPagingBridge::onRenderIdle()
{
    if (loader_ == nullptr) {
        return;
    }

    if (pendingLoadOlder_) {
        pendingLoadOlder_ = false;
        PagingWindowState state;
        state.firstIdx = chatWidget_->log().getFirstIdx();
        state.nextIdx = chatWidget_->log().getNextIdx();
        state.distanceFromTop = chatWidget_->distanceFromTop();
        onScrolled(state);
        return;
    }

    if (loader_->windowExceedsLimit()) {
        loader_->enforceWindowLimit();
    }
}

/**
 * @brief 请求一次排队执行的分页维护
 *
 * 推到下一轮事件循环执行：即使调用方此刻正在渲染回调内部，
 * 也能等到渲染队列排空再动手。
 */
void ChatLogPagingBridge::requestMaintenance()
{
    if (loader_ == nullptr || maintenanceScheduled_) {
        return;
    }
    maintenanceScheduled_ = true;
    QMetaObject::invokeMethod(
        this, [this] {
            maintenanceScheduled_ = false;
            onRenderIdle();
        },
        Qt::QueuedConnection);
}

/**
 * @brief 收到窗口回收信号，清理对应渲染行
 *
 * 顺序很重要：收到信号时 SessionChatLog 里的 ChatLogItem 已被 erase，
 * 但渲染行还在。必须先把行摘掉再重排，否则重排会读到已销毁的 item
 * （访问违规 0xC0000005）。
 *
 * @note 不能直接调 ChatWidget::removeLines()：它开头对"目标不在渲染窗口内"
 *       会直接返回，而被回收的行恰恰常是用户还没滚到、尚未渲染的那些。
 *       那样会让残留的 ChatLine 指向已回收的 idx，后续重排读到野指针。
 */
void ChatLogPagingBridge::onWindowEvicted(ChatLogIdx firstEvictedIdx, size_t count)
{
    if (count == 0) {
        return;
    }
    const ChatLogIdx evictEnd(static_cast<size_t>(firstEvictedIdx.get() + count));
    qDebug().nospace() << "[ChatFlicker] 窗口回收: 移除渲染行 ["
                       << firstEvictedIdx.get() << "," << evictEnd.get() << ")";
    chatWidget_->dropEvictedRenderedLines(firstEvictedIdx, evictEnd);
}