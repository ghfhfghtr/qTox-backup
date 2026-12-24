/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "chatline.h"
#include "chatmessage.h"

#include "src/core/icoreidhandler.h"
#include "src/core/toxpk.h"
#include "src/model/ichatlog.h"

#include <QDateTime>
#include <QGraphicsView>
#include <QMargins>
#include <QPixmap>
#include <QString>

#include <deque>
#include <functional>
#include <utility>

class QGraphicsScene;
class QGraphicsRectItem;
class QGraphicsEllipseItem;
class QMouseEvent;
class QPainter;
class QPushButton;
class QTimer;
class QVariantAnimation;
class ChatLineContent;
class ChatHistory;
class PagedHistoryLoader;
struct ToxFile;
class CoreFile;
class SmileyPack;
class Settings;
class Style;
class ChatLineStorage;
class IMessageBoxManager;
class ToxPk;
class QPixmap;

static const size_t DEF_NUM_MSG_TO_LOAD = 100;
class ChatWidget : public QGraphicsView
{
    Q_OBJECT
public:
    ChatWidget(IChatLog& chatLog_, const ICoreIdHandler& idHandler_, CoreFile* coreFile_,
               DocumentCache& documentCache, SmileyPack& smileyPack, Settings& settings,
               Style& style, IMessageBoxManager& messageBoxManager, QWidget* parent = nullptr);
    ~ChatWidget() override;

    void insertChatlines(std::map<ChatLogIdx, ChatLine::Ptr> chatLines);
    void clearSelection();
    void clear();
    /* 清空后重置所有指向消息行的引用（悬停行、锚点行）。
     * 与 ChatClear 组件同属"清空"语义，统一在此处理。 */
    void resetLineReferences();

    /* 【崩溃根治】历史被清空、索引归零后，重建整个视图场景。
     *
     * 清空会把索引游标归零（ChatLogIdx 体系即数据库累计条数，清库后即 0），
     * 而行容器仍按旧索引建立。清空后紧接着插入新消息，新旧索引就此错位；
     * 之后切回本会话渲染，会按新索引取到已失效的旧行对象而崩溃。
     *
     * 只清内容、留着旧坐标是不行的，必须整体重建让二者重新一致。 */
    void rebuildAfterHistoryReset();
    void copySelectedText(bool toSelectionBuffer = false) const;
    void setTypingNotificationVisible(bool visible);
    void setTypingNotificationName(const QString& displayName);
    void setTypingNotificationSender(const ToxPk& sender, const QString& displayName);
    void setTypingNotificationParticipants(const QVector<QPair<ToxPk, QString>>& peers);
    void scrollToLine(ChatLine::Ptr line);
    void selectAll();
    void fontChanged(const QFont& font);

    QString getSelectedText() const;
    QString selectedTextForCopy() const;
    QString selectionAuthor(const ChatLine::Ptr& line) const;
    // 菜单弹出前取得值快照：优先保留局部选区，无选区才取整条正文。
    QString messageTextForCopy(ChatLogIdx fallbackIdx) const;
    void copyText(const QString& text, bool toSelectionBuffer = false) const;

    bool isEmpty() const;
    bool hasTextToBeCopied() const;
    QAction* getCopyAction() const { return copyAction; }
    QAction* getSelectAllAction() const { return selectAllAction; }
    ChatLineContent* getContentFromGlobalPos(QPoint pos) const;
    ChatLine::Ptr getChatLineFromGlobalPos(QPoint pos) const;  // 从全局坐标获取所在行
    ChatLogIdx getIdxFromLine(const ChatLine::Ptr& line) const;  // 从行反查 ChatLogIdx

    // 【自定义】选择消息模式（Signal 风格）：进入后可逐条勾选消息，用于批量转发
    void setSelectingMessages(bool enabled);
    bool isSelectingMessages() const { return selectingMessages; }
    QList<ChatLogIdx> selectedMessages() const { return selectedMessageIdxs; }
    void clearMessageSelection();
    const uint repNameAfter = 5 * 60;

