/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "text.h"

#include "threedotsbutton.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QFontMetrics>
#include <QGraphicsSceneMouseEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QTextBlock>
#include <QTextFragment>
#include <QTimer>

#include "../documentcache.h"
#include "../chatwidget.h"
#include <utility>

// Signal 风格紧凑气泡
static constexpr qreal BUBBLE_RADIUS = 12.0;
static constexpr qreal BUBBLE_PAD_H = 8.0;
static constexpr qreal BUBBLE_PAD_V = 4.0;
// 气泡内时间与正文之间的横向间距。
// Signal 的 MessageTextMetadataSpacer 用 10，这里按"有一点点空隙但仍紧凑"取 12。
static constexpr qreal TIME_GAP = 12.0;
// 【自定义】气泡内顶部名字标签字号（正文的缩放比例）
static constexpr qreal TOP_LABEL_SCALE = 0.75;

// 【自定义】气泡内顶部名字标签字体：小号加粗
static QFont topLabelFont(const QFont& def)
{
    QFont f = def;
    f.setBold(true);
    if (def.pixelSize() > 0) {
        f.setPixelSize(qMax(9, qRound(def.pixelSize() * TOP_LABEL_SCALE)));
    } else {
        f.setPointSizeF(qMax(7.0, def.pointSizeF() * TOP_LABEL_SCALE));
    }
    return f;
}

// 【自定义】气泡内右下角发送时间字体：微软雅黑、小号加粗（Signal 风格比正文小一截，
// 不再跟随正文细体导致看起来又细又淡；非 Windows 系统无该字体时 Qt 自动回退）
static QFont bubbleTimeFont(const QFont& def)
{
    QFont f = def;
    f.setFamily(QStringLiteral("Microsoft YaHei"));
    f.setBold(true);
    if (def.pixelSize() > 0) {
        f.setPixelSize(qMax(9, qRound(def.pixelSize() * TOP_LABEL_SCALE)));
    } else {
        f.setPointSizeF(qMax(7.0, def.pointSizeF() * TOP_LABEL_SCALE));
    }
    return f;
}

Text::Text(DocumentCache& documentCache_, Settings& settings_, Style& style_, const QColor& custom,
           const QString& txt, const QFont& font, bool enableElide, QString rawText_,
           const TextType& type)
    : rawText(std::move(rawText_))
    , elide(enableElide)
    , defFont(font)
    , textType(type)
    , customColor(custom)
    , documentCache(documentCache_)
    , settings{settings_}
    , defStyleSheet(style_.getStylesheet(QStringLiteral("chatArea/innerStyle.qss"), settings_, font))
    , style{style_}
{
    color = textColor();
    setText(txt);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
}

Text::Text(DocumentCache& documentCache_, Settings& settings_, Style& style_, const QString& txt,
           const QFont& font, bool enableElide, const QString& rawText_, const TextType& type)
    : Text(documentCache_, settings_, style_, style_.getColor(Style::ColorPalette::MainText), txt,
           font, enableElide, rawText_, type)
{
}

Text::~Text()
{
    delete flashHighlightTimer;
    if (doc != nullptr)
        documentCache.push(doc);
}

void Text::setFitContentWidth(bool fit)
{
    if (fitContentWidth == fit) {
        return;
    }
    fitContentWidth = fit;
    dirty = true;
    regenerate();
    update();
}

void Text::setTimeText(const QString& timeText_)
{
    if (timeText == timeText_) {
        return;
    }
    timeText = timeText_;
    dirty = true;
    regenerate();
    update();
}

void Text::setReplyCard(const QString& senderName, const QColor& senderColor,
                        const QString& content, const QString& replyToId)
{
    replyCard.senderName = senderName;
    replyCard.senderColor = senderColor;
    replyCard.content = content;
    replyCard.replyToId = replyToId;
    qDebug() << "[ReplyJump] setReplyCard sender=" << senderName << " contentLen=" << content.size()
             << " replyToId=" << replyToId;
    dirty = true;
    regenerate();
    update();
}

bool Text::isOverReplyCard(QPointF scenePos) const
{
    // 命中判断：只有带回复关系（有 replyToId）才行，卡片高度>0 才判定
    if (replyCard.replyToId.isEmpty() || replyCard.height <= 0.0) {
        return false;
    }
    QPointF local = mapFromScene(scenePos);
    const qreal bubbleY = topLabelHeight;
    QRectF cardRect(BUBBLE_PAD_H, bubbleY + BUBBLE_PAD_V,
                    qMax(40.0, size.width() - 2.0 * BUBBLE_PAD_H), replyCard.height);
    return cardRect.contains(local);
}

void Text::flashHighlight()
{
    // 跳转到被引用消息：本气泡闪烁高亮定位
    qDebug() << "[ReplyJump] flashHighlight replyToId=" << replyCard.replyToId;
    flashTicks = 8;   // 共闪 8 次
    flashOn = true;
    if (flashHighlightTimer == nullptr) {
        flashHighlightTimer = new QTimer(this);
        flashHighlightTimer->setInterval(200);  // 200ms 一帧，整套约 1.6s
        connect(flashHighlightTimer, &QTimer::timeout, this, [this]() {
            flashOn = !flashOn;
            if (--flashTicks <= 0) {
                flashHighlightTimer->stop();
                flashOn = false;
                qDebug() << "[ReplyJump] flashHighlight finished";
            }
            update();
        });
    }
    flashHighlightTimer->start();
    update();
}

bool Text::isFlashing() const
{
    return flashOn;
}

void Text::stopFlash()
{
    if (flashHighlightTimer != nullptr) {
        flashHighlightTimer->stop();
    }
    flashOn = false;
    flashTicks = 0;
    update();
}

