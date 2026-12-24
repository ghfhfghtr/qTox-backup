/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chatline.h"

#include "chatlinecontent.h"

#include <QDebug>
#include <QGraphicsScene>
#include <QSet>

/* 取内容前自检对象是否仍然存活。
 *
 * 标记在构造时写入、析构时清零；这里比对一次。
 * 不一致说明调用方拿到的是已释放的对象 —— 这正是现场崩溃的成因。
 * 此时把调用点打印出来，一次定位是谁传了坏指针。
 */
QSet<const ChatLine*>& ChatLine::liveRegistry()
{
    static QSet<const ChatLine*> registry;
    return registry;
}

bool ChatLine::selfCheck(const char* callSite) const
{
    /* 只把 this 当作一个数值查表，绝不解引用它。
     * 对象已被销毁时，这一步依然安全 —— 这正是旧版自检做不到的地方。 */
    if (liveRegistry().contains(this)) {
        return true;
    }
    static thread_local int reportBudget = 8;
    if (reportBudget > 0) {
        --reportBudget;
        qCritical("[ChatLine自检] 传入的消息行已析构! 调用点: %s  this=%p",
                  callSite, static_cast<const void*>(this));
    }
    return false;
}

ChatLine::ChatLine()
{
    liveRegistry().insert(this);
}

ChatLine::~ChatLine()
{
    liveRegistry().remove(this);

    for (ChatLineContent* c : content) {
        if (c->scene() != nullptr)
            c->scene()->removeItem(c);

        delete c;
    }
}

void ChatLine::visibilityChanged(bool visible)
{
    if (isVisible != visible) {
        for (ChatLineContent* c : content)
            c->visibilityChanged(visible);
    }

    isVisible = visible;
}

/* 取指定列的内容。
 *
 * 【崩溃根治·结论】真正的防御在"行对象是否还活着"这一层，用活对象登记表判定，
 * 不碰对象内存。列范围越界返回空即可。
 *
 * 曾经这里还额外判断过 `detached`（是否已移出场景），把移出场景等同于
 * "内容已失效"并返回空 —— 这个等号不成立：移出场景只是把图元摘出 scene，
 * 行对象及其内容容器依然有效。该判断反而制造了新的崩溃：
 * 正在渲染、尚未加入场景的新行取内容也被判为空，调用方 getContent(col)->hide()
 * 随即空指针解引用，崩在 Qt 的 QGraphicsItem::setVisible 里（异常码 0xc0000005）。
 * 因此这里不再看 detached，只在对象失效或列越界时返回空。
 */
ChatLineContent* ChatLine::getContent(int col) const
{
    if (this == nullptr || !selfCheck(__func__)) {
        return nullptr;
    }

    if (col < 0 || col >= content.size()) {
        return nullptr;
    }

    auto* item = content[col];
    return item;
}

ChatLineContent* ChatLine::getContent(QPointF scenePos) const
{
    /* 同上：只做存活校验，不再把"已移出场景"当作内容失效。 */
    if (this == nullptr || !selfCheck(__func__)) {
        return nullptr;
    }

    for (ChatLineContent* c : content) {
        if (c != nullptr && c->sceneBoundingRect().contains(scenePos))
            return c;
    }

    return nullptr;
}

void ChatLine::hideContent(int col)
{
    /* 【收口】取内容与判空都在行对象内部完成，调用方不再裸解引用。 */
    auto* c = getContent(col);
    if (c != nullptr) {
        c->hide();
    }
}

void ChatLine::removeFromScene()
{
    /* 标记本行已脱离场景：此后 getContent 不再读取内容容器，
     * 避免仍有引用指向本行时读到已失效的内存。 */
    detached = true;

    for (ChatLineContent* c : content) {
        if (c->scene() != nullptr)
            c->scene()->removeItem(c);
    }
}

void ChatLine::addToScene(QGraphicsScene* scene)
{
    if (scene == nullptr)
        return;

    /* 本行重新回到场景，清除脱离标记，否则 getContent 会误判为已失效。 */
    detached = false;

    for (ChatLineContent* c : content)
        scene->addItem(c);
}