    void setColorizedNames(bool enable)
    {
        colorizeNames = enable;
    }
    void setAvatarProvider(std::function<QPixmap(const ToxPk&)> provider)
    {
        avatarProvider = std::move(provider);
    }
    void setBackgroundImage(const QString& path); /* 【自定义】设置聊天背景图片（空=用主题纯色） */
    void setGroupChat(bool group) { isGroupChat = group; }
    void reloadMessages();
    void refreshAvatars();
    void jumpToDate(QDate date);
    void jumpToIdx(ChatLogIdx idx);

    ChatLogIdx getRenderedStartIdx() const;
    ChatLogIdx getRenderedEndIdx() const;
    /* 【防跳动】对外入口：切换聊天强制定位到底部（场景矩形需要重算） */
    void scrollToBottom();

    /*
     * 【防跳动】内部入口
     * @param sceneRectStale 调用前是否尚未更新过场景矩形。
     *   commitRenderBatch 这类"刚重排完"的调用点已经更新过；再算一遍会让同一条消息
     *   把滚动条钉两次（实测日志中每条消息 scrollToBottom 连出 3 次），
     *   多余的那次重绘就是肉眼看到的一闪。此时传 false 直接钉底。
     */
    void scrollToBottom(bool sceneRectStale);

signals:
    void selectionChanged();
    void messageSelectionChanged();  // 【自定义】选择消息数量/状态变化
    void firstVisibleLineChanged(const ChatLine::Ptr& topLine);

    void dotsMenuRequested(QPoint pos);  // 【自定义】气泡三点按钮请求弹出精简菜单
    void bubbleQuickActionRequested(QPoint pos, int action);

    void messageNotFoundShow(SearchDirection direction);
    void renderFinished();
public slots:
    void forceRelayout();
    void reloadTheme();
    void updateMessageFont();

    void startSearch(const QString& phrase, const ParameterSearch& parameter);
    void onSearchUp(const QString& phrase, const ParameterSearch& parameter);
    void onSearchDown(const QString& phrase, const ParameterSearch& parameter);
    void handleSearchResult(SearchResult result, SearchDirection direction);
    void removeSearchPhrase();

private slots:
    void onSelectionTimerTimeout();
    void onWorkerTimeout();
    void onMultiClickTimeout();

    void onMessageUpdated(ChatLogIdx idx);
    void onItemRemoved(ChatLogIdx idx); // 阅后即燃：移除对应的UI渲染行

    /* ---- 分页加载：策略在 PagedHistoryLoader，桥接在 ChatLogPagingBridge ----
     * 本类只提供渲染层能力并转发事件，不含分页策略细节。
     * 供桥接层使用的访问器声明在下方 public 区（见「分页桥接访问器」）。 */
public:
    /* ---- 分页桥接访问器（供 ChatLogPagingBridge 使用）----
     * 集中声明，便于识别「哪些成员是为分页暴露的」。
     * 拆成两个忙碌查询而非一个聚合值：QTimer 在本头文件只有前向声明，
     * 桥接层无法自己调 isActive()。 */

    /// 供桥接层读取底层日志
    IChatLog& log() { return chatLog; }

    /// 整场重排 worker 是否在跑
    bool workerTimerBusy() const;

    /// 时间片渲染是否在跑
    bool renderSliceBusy() const;

    /// 视口左上角在场景坐标里的 y（距顶像素）
    qreal distanceFromTop() const;

    /// 摘掉被回收 idx 区间的渲染行（不复用 removeLines 的「窗外即返回」短路）
    void dropEvictedRenderedLines(ChatLogIdx begin, ChatLogIdx end);

    /**
     * @brief 把 [begin, end) 纳入渲染窗口
     * @note 分页装回历史后要调用，否则新行的渲染对象不会被创建
     */
    void renderMessages(ChatLogIdx begin, ChatLogIdx end);

    /**
     * @brief 是否还有渲染任务排队（含时间片与 worker 跨帧重排）
     * @note 桥接层据此推迟加载/回收，避免在布局中途增删行造成黑屏
     */
    bool hasPendingRender() const;

    /**
     * @brief 引用跳转兜底：逐页装回更早历史直到找到目标消息
     * @return true 表示目标已进入内存窗口
     * @note 分页加载后被引用的消息可能已被回收到数据库，
     *       这里按页装回，找到即停（上限 20 页，避免目标不存在时
     *       把整段历史拉进内存）。
     */
    bool ensureHistoryLoadedFor(const QString &messageId);