/* 【自定义】气泡外侧三点菜单按钮：作为子项定位在气泡外缘、垂直居中 */
void Text::setBubbleDotsButton(ThreeDotsButton* button, bool onLeft)
{
    if (bubbleDotsButton == button) {
        return;
    }
    bubbleDotsButton = button;
    bubbleDotsOnLeft = onLeft;
    if (bubbleDotsButton != nullptr) {
        bubbleDotsButton->setParentItem(this);
        positionBubbleDots();
    }
}

void Text::setBubbleDotsVisible(bool visible)
{
    if (bubbleDotsButton != nullptr) {
        bubbleDotsButton->setVisible(visible);
    }
}

void Text::positionBubbleDots()
{
    if (bubbleDotsButton == nullptr) {
        return;
    }
    const qreal scale = Style::uiScaleFactor();
    bubbleDotsButton->setScale(scale);
    const qreal gap = 2.0 * scale;
    const qreal x = bubbleDotsOnLeft
                        ? -gap - bubbleDotsButton->boundingRect().width() * scale
                        : size.width() + gap;
    // 垂直居中于气泡区域（不含名字标签）
    const qreal bubbleH = size.height() - topLabelHeight;
    const qreal y = topLabelHeight + (bubbleH - ThreeDotsButton::BUTTON_HEIGHT * scale) / 2.0;
    bubbleDotsButton->setPos(x, y);
}

void Text::setText(const QString& txt)
{
    text = txt;
    dirty = true;
}

/* 更新 HTML 文本时同步维护纯文本副本（例如追加"已编辑"标记），保持 getText() 一致 */
void Text::setTextHtml(const QString& html, const QString& raw)
{
    text = html;
    rawText = raw;
    dirty = true;
}

/* 返回渲染用的 HTML 文本（供追加"已编辑"等标记时保留原 html 结构） */
QString Text::getHtml() const
{
    return text;
}

bool Text::hasBubble() const
{
    return bubbleColor != BubbleColor::None;
}

void Text::setBubbleColor(BubbleColor color)
{
    if (bubbleColor == color) {
        return;
    }

    bubbleColor = color;
    this->color = forceColor.isValid() ? forceColor : textColor();
    dirty = true;
    regenerate();
    update();
}

void Text::setDeliveryStatus(DeliveryStatus status)
{
    if (deliveryStatus == status) {
        return;
    }
    deliveryStatus = status;
    update();
}

void Text::setTopLabel(const QString& name, const QColor& color)
{
    if (topLabel == name && topLabelColor == color) {
        return;
    }

    topLabel = name;
    topLabelColor = color;
    dirty = true;
    regenerate();
    update();
}

// 【自定义】文本内容的绘制偏移（含气泡内边距与上方名字标签高度）
QPointF Text::contentOffset() const
{
    if (!hasBubble()) {
        return QPointF();
    }
    // 名字在气泡外面（上方），气泡内容从 topLabelHeight 下方开始；含引用卡片时再让出卡片高度
    return QPointF(BUBBLE_PAD_H, topLabelHeight + BUBBLE_PAD_V + replyCard.height);
}

void Text::selectText(const QString& txt, const std::pair<int, int>& point)
{
    regenerate();

    if (doc == nullptr) {
        return;
    }

    auto cursor = doc->find(txt, point.first);

    selectText(cursor, point);
}

void Text::selectText(const QRegularExpression& exp, const std::pair<int, int>& point)
{
    regenerate();

    if (doc == nullptr) {
        return;
    }

    auto cursor = doc->find(exp, point.first);

    selectText(cursor, point);
}

void Text::deselectText()
{
    dirty = true;
    regenerate();
    update();
}

void Text::setWidth(float w)
{
    width = static_cast<qreal>(w);
    dirty = true;

    regenerate();
}

void Text::selectionMouseMove(QPointF scenePos)
{
    if (doc == nullptr)
        return;

    const int cur = cursorFromPos(scenePos);
    if (cur >= 0) {
        selectionEnd = cur;
        selectedText = extractSanitizedText(getSelectionStart(), getSelectionEnd());
    }

    update();
}

void Text::selectionStarted(QPointF scenePos)
{
    const int cur = cursorFromPos(scenePos);
    if (cur >= 0) {
        selectionEnd = cur;
        selectionAnchor = cur;
    }
}

void Text::selectAll()
{
    if (doc == nullptr)
        return;

    // characterCount() 含末尾的段落分隔符，选到它前一个位置即整段可见文字。
    const int end = doc->characterCount() - 1;
    if (end <= 0) {
        selectionAnchor = -1;
        selectionEnd = -1;
        selectedText.clear();
        selectedText.squeeze();
        update();
        return;
    }

    selectionAnchor = 0;
    selectionEnd = end;
    selectedText = extractSanitizedText(getSelectionStart(), getSelectionEnd());

    update();
}

void Text::selectionCleared()
{
    selectedText.clear();
    selectedText.squeeze();

    // Do not reset selectionAnchor!
    selectionEnd = -1;

    update();
}

void Text::selectionDoubleClick(QPointF scenePos)
{
    if (doc == nullptr)
        return;

    const int cur = cursorFromPos(scenePos);

    if (cur >= 0) {
        QTextCursor cursor(doc);
        cursor.setPosition(cur);
        cursor.select(QTextCursor::WordUnderCursor);

        selectionAnchor = cursor.selectionStart();
        selectionEnd = cursor.selectionEnd();

        selectedText = extractSanitizedText(getSelectionStart(), getSelectionEnd());
    }

    update();
}

