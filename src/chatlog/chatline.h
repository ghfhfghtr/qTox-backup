/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QPointF>
#include <QRectF>
#include <QVector>

#include <memory>

class ChatWidget;
class ChatLineContent;
class QGraphicsScene;
class QStyleOptionGraphicsItem;
class QFont;

struct ColumnFormat
{
    enum Policy
    {
        FixedSize,
        VariableSize,
    };

    enum Align
    {
        Left,
        Center,
        Right,
    };

    enum VAlign
    {
        Top,
        Middle,
    };

    ColumnFormat() = default;
    ColumnFormat(qreal s, Policy p, Align hAlign_ = Left, VAlign vAlign_ = Top)
        : size(s)
        , policy(p)
        , hAlign(hAlign_)
        , vAlign(vAlign_)
    {
    }

    qreal size = 1.0;
    Policy policy = VariableSize;
    Align hAlign = Left;
    VAlign vAlign = Top;
};

using ColumnFormats = QVector<ColumnFormat>;

class ChatLine
{
public:
    using Ptr = std::shared_ptr<ChatLine>;

    ChatLine();
    virtual ~ChatLine();

    QRectF sceneBoundingRect() const;

    void replaceContent(int col, ChatLineContent* lineContent);
    void layout(qreal width, QPointF scenePos);
    void moveBy(qreal deltaY);
    void removeFromScene();
    void addToScene(QGraphicsScene* scene);
    void setVisible(bool visible);
    bool isExplicitlyHidden() const { return explicitlyHidden; }
    void selectionCleared();
    void selectionFocusChanged(bool focusIn);
    void fontChanged(const QFont& font);
    void reloadTheme();

    int getColumnCount();

    void setColumnAlignment(int col, ColumnFormat::Align hAlign);

    ChatLineContent* getContent(int col) const;
    ChatLineContent* getContent(QPointF scenePos) const;

    /* 隐藏指定列的内容，取不到就什么都不做。
     *
     * 【收口】调用方原来直接 getContent(col)->hide()，一旦取不到（列为空、
     * 行的对象已失效）就是对空指针调用虚函数，崩在 Qt 里。取内容的判空
     * 统一放在行对象自己身上，调用方只表达意图，不重复判空。 */
    void hideContent(int col);

    bool isOverSelection(QPointF scenePos);

    // comparators
    static bool lessThanBSRectTop(const ChatLine::Ptr& lhs, const qreal& rhs);
    static bool lessThanBSRectBottom(const ChatLine::Ptr& lhs, const qreal& rhs);

protected:
    friend class ChatWidget;

    QPointF mapToContent(ChatLineContent* c, QPointF pos);

    void addColumn(ChatLineContent* item, ColumnFormat fmt);
    void updateBBox();
    void visibilityChanged(bool visible);

private:
    int row = -1;
    /* 【诊断】是否已被移出场景。
     *
     * 仅供诊断参考：清空消息时会把行移出场景，此标记用于区分"在场景上/已移走"。
     *
     * 【重要更正】它**不再参与取内容的有效性判断**。此前把它当作"内容已失效"
     * 的依据，导致尚未加入场景、正在渲染中的新行取内容也返回空，
     * 调用方 getContent(col)->hide() 随即空指针解引用崩溃。
     * 实际上移出场景只是把图元摘出 scene，行对象的内容容器依然有效，
     * 唯一需要防御的是"行对象本身已被销毁"——那由下面的活对象登记表负责。 */
    bool detached = false;

    /* 【崩溃自检】活对象登记表。
     *
     * 现场：崩溃点始终在 ChatLine::getContent 入口 +4，出错指令是
     *   mov 0x10(%rcx),%r8d   —— 读对象成员 selfCheckTag 时崩溃。
     * 说明 %rcx（this）指向的内存已被系统收回，读它本身就是野访问。
     *
     * 上一版用"成员里存标记、析构时清零"的自检**注定无效**：
     * 判断标记是否被清零，必须先读那个成员，而读被释放的对象正是崩溃本身。
     * 所以 [ChatLine自检] 一行日志都没有 —— 不是没触发，是触发即崩溃。
     *
     * 改为进程级登记表：构造时登记地址，析构时注销。
     * 自检只拿 this 的**数值**去查表，**完全不碰 this 指向的内存**，
     * 因此对象已释放也能安全判定，并把调用点打进日志定位真凶。 */
    static QSet<const ChatLine*>& liveRegistry();

    /* 取内容前的自检：地址不在登记表里说明对象已被销毁，返回 false 并记录调用点 */
    bool selfCheck(const char* callSite) const;

    QVector<ChatLineContent*> content;
    QVector<ColumnFormat> format;
    qreal width = 100.0;
    // 【修复重叠】气泡模式下 FixedSize 列（时间/文件名）用 Right 对齐，
    // 其 xPos 按 contentWidth 推算，但实际绘制宽度是 boundingRect().width()。
    // 两者不等时内容会溢出到 VariableSize 的文字列上；窗口越窄文字列越窄，
    // 溢出越明显 —— 表现为"时间和文字贴太近甚至叠在一起"。
    // 这里保证相邻列之间至少留出 gap 列宽的空隙，且不侵占可见绘制宽度。
    qreal columnSpacing = 2.0;
    // 【修复重叠】Right/Left 对齐时内容不占满列宽，多出来的空隙需要显式补偿，
    // 否则时间列会被文字列盖住。设为可见的最小气隙。
    qreal minColumnGap = 8.0;
    QRectF bbox;
    bool isVisible = false;
    bool explicitlyHidden = false;
};