    /// 分页桥接层（未启用分页时为 nullptr）
    class ChatLogPagingBridge* pagingBridge() { return pagingBridge_; }

    void renderMessage(ChatLogIdx idx);
    void renderSliceTick();

    void setRenderedWindowStart(ChatLogIdx begin);
    void setRenderedWindowEnd(ChatLogIdx end);

    void onRenderFinished();
    void onScrollValueChanged(int value);
    void onScrollRangeChanged(int min, int max);
    void updateBackToBottomButton(); /* 【自定义】回到最新按钮：定位右下角并据滚动位置显隐 */

protected:
    QRectF calculateSceneRect() const;
    QRect getVisibleRect() const;
    ChatLineContent* getContentFromPos(QPointF scenePos) const;

    void layout(int start, int end, qreal width);
    bool isOverSelection(QPointF scenePos) const;
    bool stickToBottom() const;
    // 【修复收消息不回到底部】距底部 <= 1/3 视口高(下限 60px)。与
    // updateBackToBottomButton() 同一口径, 取代原先精确相等的 value == maximum 判定。
    bool isNearBottom() const;

    qreal useableWidth() const;

    void updateSceneRect();
    void checkVisibility();
    // relayoutFromTop=true：必须从第一条重新排（如窗口宽度变化、向前插入历史、行被重建）；
    // false：只是尾部追加，让正在跑的布局过程接着排完即可。
    void startResizeWorker(bool relayoutFromTop = false, size_t firstDirtyIndex = 0);
    // 布局重排后按"锚点行位移量"复位视口，保证用户正在看的内容不跑偏。
    void restoreViewportAroundAnchor(const ChatLine::Ptr& anchor, qreal oldAnchorTop);

    void updateBackgroundBrush(); /* 【自定义】根据背景图是否存在更新 QGraphicsView 背景 */

    void mouseDoubleClickEvent(QMouseEvent* ev) final;
    void mousePressEvent(QMouseEvent* ev) final;
    void mouseReleaseEvent(QMouseEvent* ev) final;
    void mouseMoveEvent(QMouseEvent* ev) final;
    bool eventFilter(QObject* object, QEvent* event) override; /* 【自定义】滚动条中文右键菜单 */
    void scrollContentsBy(int dx, int dy) final;
    void resizeEvent(QResizeEvent* ev) final;
    void showEvent(QShowEvent* event) final;
    void hideEvent(QHideEvent* event) final;
    void drawBackground(QPainter* painter, const QRectF& rect) override; /* 【自定义】绘制聊天背景图片 */
    void focusInEvent(QFocusEvent* ev) final;
    void focusOutEvent(QFocusEvent* ev) final;
    void wheelEvent(QWheelEvent* event) final;
    void leaveEvent(QEvent* event) final;
    void keyPressEvent(QKeyEvent* event) final;
    bool event(QEvent* event) override;

    void updateMultiSelectionRect();
    void updateTypingNotification();
    void refreshTypingAvatar();
    void updateBusyNotification();

    ChatLine::Ptr findLineByPosY(qreal yPos) const;

    void removeLines(ChatLogIdx begin, ChatLogIdx end, bool relayout = true);

protected:
    virtual bool isActiveFileTransfer(ChatLine::Ptr l);

private:
    void retranslateUi();
    void handleMultiClickEvent();
    void updateDragSelection(const QPointF& scenePos);
    void updateActionButtonsVisibility();
    void setLineActionButtonsVisible(ChatLine* line, bool visible);
    void moveSelectionRectUpIfSelected(int offset);
    void moveSelectionRectDownIfSelected(int offset);
    void movePreciseSelectionDown(int offset);
    void movePreciseSelectionUp(int offset);
    void moveMultiSelectionUp(int offset);
    void moveMultiSelectionDown(int offset);
    void setTypingNotification();