void Text::selectionTripleClick(QPointF scenePos)
{
    if (doc == nullptr)
        return;

    const int cur = cursorFromPos(scenePos);

    if (cur >= 0) {
        QTextCursor cursor(doc);
        cursor.setPosition(cur);
        cursor.select(QTextCursor::BlockUnderCursor);

        selectionAnchor = cursor.selectionStart();
        selectionEnd = cursor.selectionEnd();

        if (cursor.block().isValid() && cursor.block().blockNumber() != 0)
            selectionAnchor++;

        selectedText = extractSanitizedText(getSelectionStart(), getSelectionEnd());
    }

    update();
}

void Text::selectionFocusChanged(bool focusIn)
{
    selectionHasFocus = focusIn;
    update();
}

bool Text::isOverSelection(QPointF scenePos) const
{
    const int cur = cursorFromPos(scenePos);
    return getSelectionStart() < cur && getSelectionEnd() >= cur;
}

QString Text::getSelectedText() const
{
    return selectedText;
}

void Text::fontChanged(const QFont& font)
{
    defFont = font;
}

QRectF Text::boundingRect() const
{
    return {{0, 0}, size};
}

qreal Text::timeMetadataWidth() const
{
    if (timeText.isEmpty()) return 0;
    const qreal width = QFontMetrics(bubbleTimeFont(defFont)).horizontalAdvance(timeText) + 4.0;
    const bool checks = bubbleColor == BubbleColor::Outgoing
        || deliveryStatus == DeliveryStatus::Delivered || deliveryStatus == DeliveryStatus::Read;
    // 始终预留双勾的最终宽度，回执变化时不重排，也不会把时间挤回正文。
    return width + (checks ? qMax(10.0, timeLabelHeight * .75) * 1.35 + 4.0 : 0);
}

bool Text::timeNeedsOwnLine() const
{
    if (!doc || timeText.isEmpty() || !timeOverlay || foldable) return false;
    const auto* layout = doc->lastBlock().layout();
    if (!layout || !layout->lineCount()) return false;
    const auto line = layout->lineAt(layout->lineCount() - 1);
    return line.x() + line.naturalTextWidth() + TIME_GAP + timeMetadataWidth()
        > bubbleWidth - 2 * BUBBLE_PAD_H;
}

QRectF Text::readMoreControlRect() const
{
    if(!doc || !foldable)return {};
    const qreal contentWidth=bubbleWidth-2*BUBBLE_PAD_H;
    const qreal reserved=timeText.isEmpty()?0:timeMetadataWidth()+TIME_GAP;
    const qreal needed=QFontMetrics(defFont).horizontalAdvance(folded?tr("阅读全文"):tr("收起"));
    const qreal controlWidth=contentWidth-reserved>=needed?contentWidth-reserved:contentWidth;
    const qreal height=qMax(READMORE_H*Style::uiScaleFactor(),qreal(QFontMetrics(defFont).height()));
    return {0,(folded?foldedHeight:doc->size().height())+READMORE_PAD,controlWidth,height};
}

QRectF Text::timeMetadataRect() const
{
    if (!doc || timeText.isEmpty()) return {};
    const qreal width = timeMetadataWidth();
    const qreal contentWidth = bubbleWidth - 2 * BUBBLE_PAD_H;
    if (foldable) {
        const auto footer=readMoreControlRect();
        const bool separate=footer.right()+TIME_GAP>contentWidth-width;
        return {contentWidth-width,separate?footer.bottom()+2*Style::uiScaleFactor():footer.top(),
                width,separate?timeLabelHeight:footer.height()};
    }
    if (timeNeedsOwnLine())
        return {contentWidth - width, doc->size().height() + 2 * Style::uiScaleFactor(), width, timeLabelHeight};
    const auto* layout = doc->lastBlock().layout();
    const qreal lineHeight = layout && layout->lineCount()
        ? layout->lineAt(layout->lineCount() - 1).height() : timeLabelHeight;
    const qreal x = timeOverlay ? contentWidth - width : doc->size().width() + TIME_GAP;
    return {x, doc->size().height() - lineHeight, width, lineHeight};
}

