/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/widget/style.h"

#include <QFont>

#include "../chatlinecontent.h"

class QTextDocument;
class DocumentCache;
class Settings;
class ThreeDotsButton;
class QTimer;

class Text : public ChatLineContent
{
    Q_OBJECT

public:
    enum TextType
    {
        NORMAL,
        ACTION,
        CUSTOM
    };

    enum class BubbleColor
    {
        None,
        Incoming,
        Outgoing,
    };

    // 【自定义】气泡消息送达状态（单勾=已送达，双勾=已读）
    enum class DeliveryStatus
    {
        None,       // 不显示状态（对方消息/系统消息）
        Pending,    // 发送中（可选，与Spinner对应）
        Delivered,  // 已送达（单勾 ✓）
        Read,       // 已读（双勾 ✓✓）
    };

    Text(DocumentCache& documentCache, Settings& settings, Style& style, const QColor& custom,
         const QString& txt = "", const QFont& font = QFont(), bool enableElide = false,
         QString rawText = QString(), const TextType& type = NORMAL);
    Text(DocumentCache& documentCache, Settings& settings, Style& style, const QString& txt = "",
         const QFont& font = QFont(), bool enableElide = false, const QString& rawText = QString(),
         const TextType& type = NORMAL);
    ~Text() override;

    void setText(const QString& txt);
    void setTextHtml(const QString& html, const QString& raw);
    QString getHtml() const;
    void selectText(const QString& txt, const std::pair<int, int>& point);
    void selectText(const QRegularExpression& exp, const std::pair<int, int>& point);
    void deselectText();

    void setBubbleColor(BubbleColor color);

    // 【自定义】气泡消息送达状态（自己发出的消息显示 ✓/✓✓）
    void setDeliveryStatus(DeliveryStatus status);
    DeliveryStatus getDeliveryStatus() const { return deliveryStatus; }

    // 【自定义】气泡上方显示发送者名字标签（对方消息气泡模式）
    void setTopLabel(const QString& name, const QColor& color);

    // 【自定义】宽度自适应内容（用于系统消息居中/右对齐），长文本限制在列宽的 92% 内换行
    void setFitContentWidth(bool fit);

    // 【自定义】气泡右下角发送时间（Signal 风格小字）
    void setTimeText(const QString& timeText);

    // 【自定义】强制文字颜色（录音失败/取消红字等），传入无效色则还原为自动配色
    void setForceColor(const QColor& c);
    void setContrastBackdrop(bool enabled);

    // 【自定义】引用回复卡片（Signal 风格，由底层直接绘制，横向铺满气泡内容区）
    void setReplyCard(const QString& senderName, const QColor& senderColor,
                      const QString& content, const QString& replyToId);

    // 【自定义】判断 scene 坐标是否命中引用回复卡片区域（点击卡片 = 想跳转到被引用消息）
    bool isOverReplyCard(QPointF scenePos) const;
    // 【自定义】被回复消息的全局唯一ID（空=本条不是回复消息）
    QString getReplyToId() const { return replyCard.replyToId; }

    // 【自定义】跳转到被引用消息时，本条被引用消息短暂闪烁高亮定位（Signal 风格）
    void flashHighlight();
    bool isFlashing() const;
    void stopFlash();

    // 【自定义】气泡外侧的三点菜单按钮（自己=气泡左侧，对方=气泡右侧），垂直居中
    void setBubbleDotsButton(ThreeDotsButton* button, bool onLeft);
    void setBubbleDotsVisible(bool visible);

    void setWidth(float width) final;

    void selectionMouseMove(QPointF scenePos) final;
    void selectionStarted(QPointF scenePos) final;
    void selectionCleared() final;
    void selectionDoubleClick(QPointF scenePos) final;
    void selectionTripleClick(QPointF scenePos) final;
    void selectionFocusChanged(bool focusIn) final;
    bool isOverSelection(QPointF scenePos) const final;
    QString getSelectedText() const final;
    void selectAll() final;
    void fontChanged(const QFont& font) final;