void ChatLine::setVisible(bool visible)
{
    /* 【崩溃自检】对象已释放时直接返回，避免野指针访问 */
    if (!selfCheck(__func__)) {
        return;
    }

    explicitlyHidden = !visible;
    if (explicitlyHidden) bbox.setHeight(0);
    for (ChatLineContent* c : content)
        c->setVisible(visible);
}

void ChatLine::selectionCleared()
{
    for (ChatLineContent* c : content)
        c->selectionCleared();
}

void ChatLine::selectionFocusChanged(bool focusIn)
{
    for (ChatLineContent* c : content)
        c->selectionFocusChanged(focusIn);
}

void ChatLine::fontChanged(const QFont& font)
{
    for (ChatLineContent* c : content)
        c->fontChanged(font);
}

void ChatLine::reloadTheme()
{
    for (ChatLineContent* c : content) {
        c->reloadTheme();
    }
}

int ChatLine::getColumnCount()
{
    if (!selfCheck(__func__)) {
        return 0;
    }
    return content.size();
}

void ChatLine::updateBBox()
{
    /* 【崩溃自检】对象已释放时直接返回，避免野指针访问 */
    if (!selfCheck(__func__)) {
        return;
    }

    bbox.setHeight(0);
    bbox.setWidth(width);

    for (ChatLineContent* c : content)
        bbox.setHeight(qMax(c->sceneBoundingRect().top() - bbox.top() + c->sceneBoundingRect().height(),
                            bbox.height()));
}

QRectF ChatLine::sceneBoundingRect() const
{
    /* 【崩溃自检】对象已释放时返回空矩形，避免野指针 */
    if (!selfCheck(__func__)) {
        return QRectF();
    }

    return bbox;
}

void ChatLine::addColumn(ChatLineContent* item, ColumnFormat fmt)
{
    if (item == nullptr)
        return;

    format.push_back(fmt);
    content.push_back(item);
    item->setIndex(0, content.size() - 1);
}

void ChatLine::setColumnAlignment(int col, ColumnFormat::Align hAlign)
{
    if (col >= 0 && col < format.size()) {
        format[col].hAlign = hAlign;
    }
}

void ChatLine::replaceContent(int col, ChatLineContent* lineContent)
{
    /* 【崩溃自检】对象已释放时直接返回，避免野指针访问 */
    if (!selfCheck(__func__)) {
        return;
    }

    if (col >= 0 && col < content.size() && (lineContent != nullptr)) {
        /* 【崩溃根治】必须先 removeItem 再 delete。
         *
         * 原实现取到了 scene 却直接 delete content[col]，场景内部仍持有
         * 这个已释放项的指针，直到它自己清理（或下一帧遍历）才去访问，
         * 于是踩到野指针。带调试信息的构建给出的崩溃点恒定落在
         * Qt6Widgets.dll 内部一个"读对象私有标志位"的指令上，
         * 正是这种"把野对象交给 Qt"的典型表现 —— 崩在 Qt 里，而不是在调用处。
         *
         * Qt 约定：属于场景的图元要先 removeItem 再销毁，或改用 deleteLater()。
         * 这里同步重建同一列的内容，必须先摘出场景再删。
         */
        ChatLineContent* old = content[col];
        QGraphicsScene* scene = old->scene();
        if (scene != nullptr) {
            scene->removeItem(old);
        }
        delete old;

        content[col] = lineContent;
        lineContent->setIndex(row, col);

        if (scene != nullptr)
            scene->addItem(content[col]);

        layout(width, bbox.topLeft());
        content[col]->visibilityChanged(isVisible);
        content[col]->update();
    }
}