void Text::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget)
{
    std::ignore = option;
    std::ignore = widget;

    if (doc == nullptr)
        return;

    painter->setClipRect(boundingRect());

    if (hasBubble()) {
        painter->setRenderHint(QPainter::Antialiasing, true);

        const QColor bubbleBrushColor =
            style.getColor(bubbleColor == BubbleColor::Outgoing
                               ? Style::ColorPalette::ChatBubbleOutgoing
                               : Style::ColorPalette::ChatBubbleIncoming);

        // 【自定义】名字画在气泡外面（上方），不在气泡内部
        const qreal nameY = 0.0;
        if (!topLabel.isEmpty() && topLabelHeight > 0.0) {
            painter->setFont(topLabelFont(defFont));
            painter->setPen(topLabelColor);
            painter->drawText(QRectF(0.0, nameY, size.width(), topLabelHeight),
                              Qt::AlignLeft | Qt::AlignVCenter, topLabel);
        }

        // 画气泡背景（在名字下方）
        const qreal bubbleY = topLabelHeight;
        const qreal bubbleH = size.height() - topLabelHeight;
        QPainterPath path;
        path.addRoundedRect(0.0, bubbleY, size.width(), bubbleH, BUBBLE_RADIUS, BUBBLE_RADIUS);
        painter->fillPath(path, bubbleBrushColor);

        // 【自定义】引用回复卡片（Signal 风格）：铺满气泡内容区、深色同系背景 + 左竖条 + 作者名/内容
        if (!replyCard.content.isEmpty() && replyCard.height > 0.0) {
            const qreal cardX = BUBBLE_PAD_H;
            const qreal cardY = bubbleY + BUBBLE_PAD_V;
            const qreal cardW = qMax(40.0, size.width() - 2.0 * BUBBLE_PAD_H);
            const qreal cardH = replyCard.height;
            const qreal radius = 8.0;
            // 卡片背景（深色同系，与气泡"一深一浅"相辅相成）
            QPainterPath cardPath;
            cardPath.addRoundedRect(cardX, cardY, cardW, cardH, radius, radius);
            painter->fillPath(cardPath, replyCard.bgColor);
            const qreal alpha = static_cast<qreal>(replyCard.bgColor.alphaF());
            const QColor effectiveBg(qRound(replyCard.bgColor.red() * alpha + bubbleBrushColor.red() * (1 - alpha)),
                                     qRound(replyCard.bgColor.green() * alpha + bubbleBrushColor.green() * (1 - alpha)),
                                     qRound(replyCard.bgColor.blue() * alpha + bubbleBrushColor.blue() * (1 - alpha)));
            // 左侧竖条 = 被引用消息发送者的强调色
            painter->fillRect(QRectF(cardX + 3.0, cardY + 6.0, 4.0, qMax(8.0, cardH - 12.0)),
                              replyCard.senderColor);
            // 卡片内文字绘制区（竖条右侧）
            const qreal textX = cardX + 14.0;
            const qreal textW = qMax(20.0, cardW - 14.0 - 10.0);
            // 作者名（加粗，用发送者强调色按卡片明度的对比版，跟随主题可读）
            QFont nameFont = topLabelFont(defFont);
            nameFont.setBold(true);
            painter->setFont(nameFont);
            painter->setPen(Style::replyCardAuthorColor(effectiveBg, replyCard.senderColor));
            const qreal nameH = QFontMetrics(nameFont).height();
            QRectF nameRect(textX, cardY + 6.0, textW, nameH);
            painter->drawText(nameRect,
                              Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                              replyCard.senderName);
            // 被引用内容（最多 3 行，超出省略）
            QFont contentFont = defFont;
            painter->setFont(contentFont);
            painter->setPen(Style::replyCardTextColor(effectiveBg));
            const qreal lineH = QFontMetrics(contentFont).height();
            QRectF contentRect(textX, cardY + 6.0 + nameH + 2.0, textW,
                               cardH - 6.0 - nameH - 2.0 - 6.0);
            painter->drawText(contentRect,
                              Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap | Qt::TextWrapAnywhere, replyCard.content);
        }

        // 【自定义】跳转定位闪烁高亮：被引用消息选中后，气泡叠加半透明色层，闪烁几次后自动复原
        if (flashOn && flashTicks > 0) {
            QColor flashColor = style.getColor(Style::ColorPalette::SelectText);
            flashColor.setAlphaF(0.28);  // 半透明不遮挡内容
            QPainterPath flashPath;
            flashPath.addRoundedRect(0.0, bubbleY, size.width(), bubbleH, BUBBLE_RADIUS, BUBBLE_RADIUS);
            painter->fillPath(flashPath, flashColor);
        }

        // 气泡内容偏移（向下平移到气泡内部；含引用卡片时再往下让出卡片高度）
        painter->translate(BUBBLE_PAD_H, bubbleY + BUBBLE_PAD_V + replyCard.height);

        // 画完文字后再画时间
    }

    // draw selection
    QAbstractTextDocumentLayout::PaintContext ctx;
    QAbstractTextDocumentLayout::Selection sel;

    if (hasSelection()) {
        sel.cursor = QTextCursor(doc);
        sel.cursor.setPosition(getSelectionStart());
        sel.cursor.setPosition(getSelectionEnd(), QTextCursor::KeepAnchor);
    }

    const auto selection = style.selectionColors(selectionHasFocus);
    sel.format.setBackground(selection.background);
    sel.format.setForeground(selection.text);

    ctx.selections.append(sel);
    ctx.palette.setColor(QPalette::Text, color);

    // draw text
    if (foldable && folded && foldedHeight > 0.0) {
        // 【自定义】折叠模式：限制绘制区域到前 FOLD_LINES 行高度，超出部分不绘制
        painter->save();
        QRectF textClip(0.0, 0.0, size.width() - 2.0 * BUBBLE_PAD_H, foldedHeight);
        painter->setClipRect(textClip, Qt::IntersectClip);
        doc->documentLayout()->draw(painter, ctx);
        painter->restore();

        // 折叠边界处绘制渐变遮罩（气泡色 → 透明），提示下方有更多内容
        const qreal fadeH = 20.0;
        const qreal fadeY = foldedHeight - fadeH;
        const QColor bubbleBg = style.getColor(bubbleColor == BubbleColor::Outgoing
                                                   ? Style::ColorPalette::ChatBubbleOutgoing
                                                   : Style::ColorPalette::ChatBubbleIncoming);
        QColor fadeStart = bubbleBg;
        fadeStart.setAlphaF(0.95);
        QColor fadeEnd = bubbleBg;
        fadeEnd.setAlphaF(0.0);
        QLinearGradient fadeGrad(0.0, fadeY, 0.0, foldedHeight);
        fadeGrad.setColorAt(0.0, fadeStart);
        fadeGrad.setColorAt(1.0, fadeEnd);
        painter->fillRect(QRectF(0.0, fadeY, size.width() - 2.0 * BUBBLE_PAD_H, fadeH), fadeGrad);

        // "阅读全文"按钮（Signal 风格强调色文字，底部居中）
        const QRectF btnRect=readMoreControlRect();
        QFont btnFont = defFont;
        btnFont.setBold(true);
        if (defFont.pixelSize() > 0) {
            btnFont.setPixelSize(qMax(10, qRound(defFont.pixelSize() * 0.85)));
        } else {
            btnFont.setPointSizeF(qMax(7.0, defFont.pointSizeF() * 0.85));
        }
        painter->setFont(btnFont);
        // 展开提示与正文共用气泡对比色，保持各种自定义底色下清晰。
        QColor btnTextColor = textColor();
        painter->setPen(btnTextColor);
        painter->drawText(btnRect, Qt::AlignHCenter | Qt::AlignVCenter,
                          tr("阅读全文"));

        // 存储按钮区域供点击检测
        readMoreBtnRect = btnRect.translated(contentOffset());
    } else {
        doc->documentLayout()->draw(painter, ctx);

        // 【自定义】展开模式：如果文本可折叠且当前展开，底部绘制"收起"按钮
        if (foldable && !folded) {
            const QRectF btnRect=readMoreControlRect();
            QFont btnFont = defFont;
            btnFont.setBold(true);
            if (defFont.pixelSize() > 0) {
                btnFont.setPixelSize(qMax(10, qRound(defFont.pixelSize() * 0.85)));
            } else {
                btnFont.setPointSizeF(qMax(7.0, defFont.pointSizeF() * 0.85));
            }
            painter->setFont(btnFont);
            QColor btnTextColor = textColor();
            painter->setPen(btnTextColor);
            painter->drawText(btnRect, Qt::AlignHCenter | Qt::AlignVCenter,
                              tr("收起"));

            readMoreBtnRect = btnRect.translated(contentOffset());
        } else {
            readMoreBtnRect = QRectF();
        }
    }

    // 【自定义】时间浮贴最后一行右侧（Signal 风格）：短内容紧跟末尾；长内容压气泡右下角
    // 折叠模式下时间绘制在"阅读全文"按钮同行右侧，不与文本重叠
    if (hasBubble() && !timeText.isEmpty() && timeLabelHeight > 0.0) {
        QFont timeFont = bubbleTimeFont(defFont);
        const qreal timeW = QFontMetrics(timeFont).horizontalAdvance(timeText) + 4.0;
        const bool hasCheck = deliveryStatus == DeliveryStatus::Delivered || deliveryStatus == DeliveryStatus::Read;
        const qreal checkIconSize = hasCheck ? qMax(10.0, timeLabelHeight * .75) : 0;
        const qreal checkGap = 2;
        const QRectF metadata = timeMetadataRect();
        const qreal timeX = metadata.x(), timeY = metadata.y(), timeLineH = metadata.height();
        QRectF timeRect(timeX, timeY, timeW, timeLineH);
        const QColor background=style.getColor(bubbleColor==BubbleColor::Outgoing
            ? Style::ColorPalette::ChatBubbleOutgoing : Style::ColorPalette::ChatBubbleIncoming);
        const QColor timeColor=Style::readableTextColor(background,forceColor.isValid()?forceColor:textColor());
        painter->setFont(timeFont);
        painter->setPen(timeColor);
        painter->drawText(timeRect, Qt::AlignLeft | Qt::AlignVCenter, timeText);

        // 画勾号（QPainterPath，紧跟时间右侧，保证在 clipRect 内）
        if (hasCheck) {
            const qreal cx = timeX + timeW + checkGap;
            const qreal cy = timeY + timeLineH * 0.5;
            const qreal s = checkIconSize;
            QColor chkColor = (deliveryStatus == DeliveryStatus::Read)
                ? Style::readableTextColor(background,style.getColor(Style::ColorPalette::Action))
                : timeColor;
            painter->setPen(QPen(chkColor, 1.8));
            painter->setRenderHint(QPainter::Antialiasing, true);
            // 第一个勾
            QPainterPath check;
            check.moveTo(cx, cy - s * 0.12);
            check.lineTo(cx + s * 0.32, cy + s * 0.28);
            check.lineTo(cx + s, cy - s * 0.32);
            painter->drawPath(check);
            // 双勾（已读时画第二个）
            if (deliveryStatus == DeliveryStatus::Read) {
                const qreal cx2 = cx + s * 0.35;
                QPainterPath check2;
                check2.moveTo(cx2, cy - s * 0.12);
                check2.lineTo(cx2 + s * 0.32, cy + s * 0.28);
                check2.lineTo(cx2 + s, cy - s * 0.32);
                painter->drawPath(check2);
            }
        }
    }
}