    QRectF boundingRect() const final;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) final;

    void visibilityChanged(bool visible) final;
    void reloadTheme() final;

    qreal getAscent() const final;
    void mousePressEvent(QGraphicsSceneMouseEvent* event) final;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* event) final;
    void hoverMoveEvent(QGraphicsSceneHoverEvent* event) final;

    bool hasBubble() const;

    // 【自定义】长文本折叠（Signal 风格）：超过阈值行数自动折叠，点击"阅读全文"展开
    bool isFoldable() const { return foldable; }
    bool isFolded() const { return folded; }

    QString getText() const final;
    QString getLinkAt(QPointF scenePos) const;

protected:
    // dynamic resource management
    void regenerate();
    qreal timeMetadataWidth() const;
    bool timeNeedsOwnLine() const;
    QRectF timeMetadataRect() const;
    QRectF readMoreControlRect() const;
    void freeResources();

    virtual QSizeF idealSize();
    int cursorFromPos(QPointF scenePos, bool fuzzy = true) const;
    int getSelectionEnd() const;
    int getSelectionStart() const;
    bool hasSelection() const;
    QString extractSanitizedText(int from, int to) const;
    QString extractImgTooltip(int pos) const;

    QTextDocument* doc = nullptr;
    QSizeF size;
    qreal width = 0.0;

    BubbleColor bubbleColor{BubbleColor::None};

    // 【自定义】气泡上方名字标签
    QString topLabel;
    QColor topLabelColor;
    qreal topLabelHeight = 0.0;

    // 【自定义】宽度自适应内容（系统消息居中/右对齐用）
    bool fitContentWidth = false;

    // 【自定义】气泡右下角发送时间
    QString timeText;
    qreal timeLabelHeight = 0.0;

    // 【自定义】气泡总宽（内容自适应计算得到）与时间是否叠加绘制（长文本时）
    qreal bubbleWidth = 0.0;
    bool timeOverlay = false;

    // 【自定义】气泡外侧三点菜单按钮
    ThreeDotsButton* bubbleDotsButton = nullptr;
    bool bubbleDotsOnLeft = false;
    void positionBubbleDots();

    // 【自定义】引用回复卡片数据（由底层绘制，不依赖 HTML 背景，确保铺满气泡宽度）
    struct ReplyCardData
    {
        QString senderName;
        QColor senderColor;   // 原始发送者强调色（作者名色由纹理函数按主题重算）
        QString content;
        QString replyToId;    // 被回复消息的全局唯一ID（跳转定位用）
        QColor bgColor;       // 卡片背景色（regenerate 时按当前主题现算）
        QColor contentColor;  // 卡片正文色（按卡片背景明度现算）
        QColor authorColor;   // 作者名色（按卡片背景明度现算）
        qreal height = 0.0;   // 计算后的卡片高度
    };
    ReplyCardData replyCard;

    // 【自定义】跳转定位闪烁高亮：timer 每帧翻转是否绘制高亮，播完自动停止
    QTimer* flashHighlightTimer = nullptr;
    int flashTicks = 0;
    bool flashOn = false;

private:
    QPointF contentOffset() const;
    void selectText(QTextCursor& cursor, const std::pair<int, int>& point);
    QColor textColor() const;

    QString text;
    QString rawText;
    QString selectedText;
    bool keepInMemory = false;
    bool elide = false;
    bool dirty = false;
    bool selectionHasFocus = true;
    int selectionEnd = -1;
    int selectionAnchor = -1;
    qreal ascent = 0.0;
    QFont defFont;
    TextType textType;
    QColor color;
    QColor customColor;
    QColor forceColor;
    bool contrastBackdrop = false;
    DocumentCache& documentCache;
    Settings& settings;
    QString defStyleSheet;
    Style& style;

    // 【自定义】长文本折叠状态
    bool foldable = false;   // 文本是否足够长需要折叠
    bool folded = true;      // 当前是否折叠中（默认折叠）
    qreal foldedHeight = 0.0; // 折叠时气泡内容区高度（不含 topLabel/replyCard/padding）
    qreal fullDocHeight = 0.0; // 完整文档高度
    QRectF readMoreBtnRect;  // "阅读全文/收起"按钮的场景坐标区域（点击检测用）
    static constexpr int FOLD_LINES = 20;  // 超过此行数则折叠
    static constexpr qreal READMORE_H = 24.0; // "阅读全文"按钮高度
    static constexpr qreal READMORE_PAD = 4.0; // 按钮上方间距

    // 【自定义】气泡消息送达状态
    DeliveryStatus deliveryStatus = DeliveryStatus::None;
};