    void toggleMessageSelectAt(const QPointF& scenePos, bool shiftPressed = false);  // 【自定义】选择消息模式：点选/取消一条，支持Shift范围选择
    void updateMessageSelectionBars();                     // 【自定义】刷新选中消息的高亮竖条/勾选圆圈
    bool isBubbleLayout() const;                           // 【自定义】当前是否为高级气泡模式

    void handleReplyCardClick(const QPointF& scenePos);    // 【自定义】点击引用卡片：跳转到被引用消息
    ChatLogIdx findIdxByMessageId(const QString& messageId) const;  // 全局反查 messageId 所在行

    void renderItem(const ChatLogItem& item, bool hideName, bool colorizeNames_,
                    ChatLine::Ptr& chatMessage);
    void renderFile(QString displayName, ToxFile file, bool isSelf, QDateTime timestamp,
                    ChatLine::Ptr& chatMessage, const QPixmap& senderAvatar);
    void insertChatlinesPartial(std::map<ChatLogIdx, ChatLine::Ptr> chatLines);
    void requestLayoutFrom(int index);
    bool trimRenderedWindow();
    void settleGroupViewport();
    void commitRenderBatch(const ChatLine::Ptr& anchor, qreal oldAnchorTop,
                           bool geometryChanged = false);
    void emitRenderFinishedIfIdle();
    bool needsToHideName(ChatLogIdx idx, bool prevIdxRendered) const;
    bool shouldRenderMessage(ChatLogIdx idx) const;
    void disableSearchText();

private:
    enum class SelectionMode
    {
        None,
        Precise,
        Multi,
    };

    enum class AutoScrollDirection
    {
        NoDirection,
        Up,
        Down,
    };

    QAction* copyAction = nullptr;
    QAction* selectAllAction = nullptr;
    QGraphicsScene* scene = nullptr;
    QGraphicsScene* busyScene = nullptr;
    QPushButton* backToBottomBtn = nullptr;  /* 【自定义】回到最新按钮 */
    QList<ChatLine::Ptr> visibleLines;
    ChatLine::Ptr typingNotification;
    QVector<QPair<ToxPk, QString>> typingPeers;
    ToxPk typingSender;
    bool typingNotificationVisible = false;
    qreal typingReserveProgress = 0.0;
    QVariantAnimation* typingReserveAnimation = nullptr;
    ChatLine::Ptr busyNotification;

    // selection

    // For the time being we store these selection indexes as ChatLine::Ptrs. In
    // order to do multi-selection we do an O(n) search in the chatline storage
    // to determine the index. This is inefficient but correct with the moving
    // window of storage. If this proves to cause performance issues we can move
    // this responsibility into ChatlineStorage and have it coordinate the
    // shifting of indexes
    ChatLine::Ptr selClickedRow; // These 4 are only valid while selectionMode != None
    int selClickedCol = -1;
    ChatLine::Ptr selFirstRow;
    ChatLine::Ptr selLastRow;
    QColor selectionRectColor;
    SelectionMode selectionMode = SelectionMode::None;
    QPointF clickPos;
    QGraphicsRectItem* selGraphItem = nullptr;
    QTimer* selectionTimer = nullptr;
    QTimer* workerTimer = nullptr;
    QTimer* multiClickTimer = nullptr;
    AutoScrollDirection selectionScrollDir = AutoScrollDirection::NoDirection;
    int clickCount = 0;
    QPoint lastClickPos;
    Qt::MouseButton lastClickButton;

    // 【自定义】选择消息模式（Signal 风格多选）
    bool selectingMessages = false;
    QList<ChatLogIdx> selectedMessageIdxs;
    QList<QGraphicsRectItem*> selectionBarItems;
    QList<QGraphicsEllipseItem*> selectionDotItems;  // 【自定义】气泡模式下的勾选圆圈
    qreal messageSelectIndent = 40.0;                 // 选择模式下气泡整体左缩进宽度（给圆圈留空间）