void Text::visibilityChanged(bool visible)
{
    keepInMemory = visible;

    regenerate();
    update();
}

void Text::reloadTheme()
{
    defStyleSheet = style.getStylesheet(QStringLiteral("chatArea/innerStyle.qss"), settings, defFont);
    color = forceColor.isValid() ? forceColor : textColor();
    dirty = true;
    regenerate();
    update();
}

void Text::setForceColor(const QColor& c)
{
    forceColor = c;
    color = c.isValid() ? c : textColor();
    if (hasBubble()) {
        dirty = true;
        regenerate();
    }
    update();
}

qreal Text::getAscent() const
{
    return hasBubble() ? ascent + BUBBLE_PAD_V + topLabelHeight : ascent;
}

void Text::mousePressEvent(QGraphicsSceneMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
        event->accept(); // grabber
}

void Text::mouseReleaseEvent(QGraphicsSceneMouseEvent* event)
{
    if (doc == nullptr)
        return;

    // 【自定义】"阅读全文/收起"按钮点击：切换折叠状态并触发布局刷新
    if (foldable && event->button() == Qt::LeftButton && !readMoreBtnRect.isEmpty()) {
        // 【修复】readMoreBtnRect是局部坐标，需要将场景坐标转为局部坐标比较
        QPointF localPos = mapFromScene(event->scenePos());
        if (readMoreBtnRect.contains(localPos)) {
            folded = !folded;
            dirty = true;
            regenerate();
            update();
            // 触发 ChatWidget 重新布局（折叠/展开导致气泡高度变化）
            QGraphicsScene* s = scene();
            if (s) {
                QList<QGraphicsView*> views = s->views();
                if (!views.isEmpty()) {
                    if (auto* cw = qobject_cast<ChatWidget*>(views.first())) {
                        cw->forceRelayout();
                    }
                }
            }
            event->accept();
            return;
        }
    }

    QPointF pos = event->pos();
    if (hasBubble()) {
        pos -= contentOffset();
    }
    const QString anchor = doc->documentLayout()->anchorAt(pos);

    // open anchor in browser
    if (!anchor.isEmpty())
        QDesktopServices::openUrl(QUrl(anchor));
}