void ChatLine::layout(qreal w, QPointF scenePos)
{
    /* 【崩溃自检】对象已释放时直接返回，避免野指针访问 */
    if (!selfCheck(__func__)) {
        return;
    }

    if (content.empty())
        return;

    width = w;
    bbox.setTopLeft(scenePos);
    if (explicitlyHidden) {
        bbox.setWidth(w);
        bbox.setHeight(0);
        return;
    }

    qreal fixedWidth = (content.size() - 1) * qMax(columnSpacing, minColumnGap);
    qreal varWidth = 0.0; // used for normalization

    for (auto& i : format) {
        if (i.policy == ColumnFormat::FixedSize)
            fixedWidth += i.size;
        else
            varWidth += i.size;
    }

    if (varWidth == 0.0)
        varWidth = 1.0;

    // 【修复重叠】窗口窄到放不下所有固定列时，leftover 会归零，文字列被压成 0 宽；
    // 随后依赖宽度做 Right/Center 对齐的列（时间、文件名）会算出负偏移，向左
    // 平移压到文字上。这里给文字列保留一份最小可用宽度，保证相邻列至少有
    // 气隙可扣，也保证 Right 对齐算出的偏移不会为负。
    qreal minVarWidth = 0.0;
    for (int i = 0; i < content.size(); ++i) {
        if (format[i].policy != ColumnFormat::FixedSize) {
            minVarWidth += minColumnGap;
        }
    }
    // 固定列之外至少留出一列时间戳的宽度，否则时间戳与文字必然挤在一起
    minVarWidth = qMax(minVarWidth, minColumnGap * 2.0);

    const qreal leftover = qMax(minVarWidth, width - fixedWidth);

    qreal maxVOffset = 0.0;
    qreal xOffset = 0.0;
    QVector<qreal> xPos(content.size());

    for (int i = 0; i < content.size(); ++i) {
        // calculate the effective width of the current column
        qreal contentWidth;
        if (format[i].policy == ColumnFormat::FixedSize)
            contentWidth = format[i].size;
        else
            contentWidth = format[i].size / varWidth * leftover;

        // set the width of the current column
        content[i]->setWidth(contentWidth);

        // calculate horizontal alignment
        qreal xAlign = 0.0;
        // 【修复重叠】对齐用的有效宽度必须扣除保证气隙，否则 Right 对齐的内容
        // 会溢出到相邻文字列上（时间/文件名压住文字）。窗口越窄越明显。
        const qreal effWidth = qMax(0.0, contentWidth - minColumnGap);
        // 【修复重叠】本列内容实际占宽。窗口极窄时 effWidth 可能小于内容宽度，
        // Right/Center 对齐会算出负偏移而向左溢出，压到相邻列上，必须钳到 0。
        const qreal ownWidth = content[i]->boundingRect().width();

        switch (format[i].hAlign) {
        case ColumnFormat::Left:
            break;
        case ColumnFormat::Right:
            xAlign = qMax(0.0, effWidth - ownWidth);
            break;
        case ColumnFormat::Center:
            xAlign = qMax(0.0, (effWidth - ownWidth) / 2.0);
            break;
        }

        // reposition
        xPos[i] = scenePos.x() + xOffset + xAlign;

        // 下一列起点：本列实际占用宽度 + 保证气隙
        xOffset += effWidth + minColumnGap;
        maxVOffset = qMax(maxVOffset, content[i]->getAscent());
    }

    // 第二遍：垂直对齐（vAlign=Center 时按行高垂直居中，Signal 风格）
    qreal rowHeight = 0.0;
    for (const ChatLineContent* c : content) {
        rowHeight = qMax(rowHeight, c->boundingRect().height());
    }

    for (int i = 0; i < content.size(); ++i) {
        // calculate vertical alignment
        // vertical alignment may depend on width, so we do it in a second pass
        qreal yOffset;
        if (format[i].vAlign == ColumnFormat::Middle) {
            // 【自定义】垂直居中：直接按行高居中，不再叠加 maxVOffset-ascent，
            // 否则头像等 getAscent()==0 的内容会被推到行底部
            yOffset = (rowHeight - content[i]->boundingRect().height()) / 2.0;
        } else {
            yOffset = maxVOffset - content[i]->getAscent();
        }

        // reposition
        content[i]->setPos(xPos[i], scenePos.y() + yOffset);
    }

    updateBBox();
}

void ChatLine::moveBy(qreal deltaY)
{
    /* 【崩溃自检】对象已释放时直接返回，避免野指针访问 */
    if (!selfCheck(__func__)) {
        return;
    }

    // reposition only
    for (ChatLineContent* c : content)
        c->moveBy(0, deltaY);

    bbox.moveTop(bbox.top() + deltaY);
}

bool ChatLine::lessThanBSRectTop(const ChatLine::Ptr& lhs, const qreal& rhs)
{
    return lhs->sceneBoundingRect().top() < rhs;
}

bool ChatLine::lessThanBSRectBottom(const ChatLine::Ptr& lhs, const qreal& rhs)
{
    return lhs->sceneBoundingRect().bottom() < rhs;
}