    // 时间片渲染：把一次大段渲染拆成若干小片，由定时器逐片驱动，
    // 每片之间把控制权交还事件循环，避免长聊天一次性构建卡死界面与栈溢出。
    struct RenderJob
    {
        ChatLogIdx begin;
        ChatLogIdx end;
        ChatLogIdx cursor;
    };
    QTimer* renderSliceTimer = nullptr;
    std::deque<RenderJob> renderJobQueue;
    bool stickBottomAfterRender = false;
    bool viewportSettlementPending = false;
    bool updatingSceneRect = false;
    bool expandingWindow = false;
    // 一批更新只保留最早需要排版的行，文字、文件和状态更新共用此入口。
    int pendingLayoutStart = -1;
    ChatLogIdx lastObservedNextIdx{0};

    // 【修复闪屏·省掉无谓重绘】已渲染行的"内容指纹"。
    // 指纹不变说明这条消息的内容、状态、折叠状态都没变，重绘它没有任何意义，
    // 却要付出"取一次头像（可能是一次失败的文件打开）+ 走一遍排版"的代价。
    // 群聊里发一条消息会连带把同一发言人的多条消息重新排一遍，
    // 头像反复读取失败还会拖慢事件循环，肉眼可见地闪。
    // 指纹变化的行照常重绘；整表重绘（reloadMessages/clear）时清空。
    std::map<ChatLogIdx, quint64> renderedItemSignature;
    // 计算一行消息的"内容指纹"：发送者 + 显示名 + 状态 + 正文 + 时间 + 折叠状态。
    quint64 itemSignature(const ChatLogItem& item, bool hideName) const;

    // 【诊断】发消息时聊天区闪一下的定位埋点（临时，确认根因后整段删除）
    int flickEventId = 0;    // 每次"追加消息"事件自增，用于把一轮里的日志归组
    int flickSceneRectCalls = 0;  // 本轮内 updateSceneRect() 被调用次数
    int flickWorkerTicks = 0;     // 本轮 resize worker 跑了多少帧（>1 就是跨帧重排，会闪）
    int flickWorkerLines = 0;     // 本轮 resize worker 一共排了多少行
    qreal lastLayoutWidth = -1.0;  // 各行上次实际排版所用的行宽；行宽没变就不需要重排

    /* 【修复·连续三次整场重排】当前这轮整场重排所使用的行宽。
     * worker 未在跑时为 -1。
     *
     * 为什么需要它：日志实测进会话瞬间连续三次触发整场重排
     *     -1 -> 801 / -1 -> 811 / 811 -> 811
     * 第三次两边完全相等却仍重排，原因是上一轮重排尚未跑完，
     * lastLayoutWidth 还是过期值，拿它做比较必然判成"变了"。
     * 用"本轮重排实际使用的行宽"作基准，就能识别出
     * "这次 resize 没有带来新变化"，从而跳过。
     */
    qreal workerLayoutWidth = -1.0;

    // worker vars
    size_t workerLastIndex = 0;
    size_t workerStartIndex = 0;  // 本轮 worker 的起始下标（脏行起点）
    int workerTickCount = 0;      // 本轮 worker 已跑帧数，用于诊断
    bool stbLocked = true;
    // 【自定义】粘底请求：切换聊天/新消息/点按钮/到达底部时 true，用户主动向上滚动即 false。
    // 代替"当前 value==maximum"的脆弱推断，防止 resize worker 完成时因快照误判而跳到历史顶部。
    bool stickToBottomRequested = true;
    ChatLine::Ptr workerAnchorLine;
    qreal workerAnchorTop = 0.0;  // 布局过程开始时锚点行的 y，作为视口位移的基准

    // 【防跳动】视口高度的程序化变化补偿。
    // 输入框增高/分隔条拖动/消息区重新可见都会只改视口高度而不改滚动条范围，
    // 于是 distToBottom 凭空出现一个固定差值（实测恒为 75px = 输入框高度）。
    // 这个差值不是用户滚动，若据此解除粘底，视图就会被反复"拽到底部又弹回"，
    // 表现为消息区忽闪跳动、历史消息突然窜进屏幕。
    // 记录最近一次视口高度变化量，粘底判定时把它从 distToBottom 里扣掉。
    int lastViewportHeightDelta = 0;
    bool viewportHeightChanging = false;  // 本轮 resizeEvent 是否由视口高度变化引起