void Text::hoverMoveEvent(QGraphicsSceneHoverEvent* event)
{
    if (doc == nullptr)
        return;

    // 【自定义】引用回复卡片可点击跳转：悬停时用手型光标提示
    if (isOverReplyCard(event->scenePos())) {
        setCursor(Qt::PointingHandCursor);
        return;
    }

    // 【自定义】"阅读全文/收起"按钮悬停时手型光标
    if (foldable && !readMoreBtnRect.isEmpty()) {
        QPointF localPos = mapFromScene(event->scenePos());
        if (readMoreBtnRect.contains(localPos)) {
            setCursor(Qt::PointingHandCursor);
            return;
        }
    }

    QPointF pos = event->pos();
    if (hasBubble()) {
        pos -= contentOffset();
    }
    const QString anchor = doc->documentLayout()->anchorAt(pos);

    if (anchor.isEmpty())
        setCursor(Qt::IBeamCursor);
    else
        setCursor(Qt::PointingHandCursor);

    // tooltip
    setToolTip(extractImgTooltip(cursorFromPos(event->scenePos(), false)));
}

QString Text::getText() const
{
    return rawText;
}

/**
 * @brief Extracts the target of a link from the text at a given coordinate
 * @param scenePos Position in scene coordinates
 * @return The link target URL, or an empty string if there is no link there
 */
QString Text::getLinkAt(QPointF scenePos) const
{
    if (doc == nullptr) {
        return {};
    }

    QTextCursor cursor(doc);
    cursor.setPosition(cursorFromPos(scenePos));
    return cursor.charFormat().anchorHref();
}

void Text::regenerate()
{
    if (doc == nullptr) {
        doc = documentCache.pop();
        dirty = true;
    }

    if (dirty) {
        QFont bodyFont = defFont;
        if (hasBubble())
            bodyFont.setWeight(qMax(bodyFont.weight(), QFont::Medium));
        doc->setDefaultFont(bodyFont);

        // 【自定义】计算气泡内顶部名字标签的高度（小号字 + 上下内边距，Signal 风格）
        if (topLabel.isEmpty()) {
            topLabelHeight = 0.0;
        } else {
            topLabelHeight = QFontMetrics(topLabelFont(defFont)).height() + 2.0 * BUBBLE_PAD_V;
        }

        // 【自定义】气泡右下角发送时间的高度（小字）
        timeLabelHeight =
            timeText.isEmpty() ? 0.0 : static_cast<qreal>(QFontMetrics(bubbleTimeFont(defFont)).height());

        if (elide) {
            const QFontMetrics metrics = QFontMetrics(defFont);
            const QString elidedText = metrics.elidedText(text, Qt::ElideRight, qRound(width));

            doc->setPlainText(elidedText);
        } else {
            QString sheet = defStyleSheet;
            if (hasBubble()) {
                sheet += QStringLiteral("\na { text-decoration: underline; }");
            }
            doc->setDefaultStyleSheet(sheet);
            doc->setHtml(text);
        }

        if (hasBubble()) {
            // 正文与链接按实际气泡底色保证对比度，保留链接下划线。
            // 主题正文样式可能显式指定常规字重，补足偏细片段，保留原有粗体。
            QVector<QPair<int, int>> thinRanges;
            for (auto block = doc->begin(); block.isValid(); block = block.next()) {
                for (auto it = block.begin(); !it.atEnd(); ++it) {
                    const auto fragment = it.fragment();
                    if (fragment.isValid() && fragment.charFormat().fontWeight() < bodyFont.weight())
                        thinRanges.append({fragment.position(), fragment.length()});
                }
            }
            QTextCursor body(doc);
            body.beginEditBlock();
            body.select(QTextCursor::Document);
            QTextCharFormat format;
            format.setForeground(forceColor.isValid() ? forceColor : textColor());
            body.mergeCharFormat(format);
            QTextCharFormat weight;
            weight.setFontWeight(bodyFont.weight());
            for (const auto& range : thinRanges) {
                body.setPosition(range.first);
                body.setPosition(range.first + range.second, QTextCursor::KeepAnchor);
                body.mergeCharFormat(weight);
            }
            body.endEditBlock();
        }

        // wrap mode
        QTextOption opt;
        opt.setWrapMode(elide ? QTextOption::NoWrap : QTextOption::WrapAtWordBoundaryOrAnywhere);
        doc->setDefaultTextOption(opt);

        // width（【自定义】气泡模式：短内容气泡窄=文本+时间紧贴，长内容才用 62% 封顶换行、时间叠加右下角，Signal 风格）
        if (hasBubble()) {
            qreal timeW = 0.0;
            if (!timeText.isEmpty()) {
                timeW = timeMetadataWidth();
            }
            const qreal maxBubbleW = qMax(width * 0.62, qMin(qreal(width),
                timeW + TIME_GAP + 2 * BUBBLE_PAD_H + qMax(40.0, 20 * Style::uiScaleFactor())));
            // 【自定义】引用卡片：气泡宽度自适应内容——主文本宽与引用卡内容
            // （作者名/被引用文本单行宽度）取较大者，内容短则气泡/卡片都短，
            // 内容长才变长，超长封顶 62% 换行（不再强制最小撑宽）
            const bool hasReplyCard = !replyCard.content.isEmpty();
            // 【自定义】切换主题时重算卡片配色（跟随当前主题；各主题卡片色与气泡色分离）
            if (hasReplyCard) {
                // 统一用"发出方气泡色"作基调派生卡片色，进出方向一致——
                // 发送方与接收方看到同一卡片颜色，不再因 incoming 浅灰气泡变成深灰卡
                const QColor bubbleBg =
                    style.getColor(Style::ColorPalette::ChatBubbleOutgoing);
                replyCard.bgColor = style.replyCardBackground(bubbleBg);
                replyCard.contentColor = Style::replyCardTextColor(replyCard.bgColor);
                replyCard.authorColor =
                    Style::replyCardAuthorColor(replyCard.bgColor, replyCard.senderColor);
            }
            // 引用卡内容所需宽度：作者名与引文内容取宽者 + 竖条/内边距
            qreal replyCardNeedW = 0.0;
            if (hasReplyCard) {
                QFont nameFont = topLabelFont(defFont);
                nameFont.setBold(true);
                const qreal nameW = QFontMetrics(nameFont).horizontalAdvance(replyCard.senderName);
                const qreal contentW = QFontMetrics(defFont).horizontalAdvance(replyCard.content);
                replyCardNeedW = qMax(nameW, contentW) + 14.0 + 10.0;
            }
            doc->setTextWidth(-1);
            const qreal ideal = doc->idealWidth();
            const qreal contentW = qMax(ideal, replyCardNeedW);
            const qreal candidate = contentW + timeW + TIME_GAP + 2.0 * BUBBLE_PAD_H;
            // 富文本中的显式换行可能仍属于同一个 QTextBlock，不能只看 block 数。
            const QString plain=doc->toPlainText();
            const bool multipleLines=doc->blockCount()>1 || plain.contains(QLatin1Char('\n'))
                || plain.contains(QChar::LineSeparator);
            if (candidate <= maxBubbleW && !multipleLines) {
                // 短/中内容：一行放下，时间紧贴内容右侧，气泡=内容+时间
                doc->setTextWidth(contentW);
                bubbleWidth = candidate;
                timeOverlay = false;
            } else {
                // 正文始终占满气泡可用宽度，不能为了时间而收窄整篇长文。
                // 末行空间不足由共用元数据布局单独增加一行，避免右侧留下整列空白。
                const qreal wrappedWidth=qMin(maxBubbleW,qMax(contentW,timeW)+2.0*BUBBLE_PAD_H);
                const qreal maxContentW = wrappedWidth - 2.0 * BUBBLE_PAD_H;
                doc->setTextWidth(maxContentW);
                doc->documentLayout()->update();
                bubbleWidth = wrappedWidth;
                timeOverlay = true;
            }
            // 【自定义】引用回复卡片高度：作者名一行 + 被引用内容（最多 3 行）+ 上下留白
            if (hasReplyCard) {
                QFont nameFont = topLabelFont(defFont);
                nameFont.setBold(true);
                const qreal nameH = QFontMetrics(nameFont).height();
                const qreal cardW = qMax(40.0, bubbleWidth - 2.0 * BUBBLE_PAD_H);
                const qreal textW = qMax(20.0, cardW - 24.0);
                const qreal lineH = QFontMetrics(defFont).height();
                const QRect wrapped = QFontMetrics(defFont).boundingRect(
                    QRect(0, 0, qMax(20, qRound(textW)), 10000),
                    Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap | Qt::TextWrapAnywhere,
                    replyCard.content);
                const int lines = qBound(1, qCeil(wrapped.height() / qMax(1.0, lineH)), 3);
                replyCard.height = 6.0 + nameH + 2.0 + lines * lineH + 6.0;
            }
        } else if (fitContentWidth) {
            // 短文本（系统消息里的日期标题、"对方正在输入"等）按内容实际宽度
            // 排版，由所在列的 ColumnFormat 对齐方式决定它在行内的位置。
            //
            // 原实现取 qMin(ideal, width)：窗口一窄 width 就跟着变小，文档被压到
            // 比文字还窄，于是文字换行；列又是 Center 对齐，宽度不足时居中失效，
            // 表现为日期标题被挤到左边并折行。
            //
            // 这里不再用可用宽度去夹逼文档宽度，改为始终按内容理想宽度排版。
            // 宽度确实超出视口时由上层的水平滚动策略承接，不再就地折行。
            doc->setTextWidth(-1);
            const qreal ideal = doc->idealWidth();
            doc->setTextWidth(ideal > 0 ? ideal : width);
        } else {
            doc->setTextWidth(width);
        }
        doc->documentLayout()->update();

        // 【自定义】长文本折叠：仅气泡模式启用，超过 FOLD_LINES 行时自动折叠
        foldable = false;
        foldedHeight = 0.0;
        fullDocHeight = 0.0;
        if (hasBubble() && !elide) {
            // 【自定义优化】单次遍历同时统计总行数、计算前 FOLD_LINES 行高度、累计总高度
            int totalLines = 0;
            int counted = 0;
            qreal h = 0.0;
            for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
                if (QTextLayout* lay = block.layout()) {
                    for (int i = 0; i < lay->lineCount(); ++i) {
                        const qreal lineH = lay->lineAt(i).height();
                        if (counted < FOLD_LINES) {
                            h += lineH;
                            ++counted;
                        }
                        ++totalLines;
                    }
                }
            }
            fullDocHeight = doc->size().height();
            if (totalLines > FOLD_LINES) {
                foldable = true;
                foldedHeight = h;
            }
        }

        // update ascent
        if (doc->firstBlock().layout()->lineCount() > 0)
            ascent = doc->firstBlock().layout()->lineAt(0).ascent();

        // let the scene know about our change in size
        if (size != idealSize())
            prepareGeometryChange();

        // get the new width and height
        size = idealSize();

        // 【自定义】气泡外侧三点按钮随气泡尺寸重新定位
        positionBubbleDots();

        dirty = false;
    }

    // if we are not visible -> free mem
    if (!keepInMemory)
        freeResources();
}