    // 【防塌陷】前缀坐标可信范围。
    // layout(start, ...) 从第 start-1 行已有的位置接着往下排，因此 start 之前的行
    // 必须在「当前行宽」下坐标正确，整场重排才可以从中途起步。
    // 记录 [0, layoutPrefixValidCount) 这些行在 layoutPrefixValidWidth 下可信；
    // 行宽一变即整体失效（宽度变了前面的坐标就是错的），只有 start==0 的整场重排
    // 能重新建立。
    // 没有这道校验时，"重排起点收敛到视口"会在聊天切换 / 输入框变高触发的整场
    // 重排里拿到失效前缀：第 start-1 行坐标仍是 (0,0)，于是整段历史被压到 y≈0，
    // 场景高度从 5634 塌成 53、滚动条 max 变成 0 —— 既忽闪又完全滚不动。
    size_t layoutPrefixValidCount = 0;
    qreal layoutPrefixValidWidth = -1.0;

    // layout
    QMargins margins = QMargins(0, 10, 8, 14);
    qreal lineSpacing = 5.0;

    IChatLog& chatLog;
    bool colorizeNames = false;
    uint32_t layoutGeneration = 0;
    SearchPos searchPos;
    const ICoreIdHandler& idHandler;
    CoreFile* coreFile;
    bool scrollMonitoringEnabled = true;

    /* ---- 分页加载状态 ----
     * 策略在 PagedHistoryLoader，桥接在 ChatLogPagingBridge；
     * 本类只持有它们并把事件转发过去。pagingBridge_ 为 nullptr 表示
     * 该会话不支持分页（纯内存会话），此时整体退化为旧的全量渲染行为。 */
    PagedHistoryLoader* pagedLoader_ = nullptr;
    class ChatLogPagingBridge* pagingBridge_ = nullptr;
    std::function<QPixmap(const ToxPk&)> avatarProvider;

    std::unique_ptr<ChatLineStorage> chatLineStorage;

    std::vector<std::function<void(void)>> renderCompletionFns;
    DocumentCache& documentCache;
    SmileyPack& smileyPack;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;

    ChatLine::Ptr hoveredLine;
#ifdef Q_OS_ANDROID
    QTimer* mobileLongPress=nullptr;
    QPoint mobilePressPosition;
    bool mobileTextGesture=false;
    bool mobileGestureMoved=false;
#endif


    // 【自定义】聊天背景图片（空路径 = 用主题纯色）
    QString backgroundImagePath;
    QPixmap backgroundPixmap;
    bool isGroupChat = false;

public:
    const QPixmap& getBackgroundPixmap() const { return backgroundPixmap; }

    /// 【自定义】让位模式：背景图改由外层容器绘制，本控件只画消息内容。
    /// 消息区上下还有时间线表头(dateInfo)与输入框上沿，它们在 ChatWidget 之外，
    /// 由 GenericChatForm 统一绘制背景，才能上下连成一片不留白。
    void setBackgroundDeferToParent(bool defer)
    {
        backgroundDeferToParent = defer;
        if (defer) {
            setBackgroundBrush(Qt::NoBrush);
            // 【修复深色主题消息区空白】QGraphicsView 本体与 viewport 是两层，
            // 只让 viewport 透明不够：视图本体仍会刷主题底色（深色主题即纯黑），
            // 正好盖住下方的背景覆盖层，表现为「表头和输入框有背景、中间消息区空白」。
            setAttribute(Qt::WA_NoSystemBackground, true);
            setAttribute(Qt::WA_TranslucentBackground, true);
            setAutoFillBackground(false);
            viewport()->setAttribute(Qt::WA_NoSystemBackground, true);
            viewport()->setAttribute(Qt::WA_TranslucentBackground, true);
            viewport()->setAutoFillBackground(false);
            // 兜底：主题样式表若给视图刷了背景，强制透明
            setStyleSheet(QStringLiteral("QAbstractScrollArea, QAbstractItemView"
                                         " { background: transparent; border: none; }"));
            update();
        }
    }
    bool isBackgroundDeferred() const { return backgroundDeferToParent; }

    /// 重新应用当前背景设置（换主题后样式表会重置背景画刷，需显式刷新）
    void refreshBackground();

private:
    bool backgroundDeferToParent = false;
};