void Text::freeResources()
{
    documentCache.push(doc);
    doc = nullptr;
}

QSizeF Text::idealSize()
{
    if (doc != nullptr) {
        if (hasBubble()) {
            // 【自定义】折叠时：气泡高度 = 折叠行高 + "阅读全文"按钮区域；展开时 = 完整高度
            qreal contentH = doc->size().height();
            if (timeNeedsOwnLine()) contentH += timeLabelHeight + 2 * Style::uiScaleFactor();
            if (foldable) {
                contentH = qMax(readMoreControlRect().bottom(),timeMetadataRect().bottom());
            }
            return QSizeF(bubbleWidth,
                          contentH + 2.0 * BUBBLE_PAD_V + topLabelHeight
                              + replyCard.height);
        }
        return doc->size();
    }

    return size;
}

int Text::cursorFromPos(QPointF scenePos, bool fuzzy) const
{
    if (doc != nullptr) {
        QPointF local = mapFromScene(scenePos);
        if (hasBubble()) {
            local -= contentOffset();
        }
        return doc->documentLayout()->hitTest(local, fuzzy ? Qt::FuzzyHit : Qt::ExactHit);
    }

    return -1;
}

int Text::getSelectionEnd() const
{
    return qMax(selectionAnchor, selectionEnd);
}

int Text::getSelectionStart() const
{
    return qMin(selectionAnchor, selectionEnd);
}

bool Text::hasSelection() const
{
    return selectionEnd >= 0;
}

QString Text::extractSanitizedText(int from, int to) const
{
    if (doc == nullptr)
        return "";

    QString txt;

    const QTextBlock begin = doc->findBlock(from);
    const QTextBlock end = doc->findBlock(to);
    for (QTextBlock block = begin; block != end.next() && block.isValid(); block = block.next()) {
        for (QTextBlock::Iterator itr = block.begin(); itr != block.end(); ++itr) {
            int pos = itr.fragment().position(); // fragment position -> position of the first
                                                 // character in the fragment

            if (itr.fragment().charFormat().isImageFormat()) {
                const QTextImageFormat imgFmt = itr.fragment().charFormat().toImageFormat();
                const QString key = imgFmt.name(); // img key (eg. key::D for :D)
                const QString rune = key.mid(4);

                if (pos >= from && pos < to) {
                    txt += rune;
                    ++pos;
                }
            } else {
                for (const QChar c : itr.fragment().text()) {
                    if (pos >= from && pos < to)
                        txt += c;

                    ++pos;
                }
            }
        }

        txt += '\n';
    }

    txt.chop(1);

    return txt;
}

QString Text::extractImgTooltip(int pos) const
{
    if (doc == nullptr) {
        return {};
    }

    for (QTextBlock::Iterator itr = doc->firstBlock().begin(); itr != doc->firstBlock().end(); ++itr) {
        if (itr.fragment().contains(pos) && itr.fragment().charFormat().isImageFormat()) {
            const QTextImageFormat imgFmt = itr.fragment().charFormat().toImageFormat();
            return imgFmt.toolTip();
        }
    }

    return {};
}

void Text::selectText(QTextCursor& cursor, const std::pair<int, int>& point)
{
    if (!cursor.isNull()) {
        cursor.beginEditBlock();
        cursor.setPosition(point.first);
        cursor.setPosition(point.first + point.second, QTextCursor::KeepAnchor);
        cursor.endEditBlock();

        QTextCharFormat format;
        format.setBackground(QBrush(style.getColor(Style::ColorPalette::SearchHighlighted)));
        cursor.mergeCharFormat(format);

        regenerate();
        update();
    }
}

void Text::setContrastBackdrop(bool enabled)
{
    contrastBackdrop = enabled;
    reloadTheme();
    update();
}

QColor Text::textColor() const
{
    if (hasBubble()) {
        const bool outgoing=bubbleColor==BubbleColor::Outgoing;
        return Style::readableTextColor(style.getColor(outgoing?Style::ColorPalette::ChatBubbleOutgoing:Style::ColorPalette::ChatBubbleIncoming),
            style.getColor(outgoing?Style::ColorPalette::ChatBubbleOutgoingText:Style::ColorPalette::ChatBubbleIncomingText));
    }
    if (contrastBackdrop) return style.getColor(Style::ColorPalette::MainText);

    QColor c = style.getColor(Style::ColorPalette::MainText);
    if (textType == ACTION) {
        c = style.getColor(Style::ColorPalette::Action);
    } else if (textType == CUSTOM) {
        c = customColor;
    }

    return c;
}
