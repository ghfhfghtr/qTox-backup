#include "src/model/voicemessagerecall.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chatwidget.h"
#include "content/typingindicator.h"

/* 不引入 windows.h：它的宏会与本文件里的消息类型常量冲突。 */

#include "chatlinecontent.h"
#include "chatlinecontentproxy.h"
#include "chatmessage.h"

#include "content/filetransferwidget.h"
#include "content/replybutton.h"
#include "content/text.h"
#include "content/threedotsbutton.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilescroll.h"
#include <QScroller>
#endif
#include "content/voicemessageplayer.h"
#include "src/chatlog/chatlinestorage.h"
#include "src/chatlog/chatlogpagingbridge.h"
#include "src/chatlog/pagedhistoryloader.h"
#include "src/core/core.h"
#include "src/model/chathistory.h"
#include "src/net/friendcontrolprotocol.h"
#include "src/persistence/settings.h"
#include "src/persistence/errorlogpath.h"
#include "src/widget/style.h"
#include "src/widget/translator.h"
#include "src/widget/tool/identicon.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QDebug>
#include <QElapsedTimer>
#include <QIcon>
#include <QMap>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QTimer>
#include <QVariantAnimation>
#include <QEasingCurve>
#include <QUrl>
#include "src/platform/crashdiagnostics.h"

// crashdiagnostics.h 会拉进 windows.h，而 windows.h 把 ERROR 定义成 0，
// 导致下面的 ChatMessage::ERROR 被展开成 ChatMessage::0 而编译失败。
// 只在本编译单元取消该宏，不影响其他 Win32 调用。
#ifdef ERROR
#undef ERROR
#endif

#include <algorithm>
#include <cassert>
#include <iterator>
#include <utility>
#include <vector>

namespace {

// 时间片渲染：每个时间片最多构建多少条消息。越小越流畅，开销越大。
/**
 * 首次进入会话时每帧渲染多少行。
 *
 * 【修复·进入会话消息区闪一下】
 * 原先固定 40 行/帧。实测进一个约 800 行的会话要跑 20 帧、
 * 历时 260 毫秒，日志里能清楚看到 renderSlice 连续四次把
 * cursor 从 706 推到 786 再推到 commitRenderBatch。
 *
 * 也就是说：这段时间里消息区是空的、或只显示了一部分，
 * 用户看到的就是"内容一点点长出来"的那一下闪动。
 *
 * 分片本身是为了不让单次渲染卡住界面（翻页时确实需要），
 * 但**首次进入**的排版量是有界的（一个会话最多几千行），
 * 一次做完反而更快、也不会闪。
 * 因此这里取较大的窗口值，翻页等场景仍受各自的节流保护。
 */
constexpr int DEF_INITIAL_RENDER_WINDOW = 600;

ChatMessage::Ptr createDateMessage(QDateTime timestamp, DocumentCache& documentCache,
                                   Settings& settings, Style& style)
{
    const auto date = timestamp.date();
    auto dateText = date.toString(settings.getDateFormat());
    auto message = ChatMessage::createChatInfoMessage(dateText, ChatMessage::INFO, QDateTime(),
                                                     documentCache, settings, style);
    const int column = settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble ? 0 : 1;
    if (auto* text = dynamic_cast<Text*>(message->getContent(column)))
        text->setContrastBackdrop(true);
    return message;
}

ChatMessage::Ptr createMessage(const QString& displayName, bool isSelf, bool colorizeNames,
                               const ChatLogMessage& chatLogMessage, DocumentCache& documentCache,
                               SmileyPack& smileyPack, Settings& settings, Style& style,
                               const QPixmap& senderAvatar, bool showSenderInfo = true,
                               bool bubbleTopLabel = true, bool reserveAvatarSpace = false)
{
    auto messageType = chatLogMessage.message.isAction ? ChatMessage::MessageType::ACTION
                                                       : ChatMessage::MessageType::NORMAL;

    const bool bSelfMentioned =
        std::any_of(chatLogMessage.message.metadata.begin(), chatLogMessage.message.metadata.end(),
                    [](const MessageMetadata& metadata) {
                        return metadata.type == MessageMetadataType::selfMention;
                    });

    if (bSelfMentioned) {
        messageType = ChatMessage::MessageType::ALERT;
    }

    const auto timestamp = chatLogMessage.message.timestamp;
    auto ptr = ChatMessage::createChatMessage(displayName, chatLogMessage.message.content, messageType,
                                              isSelf, chatLogMessage.state, timestamp, documentCache,
                                              smileyPack, settings, style, colorizeNames, senderAvatar,
                                              chatLogMessage.message.isRead,
                                              chatLogMessage.message.replyContent,
                                              chatLogMessage.message.replySenderName,
                                              chatLogMessage.message.replyToId,
                                              showSenderInfo,
                                              bubbleTopLabel,
                                              reserveAvatarSpace,
                                              chatLogMessage.message.reactions);
    if (ptr) ptr->setReactions(chatLogMessage.message.reactions);
    return ptr;
}

void renderMessageRaw(const QString& displayName, bool isSelf, bool colorizeNames,
                      const ChatLogMessage& chatLogMessage, ChatLine::Ptr& chatLine,
                      DocumentCache& documentCache, SmileyPack& smileyPack, Settings& settings,
                      Style& style, const QPixmap& senderAvatar, bool showSenderInfo = true,
                      bool bubbleTopLabel = true, bool reserveAvatarSpace = false)
{
    // 【自定义修改】用 dynamic_cast 防御性转换，避免撤回消息等场景类型不匹配导致崩溃
    ChatMessage* chatMessage = nullptr;
    if (chatLine != nullptr) {
        chatMessage = dynamic_cast<ChatMessage*>(chatLine.get());
    }

    // itemUpdated 时是否需要整行重建。
    //
    // 【修复打对勾忽闪】原先这里对任何 itemUpdated 都强制重建整行，
    // 于是"发送中 -> 已送达"只是打个对勾，却把整条消息（含长文本）重新
    // 布局一遍：旧行先被丢弃、新行尚未排版，视口里那一帧什么都画不出来 ——
    // 长文越明显，表现为"打对勾的瞬间整条消息闪一下"。
    //
    // 现在区分两类更新：
    //   1) 纯状态变化（pending -> complete / broken）：内容没变，走
    //      markAsDelivered / markAsBroken 原地更新图标与时间列，不重建。
    //   2) 内容真的变了（编辑、撤回、回复元数据）：仍然整行重建。
    // 判定依据取自 ChatLogMessage 自身的字段，不靠猜测。
    const auto& msg = chatLogMessage.message;
    const bool reactionsChanged = chatMessage != nullptr
        ? (chatMessage->getReactions() != msg.reactions)
        : !msg.reactions.isEmpty();
    const bool contentChanged = msg.isEdited || chatLogMessage.state == MessageState::recalled
                                || reactionsChanged;

    // 已经拿到的旧行：仅在内容未变时复用，避免无谓重排
    bool keepExisting = false;
    if (!contentChanged && chatMessage != nullptr) {
        // 状态是否真的从"未送达"变成了"已送达/失败"
        const auto oldState = chatMessage->getMessageState();
        const bool stateAdvanced = (oldState != chatLogMessage.state)
                                   && (chatLogMessage.state == MessageState::complete
                                       || chatLogMessage.state == MessageState::broken);
        // 只有在"送达标记尚未生效"时才原地更新；已经打过对勾的重复通知直接忽略
        if (stateAdvanced) {
            if (chatLogMessage.state == MessageState::complete) {
                chatMessage->markAsDelivered(msg.timestamp);
            } else {
                chatMessage->markAsBroken();
            }
            chatMessage->setMessageState(chatLogMessage.state);
            keepExisting = true;
        } else if (oldState == chatLogMessage.state) {
            // 状态没变 —— 说明只是同一状态下的重复通知，什么都不用做
            keepExisting = true;
        }
    }

    if (!keepExisting) {
        chatLine = nullptr;
        chatMessage = nullptr;
    }

    chatLine = keepExisting ? chatLine
                            : createMessage(displayName, isSelf, colorizeNames, chatLogMessage,
                                            documentCache, smileyPack, settings, style,
                                            senderAvatar, showSenderInfo, bubbleTopLabel,
                                            reserveAvatarSpace);
    // 【自定义修改】类型不匹配时强制重建整行，防止静态转换导致崩溃
    if (chatLine != nullptr && dynamic_cast<ChatMessage*>(chatLine.get()) == nullptr) {
        chatLine = nullptr;
    }
    chatMessage = dynamic_cast<ChatMessage*>(chatLine.get());
    if (chatMessage != nullptr) {
        if (chatLogMessage.state == MessageState::complete) {
            chatMessage->markAsDelivered(chatLogMessage.message.timestamp);
        } else if (chatLogMessage.state == MessageState::broken) {
            chatMessage->markAsBroken();
        }
        if (chatLogMessage.message.isEdited) {
            chatMessage->markAsEdited();
        }
        if (chatLogMessage.state == MessageState::recalled) {
            chatMessage->markAsRecalled(displayName, isSelf);
        }
        chatMessage->setMessageState(chatLogMessage.state);
    }
}

/**
 * @return Chat message message type (info/warning) for the given system message
 * @param[in] systemMessage
 */
ChatMessage::SystemMessageType getChatMessageType(const SystemMessage& systemMessage)
{
    switch (systemMessage.messageType) {
    case SystemMessageType::fileSendFailed:
    case SystemMessageType::messageSendFailed:
    case SystemMessageType::unexpectedCallEnd:
    case SystemMessageType::userWentOffline:
        return ChatMessage::ERROR;
    case SystemMessageType::userJoinedConference:
    case SystemMessageType::userLeftConference:
    case SystemMessageType::peerNameChanged:
    case SystemMessageType::peerStateChange:
    case SystemMessageType::titleChanged:
    case SystemMessageType::cleared:
    case SystemMessageType::outgoingCall:
    case SystemMessageType::incomingCall:
    case SystemMessageType::callEnd:
    case SystemMessageType::selfJoinedConference:
    case SystemMessageType::selfLeftConference:
    case SystemMessageType::voiceRecordStarted:   // <-- 录音开始用信息图标
    case SystemMessageType::voiceRecordFinished:  // <-- 录音结束用信息图标
        return ChatMessage::INFO;
    case SystemMessageType::voiceRecordFailed:     // <-- 录音失败用错误图标
    case SystemMessageType::voiceRecordCancelled:  // <-- 取消录制用错误图标（红色）
        return ChatMessage::ERROR;
    }

    return ChatMessage::INFO;
}

ChatLogIdx firstItemAfterDate(QDate date, const IChatLog& chatLog)
{
    auto idxs = chatLog.getDateIdxs(date, 1);
    if (!idxs.empty()) {
        return idxs[0].idx;
    }
    return chatLog.getNextIdx();
}

/**
 * @brief Applies a function for each line in between first and last in storage.
 *
 * @note Undefined behavior if first appears after last
 * @note If first or last is not seen in storage it is assumed that they point
 * to elements past the edge of our rendered storage. We will iterate from the
 * beginning or to the end in these cases
 */
template <typename Fn>
void forEachLineIn(ChatLine::Ptr first, ChatLine::Ptr last, ChatLineStorage& storage, Fn f)
{
    auto startIt = storage.find(first);

    if (startIt == storage.end()) {
        startIt = storage.begin();
    }

    auto endIt = storage.find(last);
    if (endIt != storage.end()) {
        endIt++;
    }

    for (auto it = startIt; it != endIt; ++it) {
        f(*it);
    }
}

/**
 * @brief Helper function to add an offset ot a ChatLogIdx without going
 * outside the bounds of the associated chat log
 */
ChatLogIdx clampedAdd(ChatLogIdx idx, int val, IChatLog& chatLog)
{
    if (val < 0) {
        const auto distToEnd = idx - chatLog.getFirstIdx();
        if (static_cast<size_t>(std::abs(val)) > distToEnd) {
            return chatLog.getFirstIdx();
        }

        return idx - std::abs(val);
    }
    const auto distToEnd = chatLog.getNextIdx() - idx;
    if (static_cast<size_t>(val) > distToEnd) {
        return chatLog.getNextIdx();
    }

    return idx + val;
}

} // namespace


ChatWidget::ChatWidget(IChatLog& chatLog_, const ICoreIdHandler& idHandler_, CoreFile* coreFile_,
                       DocumentCache& documentCache_, SmileyPack& smileyPack_, Settings& settings_,
                       Style& style_, IMessageBoxManager& messageBoxManager_, QWidget* parent)
    : QGraphicsView(parent)
    , selectionRectColor{style_.selectionColors().overlay}
    , chatLog(chatLog_)
    , idHandler(idHandler_)
    , coreFile(coreFile_)
    , chatLineStorage(new ChatLineStorage())
    , documentCache(documentCache_)
    , smileyPack{smileyPack_}
    , settings(settings_)
    , style{style_}
    , messageBoxManager{messageBoxManager_}
{
    // Create the scene
    busyScene = new QGraphicsScene(this);
    scene = new QGraphicsScene(this);
    scene->setItemIndexMethod(QGraphicsScene::BspTreeIndex);
    setScene(scene);

    busyNotification = ChatMessage::createBusyNotification(documentCache, settings, style);
    busyNotification->addToScene(busyScene);
    busyNotification->visibilityChanged(true);

    // Cfg.
    setInteractive(true);
    setAcceptDrops(false);
    if (viewport()) {
        viewport()->setAcceptDrops(false);
    }
    setAlignment(Qt::AlignTop | Qt::AlignLeft);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setDragMode(QGraphicsView::NoDrag);
    setViewportUpdateMode(MinimalViewportUpdate);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setFrameShape(QFrame::NoFrame);
    setViewportMargins(0, 0, 0, 0);
    setContentsMargins(0, 0, 0, 0);
    setBackgroundBrush(QBrush(style.getColor(Style::ColorPalette::GroundBase), Qt::SolidPattern));

    // The selection rect for multi-line selection
    selGraphItem = scene->addRect(0, 0, 0, 0, QPen(Qt::NoPen), selectionRectColor);
    selGraphItem->setZValue(-1.0); // behind all other items

    // copy action (ie. Ctrl+C)
    copyAction = new QAction(this);
    copyAction->setIcon(style.menuIcon(QStringLiteral("edit-copy"),
                                       QIcon(QStringLiteral(":/themes/default/chatForm/menuEdit.svg"))));
    copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setEnabled(false);
    connect(copyAction, &QAction::triggered, this, [this]() { copySelectedText(); });
    addAction(copyAction);

    // Ctrl+Insert shortcut
    auto* copyCtrlInsShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Insert), this);
    connect(copyCtrlInsShortcut, &QShortcut::activated, this, [this]() { copySelectedText(); });

    // select all action
    selectAllAction = new QAction(this);
    selectAllAction->setIcon(style.menuIcon(QStringLiteral("edit-select-all"),
                                            QIcon(QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg"))));
    connect(selectAllAction, &QAction::triggered, this, [this]() { selectAll(); });
    addAction(selectAllAction);
    auto* selectAllShortcut = new QShortcut(QKeySequence::SelectAll, this);
    connect(selectAllShortcut, &QShortcut::activated, this, [this]() { selectAll(); });

    // This timer is used to scroll the view while the user is
    // moving the mouse past the top/bottom edge of the widget while selecting.
    selectionTimer = new QTimer(this);
    selectionTimer->setInterval(1000 / 30);
    selectionTimer->setSingleShot(false);
    selectionTimer->start();
    connect(selectionTimer, &QTimer::timeout, this, &ChatWidget::onSelectionTimerTimeout);

    // Background worker
    // Updates the layout of all chat-lines after a resize
    workerTimer = new QTimer(this);
    workerTimer->setSingleShot(false);
    workerTimer->setInterval(5);
    connect(workerTimer, &QTimer::timeout, this, &ChatWidget::onWorkerTimeout);

    // This timer is used to detect multiple clicks
    multiClickTimer = new QTimer(this);
    multiClickTimer->setSingleShot(true);
    multiClickTimer->setInterval(QApplication::doubleClickInterval());
    connect(multiClickTimer, &QTimer::timeout, this, &ChatWidget::onMultiClickTimeout);

    // 时间片渲染驱动：每触发一次只构建一小片消息，然后把控制权交还事件循环
    renderSliceTimer = new QTimer(this);
    renderSliceTimer->setSingleShot(true);
    renderSliceTimer->setInterval(0);
    connect(renderSliceTimer, &QTimer::timeout, this, &ChatWidget::renderSliceTick);

    // selection
    connect(this, &ChatWidget::selectionChanged, this, [this]() {
        copyAction->setEnabled(hasTextToBeCopied());
        copySelectedText(true);
    });

    // 【自定义】气泡模式消息选择也启用复制按钮
    connect(this, &ChatWidget::messageSelectionChanged, this, [this]() {
        copyAction->setEnabled(!selectedMessageIdxs.isEmpty());
    });

    style.connectThemeReload(this, [this] { reloadTheme(); });
    connect(&settings, &Settings::chatMessageFontSizeChanged, this, &ChatWidget::updateMessageFont);

    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);

    connect(this, &ChatWidget::renderFinished, this, &ChatWidget::onRenderFinished);
    lastObservedNextIdx = chatLog_.getNextIdx();
    connect(&chatLog_, &IChatLog::itemUpdated, this, &ChatWidget::onMessageUpdated);
    connect(&chatLog_, &IChatLog::itemRemoved, this, &ChatWidget::onItemRemoved); // 阅后即焚：消息被移除时同步清除UI
    CRASH_DIAG_LOG("ChatWidget ctor: start");

    /* ====================================================================
     * 分页加载接线
     *
     * 通过 IChatLog::supportsPagedHistory() 查询能力，而不是
     * dynamic_cast<ChatHistory*>。原因：dynamic_cast 会让测试里的
     * MockChatLog 永远探测失败，分页代码在测试中一行都跑不到 ——
     * 改用能力查询后，测试桩可声明自己有分页能力，从而真正覆盖这条路径。
     *
     * 取数统一走 IChatLog::loadOlderMessages()，ChatWidget 不再依赖
     * ChatHistory 具体类型（少一处编译期耦合）。
     * 探测失败（纯内存会话）就整个分页功能不启用，退化为旧的全量行为。
     * ==================================================================== */
    if (chatLog.supportsPagedHistory()) {
        /* 分页策略与桥接都独立成组件，本类只持有它们并转发事件：
         *   PagedHistoryLoader  决定「窗口多大 / 何时加载 / 何时回收」
         *   ChatLogPagingBridge 把策略事件翻译成本类的渲染动作
         * 这样 ChatWidget 里不再堆放分页策略细节。 */
        pagedLoader_ = new PagedHistoryLoader(PagedHistoryLoader::Config{}, this);
        pagedLoader_->attach(&chatLog);
        pagingBridge_ = new ChatLogPagingBridge(this, pagedLoader_, this);

        qDebug().nospace() << "[ChatFlicker] 分页加载已启用, 窗口上限"
                           << pagedLoader_->config().maxWindowRows
                           << "条, 单页" << pagedLoader_->config().pageSize << "条";
    } else {
        pagedLoader_ = nullptr;
        pagingBridge_ = nullptr;
        qDebug() << "[ChatFlicker] 该日志不支持分页加载, 保持全量渲染";
    }
    CRASH_DIAG_LOG("ChatWidget ctor: paging ready");

    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, &ChatWidget::onScrollValueChanged);
    connect(verticalScrollBar(), &QScrollBar::rangeChanged, this, &ChatWidget::onScrollRangeChanged);
#ifdef Q_OS_ANDROID
    connect(QScroller::scroller(viewport()), &QScroller::stateChanged, this, [this](QScroller::State state) {
        if (state == QScroller::Dragging) {
            stickToBottomRequested = false;
            stbLocked = false;
        } else if (state == QScroller::Inactive && verticalScrollBar()->value() >= verticalScrollBar()->maximum() - 8) {
            stickToBottomRequested = true;
            stbLocked = true;
        }
    });
#endif
    // 【自定义】拦截滚动条右键菜单，自实现中文菜单（无 Qt 翻译文件时 Qt 内置菜单为英文）
    verticalScrollBar()->installEventFilter(this);

    // 【自定义】回到最新按钮：右下角绿色圆底 + 白色向下双箭头 SVG，离开底部时显示，点击回到底部后隐藏
    backToBottomBtn = new QPushButton(this);
    backToBottomBtn->setObjectName(QStringLiteral("chatBackToLatestButton"));
    backToBottomBtn->setAccessibleName(tr("回到最新消息"));
    backToBottomBtn->setFixedSize(30, 30);
    backToBottomBtn->setCursor(Qt::PointingHandCursor);
    const QColor backGreen = style.controlAccent(Style::ColorPalette::TransferGood);
    backToBottomBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; border: none; border-radius: 15px;"
        " min-width: 30px; max-width: 30px; min-height: 30px; max-height: 30px; }"
        "QPushButton:hover { background-color: %2; border: none; border-radius: 15px; }"
    ).arg(backGreen.name(), backGreen.darker(115).name()));
    backToBottomBtn->setIcon(QIcon(QStringLiteral(":/img/back_to_bottom.svg")));
    backToBottomBtn->setIconSize(QSize(18, 18));
    backToBottomBtn->hide();
    backToBottomBtn->raise();
    connect(backToBottomBtn, &QPushButton::clicked, this, [this]() {
        backToBottomBtn->hide();
        scrollToBottom();
    });
    reloadTheme();
    updateBackToBottomButton();

    auto firstChatLogIdx =
        clampedAdd(chatLog_.getNextIdx(), -settings.getChatMaxWindowSize(), chatLog_);
    updateSceneRect();
    CRASH_DIAG_LOG("ChatWidget ctor: before renderMessages");
    renderMessages(firstChatLogIdx, chatLog_.getNextIdx());
    CRASH_DIAG_LOG("ChatWidget ctor: after renderMessages");
}

ChatWidget::~ChatWidget()
{
    Translator::unregister(this);

    // Remove chatlines from scene
    for (const ChatLine::Ptr& l : *chatLineStorage)
        l->removeFromScene();

    if (busyNotification)
        busyNotification->removeFromScene();

    if (typingNotification)
        typingNotification->removeFromScene();
}

void ChatWidget::clearSelection()
{
    clearMessageSelection();
    if (selectionMode == SelectionMode::None) {
        bool hasTextSelection = false;
        for (const auto& line : *chatLineStorage) {
            if (line == nullptr) continue;
            for (const auto* content : line->content) {
                if (content != nullptr && !content->getSelectedText().isEmpty()) {
                    hasTextSelection = true;
                    break;
                }
            }
            if (hasTextSelection) break;
        }
        if (!hasTextSelection) return;
    }
    // 气泡内文字可自行建立选区，不能只按视图层记录的范围清除。
    for (const auto& line : *chatLineStorage) {
        if (line != nullptr)
            line->selectionCleared();
    }

    selFirstRow.reset();
    selLastRow.reset();
    selClickedCol = -1;
    selClickedRow.reset();

    selectionMode = SelectionMode::None;
    emit selectionChanged();

    updateMultiSelectionRect();
}

/* 【自定义】选择消息模式：进入/退出（Signal 风格多选，配合批量转发） */
void ChatWidget::setSelectingMessages(bool enabled)
{
#ifdef Q_OS_ANDROID
    if(enabled)return;
#endif
    if (selectingMessages == enabled)
        return;
    if (enabled)
        clearSelection();
    selectingMessages = enabled;
    if (!enabled) {
        clearMessageSelection();
    }
    // 【自定义修复】进入/退出选择模式立即整体重排，让气泡行即时左缩进/回位，
    // 勾选圆圈始终落在新缩进的边带内，绝不与气泡重叠。
    if (chatLineStorage != nullptr && !chatLineStorage->empty()) {
        layout(0, static_cast<int>(chatLineStorage->size()), useableWidth());
    }
    updateMessageSelectionBars();
    emit messageSelectionChanged();
}

void ChatWidget::clearMessageSelection()
{
    if (selectedMessageIdxs.isEmpty())
        return;
    selectedMessageIdxs.clear();
    updateMessageSelectionBars();
    emit messageSelectionChanged();
}

void ChatWidget::toggleMessageSelectAt(const QPointF& scenePos, bool shiftPressed)
{
    if (!selectingMessages)
        return;
    ChatLine::Ptr line = findLineByPosY(scenePos.y());
    if (line == nullptr || line->sceneBoundingRect().height() <= 0.0)
        return;
    // 【自定义修复】命中框向左扩整个缩进带：点勾选圆圈（行左缘外侧的边带）同样算选中
    QRectF hit = line->sceneBoundingRect();
    hit.adjust(-messageSelectIndent, -2.0, 2.0, 2.0);
    if (!hit.contains(scenePos))
        return;

    const ChatLogIdx idx = getIdxFromLine(line);
    if (!chatLineStorage->contains(idx) || (*chatLineStorage)[idx] != line) {
        return;  // 日期分隔等无消息索引的行不可选
    }

    // 【自定义】Shift+点击：范围选择（从上次选中的位置到当前位置）
    if (shiftPressed && !selectedMessageIdxs.isEmpty()) {
        const ChatLogIdx lastIdx = selectedMessageIdxs.last();
        const int startIdx = static_cast<int>(qMin(lastIdx.get(), idx.get()));
        const int endIdx = static_cast<int>(qMax(lastIdx.get(), idx.get()));

        // 选中范围内的所有消息
        for (int i = startIdx; i <= endIdx; ++i) {
            const ChatLogIdx currentIdx(i);
            if (chatLineStorage->contains(currentIdx) && !selectedMessageIdxs.contains(currentIdx)) {
                selectedMessageIdxs.append(currentIdx);
            }
        }
    } else {
        // 普通点击：切换选中状态
        if (selectedMessageIdxs.contains(idx)) {
            selectedMessageIdxs.removeAll(idx);
        } else {
            selectedMessageIdxs.append(idx);
        }
    }

    updateMessageSelectionBars();
    emit messageSelectionChanged();
}

void ChatWidget::handleReplyCardClick(const QPointF& scenePos)
{
    // 点击位置落在哪个消息行的文本内容上
    ChatLine::Ptr line = findLineByPosY(scenePos.y());
    if (line == nullptr) {
        return;
    }
    ChatLineContent* content = line->getContent(scenePos);
    if (content == nullptr) {
        return;
    }
    auto* text = qobject_cast<Text*>(content);
    if (text == nullptr || !text->hasBubble()) {
        return;
    }
    // 点击必须命中卡片区域（有回复关系才可能命中）
    if (!text->isOverReplyCard(scenePos)) {
        return;
    }
    const QString replyToId = text->getReplyToId();
    qDebug() << "[ReplyJump] click reply card, replyToId=" << replyToId;
    if (replyToId.isEmpty()) {
        qWarning() << "[ReplyJump] reply card hit but replyToId is empty";
        return;
    }

    /* 反查被引用消息：先在内存窗口里按 messageId 匹配。
     * 分页加载后目标可能已被回收到数据库，此刻内存里查不到 ——
     * 这时把更早的历史装回内存再重试一次（方案 B-i：查库重载，
     * 保证"点了回复卡片能跳过去"这个功能不因分页而失效）。 */
    ChatLogIdx targetIdx = findIdxByMessageId(replyToId);
    if (targetIdx == chatLog.getNextIdx() && ensureHistoryLoadedFor(replyToId)) {
        targetIdx = findIdxByMessageId(replyToId);
    }
    if (targetIdx == chatLog.getNextIdx()) {
        // 确实找不到（可能已被清除/数据库里也没有）
        qWarning() << "[ReplyJump] target message NOT in chatLog, id=" << replyToId;
        return;
    }

    qDebug() << "[ReplyJump] target idx=" << targetIdx.get()
             << "next=" << chatLog.getNextIdx().get()
             << "first=" << chatLog.getFirstIdx().get();

    // 目标行当前是否已在渲染窗口内：是则跳转 jump 返回后立即高亮；
    // 否则跳转会触发延迟渲染，把高亮挂到渲染完成回调链末尾一起执行
    const bool targetRendered = chatLineStorage->contains(targetIdx);
    jumpToIdx(targetIdx);

    auto flashTarget = [this, targetIdx] {
        if (!chatLineStorage->contains(targetIdx))
            return;
        ChatLine::Ptr targetLine = (*chatLineStorage)[targetIdx];
        for (int i = 0; i < targetLine->getColumnCount(); ++i) {
            auto* targetText = qobject_cast<Text*>(targetLine->getContent(i));
            if (targetText != nullptr) {
                targetText->flashHighlight();
                break;
            }
        }
    };

    if (targetRendered) {
        flashTarget();
    } else {
        // 渲染完成后再闪烁高亮定位
        renderCompletionFns.emplace_back(flashTarget);
    }
}

ChatLogIdx ChatWidget::findIdxByMessageId(const QString& messageId) const
{
    /* 遍历内存 chatLog 反查。分页加载后内存只有当前窗口，
     * 窗口外的消息找不到 —— 此时返回 getNextIdx()（未找到），
     * 由 ensureMessageLoaded() 负责把目标装回内存后重试。
     * 因此本方法保持 const、不做加载。 */
    QElapsedTimer timer;
    timer.start();
    const ChatLogIdx firstIdx = chatLog.getFirstIdx();
    const ChatLogIdx nextIdx = chatLog.getNextIdx();
    for (ChatLogIdx idx = nextIdx; idx > firstIdx;) {
        idx = ChatLogIdx(idx.get() - 1);
        const ChatLogItem& item = chatLog.at(idx);
        if (item.getContentType() != ChatLogItem::ContentType::message) {
            continue;
        }
        const ChatLogMessage& cm = item.getContentAsMessage();
        if (FriendControlProtocol::matchesMessageId(messageId, item.getSender().toString(),
                                                    cm.message.content, cm.message.messageId)) {
            const qint64 cost = timer.nsecsElapsed() / 1000;
            qDebug() << "[ReplyJump] findIdxByMessageId hit, id=" << messageId
                     << "idx=" << idx.get() << "costUs=" << cost;
            return idx;
        }
    }
    const qint64 cost = timer.nsecsElapsed() / 1000;
    const qint64 scanCount = chatLog.getNextIdx() - chatLog.getFirstIdx();
    qDebug() << "[ReplyJump] findIdxByMessageId miss, id=" << messageId
             << "scanned=" << scanCount << "costUs=" << cost;
    return chatLog.getNextIdx();  // 未找到
}

/**
 * @brief 引用跳转兜底：把更早的历史逐页装回，直到找到目标消息
 * @return true 表示目标已进入内存窗口（调用方可再查一次 findIdxByMessageId）
 *
 * 为什么需要：分页加载后内存窗口可能不含被引用的消息 —— 数据库里还在，
 * 只是没载入。这里按页向前装回，每装一页就重查一次，找到立刻停。
 * 不做「直接定位到那条消息」的 SQL，因为 ChatLogIdx 是本地序号，
 * 要先经 rowId 反查才能得到它。
 *
 * 装回完成后把新行纳入渲染窗口（否则跳转时目标行还没建出来），
 * 并请求一次分页维护（逐页装回可能已把窗口撑过上限）。
 *
 * 安全上限：最多 20 页，避免目标根本不存在时把整段历史拉进内存 ——
 * 那正是分页要避免的事。窗口起点若不再前移则主动中止，防止死循环。
 */
bool ChatWidget::ensureHistoryLoadedFor(const QString &messageId)
{
    if (pagingBridge_ == nullptr || !pagingBridge_->isEnabled() || messageId.isEmpty()) {
        return false;
    }

    /* 已经在最早处 = 数据库里没有更早的了 */
    if (!pagingBridge_->hasMoreOlder()) {
        return false;
    }

    constexpr size_t maxPagesForJump = 20;
    const size_t pageSize = pagingBridge_->pageSize();

    qDebug() << "[ReplyJump] 目标不在内存窗口, 开始逐页装回更早历史, id=" << messageId;

    for (size_t page = 0; page < maxPagesForJump; ++page) {
        const size_t before = chatLog.getFirstIdx().get();
        const size_t loaded = pagingBridge_->loadOlderAndRender(pageSize);
        if (loaded == 0) {
            qDebug() << "[ReplyJump] 已经没有更早的历史可加载(第" << (page + 1) << "页)";
            return false;
        }
        if (chatLog.getFirstIdx().get() >= before) {
            qWarning() << "[ReplyJump] 加载后窗口起点未前移, 中止以避免死循环"
                       << before << "->" << chatLog.getFirstIdx().get();
            return false;
        }

        if (findIdxByMessageId(messageId) != chatLog.getNextIdx()) {
            qDebug() << "[ReplyJump] 第" << (page + 1) << "页装回后命中目标, 共装回" << loaded << "条";
            /* 本路径不经由滚动，不会触发 renderFinished 的分页维护 */
            pagingBridge_->requestMaintenance();
            return true;
        }
    }

    qWarning() << "[ReplyJump] 翻了" << maxPagesForJump << "页仍未找到目标, id=" << messageId;
    return false;
}

bool ChatWidget::isBubbleLayout() const
{
    return settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble;
}

/* 【自定义】刷新选中消息标记：
 * 高级气泡模式：每条消息左侧画勾选圆圈（未选空心圆环/选中实心圆点），颜色跟随当前主题；
 * 全部气泡左缩进 messageSelectIndent，圆圈居中于缩进带内；圆圈不抢鼠标(NoButton)，
 * 点击圆圈仍由 view 的 toggleMessageSelectAt 兜底。
 * 非气泡模式：保持旧版选中竖条（该模式不开放转发选择，仅防御）。 */
void ChatWidget::updateMessageSelectionBars()
{
    for (auto* item : selectionBarItems) {
        if (scene != nullptr)
            scene->removeItem(item);
        delete item;
    }
    selectionBarItems.clear();

    for (auto* item : selectionDotItems) {
        if (scene != nullptr)
            scene->removeItem(item);
        delete item;
    }
    selectionDotItems.clear();

    if (!selectingMessages || scene == nullptr)
        return;

    const bool bubble = isBubbleLayout();

    if (!bubble) {
        const QColor barColor = style.selectionColors().accent;
        for (const ChatLogIdx& idx : selectedMessageIdxs) {
            if (!chatLineStorage->contains(idx))
                continue;
            const ChatLine::Ptr& line = (*chatLineStorage)[idx];
            const QRectF r = line->sceneBoundingRect();
            if (r.height() <= 0.0)
                continue;
            auto* bar = scene->addRect(QRectF(r.left() + 1.0, r.top(), 3.0, r.height()),
                                       QPen(Qt::NoPen),
                                       QBrush(barColor));
            bar->setZValue(50);
            bar->setFlag(QGraphicsItem::ItemIgnoresTransformations, false);
            selectionBarItems.append(bar);
        }
        return;
    }

    // 【自定义】气泡模式：主题自适应勾选圆圈。选中色用主题强调色（accent，深浅主题下都醒目），
    // 未选中圆环用主文字色压淡 45%，无论深色/浅色/彩色主题都清晰可见。
    const QColor ringFaded = [this]() {
        QColor c = style.getColor(Style::ColorPalette::MainText);
        c.setAlpha(105);
        return c;
    }();
    const QColor selectedColor = style.selectionColors().accent;
    const qreal r = 9.0;

    QList<ChatLine::Ptr> checkedLines;
    for (const ChatLogIdx& idx : selectedMessageIdxs) {
        if (chatLineStorage->contains(idx))
            checkedLines.append((*chatLineStorage)[idx]);
    }

    // 【自定义】选中消息整行高亮：半透明主题强调色铺满整行，气泡模式下也一眼看出选中状态
    const QColor highlightColor = style.selectionColors().overlay;
    for (const ChatLine::Ptr& sl : checkedLines) {
        const QRectF sb = sl->sceneBoundingRect();
        if (sb.height() <= 0.0)
            continue;
        auto* hl = scene->addRect(sb.adjusted(-3.0, 0.0, 3.0, 0.0),
                                  QPen(Qt::NoPen), QBrush(highlightColor));
        hl->setZValue(40);
        hl->setAcceptedMouseButtons(Qt::NoButton);
        hl->setFlag(QGraphicsItem::ItemIgnoresTransformations, true);
        selectionBarItems.append(hl);
    }

    for (const ChatLine::Ptr& line : *chatLineStorage) {
        if (line == nullptr)
            continue;
        const ChatLogIdx idx = getIdxFromLine(line);
        if (!chatLineStorage->contains(idx) || (*chatLineStorage)[idx] != line)
            continue;  // 日期分隔等无消息索引的行不画圆圈
        const QRectF b = line->sceneBoundingRect();
        if (b.height() <= 0.0)
            continue;  // 隐藏的空行不画
        const bool selected = checkedLines.contains(line);
        // 【自定义修复】圆圈圆心取"行左缘 - 缩进带一半"：始终在该行左侧的缩进边带正中。
        // 即便极端情况下行未缩进，圆圈也悬停在行外左侧，物理上与气泡零重叠。
        const qreal cx = b.left() - messageSelectIndent / 2.0;
        const QRectF ringRect(cx - r,
                              selected ? b.center().y() - r + 0.5 : b.center().y() - r,
                              2.0 * r, 2.0 * r);
        auto* ring = scene->addEllipse(ringRect,
                                       QPen(selected ? selectedColor : ringFaded, 2.0),
                                       selected ? QBrush(selectedColor) : QBrush(Qt::NoBrush));
        ring->setZValue(45);
        ring->setAcceptedMouseButtons(Qt::NoButton);
        ring->setFlag(QGraphicsItem::ItemIgnoresTransformations, true);
        selectionDotItems.append(ring);
    }
}

QRect ChatWidget::getVisibleRect() const
{
    return mapToScene(viewport()->rect()).boundingRect().toRect();
}

void ChatWidget::updateSceneRect()
{
    auto* bar = verticalScrollBar();
    const int previousValue = bar->value();
    const bool followBottom = stickToBottomRequested && !bar->isSliderDown();
    const QScopedValueRollback<bool> geometryUpdate(updatingSceneRect, true);
    const QRectF nextRect = calculateSceneRect();
    ++flickSceneRectCalls;

    // 场景范围与滚动位置作为一次提交：rangeChanged 不得在矩形尚未稳定时抢先钉底。
    if (sceneRect() != nextRect) {
        setSceneRect(nextRect);
    }
    const bool workerBusy = workerTimer->isActive()
                            && workerLastIndex < chatLineStorage->size();
    const int target = followBottom && !workerBusy ? bar->maximum() : previousValue;
    bar->setValue(std::clamp(target, bar->minimum(), bar->maximum()));
}

void ChatWidget::layout(int start, int end, qreal width)
{
    if (chatLineStorage->empty())
        return;

    const int storageSize = static_cast<int>(chatLineStorage->size());
    // 【修复塌缩】原来这里是 `if (start >= storageSize) return;` —— 静默空操作。
    // 但 calculateSceneRect() 要读 back()->sceneBoundingRect().bottom()，
    // 调用方常在 startLineSize == size() 时调 layout()（本轮没追加行、只是重建了
    // 尾部行），于是 layout() 一行都没排，紧接着 updateSceneRect() 读到停在 y=0 的
    // 新行，场景从 20407 塌成 284、Qt 再把滚动重置到 0（range 变 0-0，滚不动）。
    // 改成退一步把最后一行排上版，保证 back() 任何时候都有有效坐标。
    if (start >= storageSize) {
        if (storageSize <= 0) {
            return;
        }
        qDebug().nospace() << "[ChatFlicker]   layout 空区间兜底: start=" << start
                           << "size=" << storageSize << " -> 改排最后一行";
        start = storageSize - 1;
        end = storageSize;
    }

    qreal h = 0.0;

    // Line at start-1 is considered to have the correct position. All following lines are
    // positioned in respect to this line.
    bool prefixValid = false;
    if (start - 1 >= 0) {
        if (start - 1 < storageSize) {
// 【防塌陷】只有前缀在当前行宽下可信时，才允许从中途接着排。
    // 否则回退到从 0 排起，重新建立整段坐标，避免把历史压到 y=0。
    //
    // 【黑屏修复】判断条件原先是 `start <= layoutPrefixValidCount`，
    // 比实际需要严了一格：从中途接着排时唯一被用作锚点的是第 start-1 行，
    // 只要第 start-1 行坐标可信即可，[0, start-1) 是 [0, start) 的子集。
    // 而 layoutPrefixValidCount 的含义是「[0, count) 这些行可信」，
    // 若 count == start-1，那么第 start-1 行本身**不在**可信区间内——
    // 因此正确条件是 start-1 < layoutPrefixValidCount，即 start <= count 本就对。
    //
    // 那为什么会打出 start=102 prefixValidCount=101？
    // 因为追加一条新消息时，renderSlice 先把新行以坐标 (0,0) 插进 storage
    // （storage 从 103 变 104），随后 layout(102, 104) 想从第 101 行接着排，
    // 但上一轮 layout 结束时 count 只记到 101（那轮 end=101）。
    // 也就是说 [0,101) 可信、第 101 行坐标也真实存在（上一轮排过），
    // 唯独"新插进来那两行"没有坐标 —— 真正的失效点不是前缀，是 start-1 之后的新行。
    // 下面显式校验第 start-1 行确有有效高度，既保住防塌陷语义，
    // 又能区分"前缀真失效"与"只是尾部新行没排"两种情况。
    /* 【修复·收消息时消息区整体乱跳】根因就在这两行的判定口径。
     *
     * 现象：对方一发消息，消息区就猛地跳一下。
     * 日志：layout 前缀失效: start=102 prefixValidCount=101 -> 回退到整场重排(从 0)
     *
     * 追加一条新消息时，renderSlice 先把新行以坐标 (0,0) 插进 storage，
     * 随后 layout(102, ...) 想从第 101 行接着排。而上一轮 layout 的 end 只记到 101，
     * 于是 layoutPrefixValidCount=101，判断 start(102) <= 101 不成立，
     * 判定"前缀失效" -> start=0 -> **把全部历史重新排一遍坐标**。
     * 所有消息的 y 坐标随之重算，滚动条与视口一起抖一下，
     * 这正是用户看到的"胡乱跳动"。
     *
     * 计数差 1 属于正常情况，不是前缀真的失效：
     * 第 101 行上一轮确实排过版、坐标真实存在，只是前缀计数没覆盖到它。
     *
     * 关键缺陷：原本的锚点检查（anchorBottom > 0）被写在
     * `if (prefixCountOk && ...)` 内部，恰恰在计数不成立时**永远走不到** ——
     * 而那才是它本该救的场景，等于写了却不起作用。
     *
     * 修复：把锚点判断提到与计数同级，用"或"连接。
     * 这样既能接住合法的"计数差 1"，又保留了防塌陷语义 ——
     * 锚点行若真是刚插入的 (0,0) 空行（高度为 0），仍然会判失效并回退。
     *
     * 与 startResizeWorker() 内的 prefixRangeOk/anchorPlaced 口径保持一致；
     * 两处必须相同，否则 worker 算出起点而 layout 又推翻，会形成帧帧重排。
     */
    /* ==========================================================================
     * 【根治·消息区反复闪动】不再因为"个别行缺几何"就整场重排。
     *
     * 用户日志实例：
     *     layout 前缀失效: start=9 prefixValidCount=100 width=867 prefixW=867
     * 计数明明够（9 <= 100）、行宽也一致，却仍回退到 0 重排全部历史。
     *
     * 原因：layoutPrefixValidCount 只是"排过多少行"的计数器；
     * 而个别 ChatLine 对象在 evictBefore 卸载后被重建，新对象几何是 (0,0)。
     * 于是计数说"已排版"、实际却拿不到锚点高度。
     *
     * 原做法把"一行没几何"放大成"全量重排" —— 这就是改了几十次仍会闪的根源。
     *
     * 现在改为向前回溯：沿 start-1 往回找**最近一行真正有几何的行**，
     * 从它的下一行接着排。绝大多数情况只多排几行，绝不推倒重来。
     * 只有前面确实一行有效几何都没有时才退到 0 —— 那种情况才真的必须重排。
     * ========================================================================== */
    const bool prefixWidthOk = layoutPrefixValidWidth >= 0
                               && qFuzzyCompare(layoutPrefixValidWidth + 1.0, width + 1.0);

    int anchorIdx = -1;
    qreal anchorBottom = 0.0;
    if (prefixWidthOk) {
        /* 行宽一致才谈得上沿用旧坐标；行宽变了必须重排。 */

        /* 【崩溃修复·进入主界面即崩溃】必须先卡上界。
         *
         * ChatLineStorage::operator[](size_t) 底层是 std::vector::operator[]，
         * **不做越界检查**，索引超出范围就是野指针解引用 —— 进入会话时
         * start 可能大于实际已装载行数（原代码用 start-1 < storageSize 守着，
         * 改写回溯循环时这个保护被漏掉了），于是直接崩溃。
         *
         * 这也是"一启动就崩"的直接原因。 */
        if (storageSize <= 0) {
            anchorIdx = -1;
        } else {
            const int upper = std::min(start - 1, storageSize - 1);
            for (int i = upper; i >= 0; --i) {
                /* 取行走存储组件的统一出口，越界返回空，不再越界取野指针 */
                const auto line = chatLineStorage->at(static_cast<size_t>(i));
                if (line == nullptr) {
                    continue;
                }
                const qreal bottom = line->sceneBoundingRect().bottom();
                if (bottom > 0.0 || i == 0) {
                    anchorIdx = i;
                    anchorBottom = bottom;
                    break;
                }
            }
        }
    }

    if (anchorIdx >= 0) {
        // 从锚点的下一行接着排；锚点及其之前的行沿用已有坐标，不动它们。
        start = anchorIdx + 1;
        const auto anchor = chatLineStorage->at(static_cast<size_t>(anchorIdx));
        h = anchorBottom + (anchor && anchor->isExplicitlyHidden() ? 0 : lineSpacing);
        prefixValid = true;
    }
    if (!prefixValid) {
        qDebug().nospace() << "[ChatFlicker]   layout 前缀失效: start=" << start
                           << " prefixValidCount=" << layoutPrefixValidCount
                           << " width=" << width << " prefixW=" << layoutPrefixValidWidth
                           << " -> 回退到整场重排(从 0)";
        start = 0;
    }
        }
    }

    start = std::clamp<int>(start, 0, storageSize);
    end = std::clamp<int>(end, 0, storageSize);

    // 记录本行实际排版所用的行宽：resizeEvent 靠它判断是否真需要整场重排
    lastLayoutWidth = width;

    for (int i = start; i < end; ++i) {
        /* 【崩溃根治】取行走存储组件统一出口，越界返回空。
         * 旧写法 (*chatLineStorage)[i] 底层不做边界检查，
         * 下标一旦与实际行数失步就取到垃圾 shared_ptr，判空挡不住。 */
        ChatLine* l = chatLineStorage->at(static_cast<size_t>(i)).get();
        if (l == nullptr) {
            continue;
        }

        // 【自定义】气泡模式：左侧预留一点点内边距，避免对方气泡贴近侧栏边缘。
        // 同时按偏移量缩减行宽，右侧(自己)气泡仍保持贴右缘；经典布局偏移为0、完全不变。
        static constexpr qreal bubbleLeftPad = 8.0;
        const qreal x = (selectingMessages && isBubbleLayout())
                            ? messageSelectIndent
                            : (isBubbleLayout() ? bubbleLeftPad : 0.0);
        const qreal effWidth = width - x;
        l->layout(effWidth, QPointF(x, h));
        const qreal lineH = l->sceneBoundingRect().height();
        // 【诊断】输出近零高度的行，定位"整条不显示"的引用回复
        if (lineH < 2.0 && lineSpacing > 0.0) {
            qDebug().nospace() << "[ZeroH] storagePos=" << i
                               << " height=" << lineH;
        }
        h += lineH + (l->isExplicitlyHidden() ? 0 : lineSpacing);
    }

    // 【防塌陷】更新前缀可信范围：[0, end) 在 width 下坐标正确。
    // 若这一排中途从非 0 回退到 0（prefixValid==false），[0,end) 已全部重排，
    // 同样可信。只有真正从中途接着排才需要依赖原有前缀。
    if (start == 0 || !prefixValid) {
        layoutPrefixValidCount = static_cast<size_t>(end);
        layoutPrefixValidWidth = width;
    } else {
        layoutPrefixValidCount = std::max(layoutPrefixValidCount, static_cast<size_t>(end));
    }

    if (selectingMessages) {
        updateMessageSelectionBars();  // 行位置变化后同步刷新勾选圆圈/竖条位置
    }
}

void ChatWidget::mousePressEvent(QMouseEvent* ev)
{
#ifdef Q_OS_ANDROID
    if(ev->button()==Qt::LeftButton){
        if(!mobileLongPress){
            mobileLongPress=new QTimer(this);mobileLongPress->setSingleShot(true);mobileLongPress->setInterval(600);
            connect(mobileLongPress,&QTimer::timeout,this,[this]{if(mobileTextGesture&&!mobileGestureMoved && isVisible())emit customContextMenuRequested(mobilePressPosition);});
            connect(QScroller::scroller(viewport()),&QScroller::stateChanged,this,[this](QScroller::State state){if(state!=QScroller::Inactive){mobileGestureMoved=true;mobileLongPress->stop();}});
        }
        mobileLongPress->stop();mobileTextGesture=false;mobileGestureMoved=false;mobilePressPosition=ev->pos();
        const QPointF position=mapToScene(ev->pos());
        bool dot=false;for(auto* item:items(ev->pos()))if(dynamic_cast<ThreeDotsButton*>(item)){dot=true;break;}
        auto* content=getContentFromPos(position);auto* text=qobject_cast<Text*>(content);
        if(!dot && (!content || (text && text->getLinkAt(position).isEmpty()))){
            mobileTextGesture=true;clearSelection();
            const auto line=findLineByPosY(position.y());
            if(hoveredLine && hoveredLine!=line)setLineActionButtonsVisible(hoveredLine.get(),false);
            hoveredLine=line;if(line)setLineActionButtonsVisible(line.get(),true);
            mobileLongPress->start();
            ev->accept();return;
        }
    }
    QGraphicsView::mousePressEvent(ev);return;
#endif

    // 点击聊天区时确保获得键盘焦点，Ctrl+A等快捷键才能到达
    setFocus();
    QGraphicsView::mousePressEvent(ev);

    if (ev->button() == Qt::LeftButton) {
        // 无论是否处于"选择消息"模式都要记录按下位置。
        // 原实现在"选择消息"分支里直接 return，没有更新 clickPos，导致后续
        // mouseMoveEvent 用陈旧的 clickPos 计算拖动距离，可能凭空触发一次文字选区。
        clickPos = ev->pos();

        // 气泡"选择消息"模式：单击气泡 = 勾选整条消息（供批量复制/转发）。
        // 工具栏或 Ctrl/Shift 点选均可进入整条多选；在此模式里拖动则会退出该模式
        // 并转成文字选区（见 mouseMoveEvent），避免用户困在"只能整条复制"的状态里。
        if (selectingMessages || (ev->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier))) {
            QPointF targetPoint = mapToScene(ev->pos());
            const auto targetLine = findLineByPosY(targetPoint.y());
            if (!selectingMessages) {
                setSelectingMessages(true);
                // 进入多选会重排缩进；使用同一消息的新坐标，避免首击选中其他行。
                if (targetLine) targetPoint = targetLine->sceneBoundingRect().center();
            }
            const bool shiftPressed = (ev->modifiers() & Qt::ShiftModifier) != 0;
            toggleMessageSelectAt(targetPoint, shiftPressed);
            clickCount = 0;
            lastClickButton = Qt::NoButton;
            return;
        }
        clearSelection();
    }

    if (lastClickButton == ev->button()) {
        // Counts only single clicks and first click of double click
        clickCount++;
    } else {
        clickCount = 1; // restarting counter
        lastClickButton = ev->button();
    }
    lastClickPos = ev->pos();

    // Triggers on odd click counts
    handleMultiClickEvent();
}

void ChatWidget::mouseReleaseEvent(QMouseEvent* ev)
{
#ifdef Q_OS_ANDROID
    if(mobileLongPress)mobileLongPress->stop();
    if(mobileTextGesture){if(!mobileGestureMoved)handleReplyCardClick(mapToScene(ev->pos()));mobileTextGesture=false;ev->accept();return;}
    QGraphicsView::mouseReleaseEvent(ev);return;
#endif

    QGraphicsView::mouseReleaseEvent(ev);

    selectionScrollDir = AutoScrollDirection::NoDirection;

    // 【自定义】点击引用回复卡片 = 跳转定位被引用的原消息（Signal 风格）
    // 仅限：左键 + 非拖动（什么都没选） + 非选择消息模式
    if (ev->button() == Qt::LeftButton && selectionMode == SelectionMode::None
        && !selectingMessages) {
        handleReplyCardClick(mapToScene(ev->pos()));
    }

    multiClickTimer->start();
}

void ChatWidget::mouseMoveEvent(QMouseEvent* ev)
{
#ifdef Q_OS_ANDROID
    if(mobileTextGesture){if((mobilePressPosition-ev->pos()).manhattanLength()>QApplication::startDragDistance()){mobileGestureMoved=true;if(mobileLongPress)mobileLongPress->stop();}ev->accept();return;}
    QGraphicsView::mouseMoveEvent(ev);return;
#endif

    updateActionButtonsVisibility();
    QGraphicsView::mouseMoveEvent(ev);
    if ((ev->buttons() & Qt::LeftButton) == 0u)
        return;

    selectionScrollDir = ev->pos().y() < 0 ? AutoScrollDirection::Up
        : ev->pos().y() > viewport()->height() ? AutoScrollDirection::Down
        : AutoScrollDirection::NoDirection;
    if (selectionMode == SelectionMode::None
        && (clickPos - ev->pos()).manhattanLength() > QApplication::startDragDistance()) {
        if (selectingMessages)
            setSelectingMessages(false);
        const QPointF start = mapToScene(clickPos.toPoint());
        selClickedRow = findLineByPosY(start.y());
        if (!selClickedRow && chatLineStorage->begin() != chatLineStorage->end()) {
            auto nearest = std::lower_bound(chatLineStorage->begin(), chatLineStorage->end(),
                                             start.y(), ChatLine::lessThanBSRectBottom);
            if (nearest == chatLineStorage->end())
                --nearest;
            selClickedRow = *nearest;
        }
        if (!selClickedRow)
            return;
        auto* content = getContentFromPos(start);
        // 文件操作按钮等控件不作为文字拖选的起点。
        auto* text = qobject_cast<Text*>(content);
        selClickedCol = text ? text->getColumn() : -1;
        if (text)
            text->selectionStarted(start);
        selectionMode = text ? SelectionMode::Precise : SelectionMode::Multi;
        if (scene->mouseGrabberItem())
            scene->mouseGrabberItem()->ungrabMouse();
    }
    if (selectionMode != SelectionMode::None)
        updateDragSelection(mapToScene(ev->pos()));
}

void ChatWidget::updateDragSelection(const QPointF& scenePos)
{
    const auto anchor = chatLineStorage->find(selClickedRow);
    if (anchor == chatLineStorage->end())
        return;
    // 拖到行间空隙或视口外时仍延续选区；右键命中规则保持不变。
    auto target = std::lower_bound(chatLineStorage->begin(), chatLineStorage->end(),
                                    scenePos.y(), ChatLine::lessThanBSRectBottom);
    if (target == chatLineStorage->end())
        target = std::prev(target);
    const auto first = std::min(anchor, target);
    const auto last = std::max(anchor, target);
    selFirstRow = *first;
    selLastRow = *last;
    selectionMode = anchor == target && selClickedCol >= 0
        ? SelectionMode::Precise : SelectionMode::Multi;

    for (auto it = chatLineStorage->begin(); it != chatLineStorage->end(); ++it) {
        const auto& line = *it;
        if (it < first || it > last) {
            if (std::any_of(line->content.begin(), line->content.end(), [](const auto* content) {
                    return content && !content->getSelectedText().isEmpty();
                }))
                line->selectionCleared();
            continue;
        }
        int column = selClickedCol;
        if (it != anchor || column < 0) {
            if (auto* message = dynamic_cast<ChatMessage*>(line.get()))
                column = message->getContentColumn();
        }
        if (column < 0)
            column = 0;
        if (column < 0 || column >= line->getColumnCount())
            continue;
        auto* text = qobject_cast<Text*>(line->getContent(column));
        if (!text)
            continue;
        const QRectF bounds = text->sceneBoundingRect();
        const QPointF start = bounds.topLeft() - QPointF(1, 1);
        const QPointF end = bounds.bottomRight() + QPointF(1, 1);
        if (it == anchor && selClickedCol >= 0) {
            text->selectionMouseMove(it == target ? scenePos : target > anchor ? end : start);
        } else if (it == target && selClickedCol >= 0) {
            text->selectionStarted(target > anchor ? start : end);
            text->selectionMouseMove(scenePos);
        } else {
            text->selectAll();
        }
    }
    updateMultiSelectionRect();
    emit selectionChanged();
}

void ChatWidget::setLineActionButtonsVisible(ChatLine* line, bool visible)
{
    if (line == nullptr) return;
    for (int i = 0; i < line->getColumnCount(); ++i) {
        ChatLineContent* content = line->getContent(i);
        if (qobject_cast<ThreeDotsButton*>(content) != nullptr
            || qobject_cast<ReplyButton*>(content) != nullptr) {
            content->setVisible(visible);
        }
        // 【自定义】气泡外侧的三点按钮挂在 Text 上，随行悬停显示/隐藏
        if (auto* textContent = qobject_cast<Text*>(content)) {
            textContent->setBubbleDotsVisible(visible);
        }
        // 【自定义】文件气泡右下角操作按钮随行悬停显示/隐藏（与三点按钮一致）
        if (auto* proxy = qobject_cast<ChatLineContentProxy*>(content)) {
            if (auto* ftw = qobject_cast<FileTransferWidget*>(proxy->getWidget())) {
                ftw->setBubbleActionButtonVisible(visible);
            }
            proxy->setBubbleDotsVisible(visible);
        }
    }
}

void ChatWidget::updateActionButtonsVisibility()
{
    QPoint mousePos = viewport()->mapFromGlobal(QCursor::pos());
    if (!rect().contains(mousePos)) {
        if (hoveredLine != nullptr) {
            setLineActionButtonsVisible(hoveredLine.get(), false);
            hoveredLine.reset();
        }
        return;
    }
    QPointF scenePos = mapToScene(mousePos);
    ChatLine::Ptr line = findLineByPosY(scenePos.y());
    if (line != hoveredLine) {
        if (hoveredLine != nullptr) {
            setLineActionButtonsVisible(hoveredLine.get(), false);
        }
        hoveredLine = line;
        if (line != nullptr) {
            setLineActionButtonsVisible(line.get(), true);
        }
    }
}

void ChatWidget::leaveEvent(QEvent* event)
{
    if (hoveredLine != nullptr) {
        setLineActionButtonsVisible(hoveredLine.get(), false);
        hoveredLine.reset();
    }
    QGraphicsView::leaveEvent(event);
}

// 【自定义】在event()层截获Ctrl+A：QShortcut会在QWidget::event()里拦截，
// 比keyPressEvent更早，所以必须在这里处理
bool ChatWidget::event(QEvent* event)
{
    if (event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if ((ke->modifiers() & Qt::ControlModifier) && ke->key() == Qt::Key_A) {
            if (!chatLineStorage->empty()) {
                selectAll();
                ke->accept();
                return true;
            }
        }
    }
    return QGraphicsView::event(event);
}

// 【自定义】Ctrl+C复制选中的气泡消息：scene item会抢走按键，
// 在QGraphicsView层截获Ctrl+C优先复制选中消息
void ChatWidget::keyPressEvent(QKeyEvent* event)
{
    if (event->modifiers() & Qt::ControlModifier && event->key() == Qt::Key_C) {
        qDebug() << "[CopyDebug] keyPressEvent: Ctrl+C intercepted, selectingMessages="
                 << selectingMessages << "selectedCount=" << selectedMessageIdxs.size();
        if (selectingMessages && !selectedMessageIdxs.isEmpty()) {
            copySelectedText();
            event->accept();
            return;
        }
    }
    // 【自定义】Ctrl+A全选：scene item获得焦点时QShortcut不触发，在这里截获
    // 气泡模式下 Ctrl+A 只用于选中文字。
    // 原实现在这里调用 selectAll()，而 selectAll() 会 setSelectingMessages(true)，
    // 于是按一次 Ctrl+A 就被切进"选择消息"模式：此后单击气泡变成选中整条消息，
    // 文字选区再也进不去，表现就是"想选一个词却只复制出整个气泡"。
    // 现在整条多选只由工具栏的"选择消息"显式进入，Ctrl+A 不再隐式切换模式。
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_A) {
        if (isBubbleLayout() && !chatLineStorage->empty()) {
            // 选中最后点击过的那条消息里的全部文字；没有则什么都不做，
            // 避免退回到 QGraphicsView 的 scene 全选（那只会选中不可见的图元）。
            if (selClickedRow != nullptr && selClickedCol >= 0
                && selClickedCol < static_cast<int>(selClickedRow->content.size())) {
                ChatLineContent* content = selClickedRow->content[selClickedCol];
                if (content != nullptr) {
                    content->selectAll();
                    selectionMode = SelectionMode::Precise;
                    if (selGraphItem != nullptr) {
                        selGraphItem->hide();
                    }
                    emit selectionChanged();
                }
            }
            event->accept();
            return;
        }
    }
    // 【自定义】ESC取消消息选择模式：按Escape退出选择消息模式并清除选中状态
    if (event->key() == Qt::Key_Escape && selectingMessages) {
        setSelectingMessages(false);
        event->accept();
        return;
    }
    QGraphicsView::keyPressEvent(event);
}

/* 【自定义】滚动条中文右键菜单：跟随设置语言，非中文显示英文 */
bool ChatWidget::eventFilter(QObject* object, QEvent* event)
{
    if (object == verticalScrollBar() && event->type() == QEvent::ContextMenu) {
        auto* contextEvent = static_cast<QContextMenuEvent*>(event);
        const bool chinese = settings.getTranslation().startsWith(QStringLiteral("zh"));
        QMenu menu(this);
        // 【修复】该菜单是右键时才创建的栈上临时对象，不属于任何控件的子控件树，
        // Widget::applyMenuPalette() 的 findChildren 扫不到它。若不显式应用主题，
        // 它会落到系统默认配色（白或黑），表现为完全不跟随主题。
        // 用的是与全应用其他菜单完全相同的 Style::applyThemeToMenu，故各主题表现一致。
        style.applyThemeToMenu(&menu);
        auto* copyAct = menu.addAction(chinese ? QStringLiteral("复制") : QStringLiteral("Copy"));
        copyAct->setEnabled(hasTextToBeCopied());
        auto* selectAllAct =
            menu.addAction(chinese ? QStringLiteral("全选") : QStringLiteral("Select All"));
        menu.addSeparator();
        auto* topAct =
            menu.addAction(chinese ? QStringLiteral("滚动到顶部") : QStringLiteral("Scroll to Top"));
        auto* bottomAct =
            menu.addAction(chinese ? QStringLiteral("滚动到底部") : QStringLiteral("Scroll to Bottom"));
        QAction* chosen = menu.exec(contextEvent->globalPos());
        if (chosen == copyAct) {
            copySelectedText();
        } else if (chosen == selectAllAct) {
            selectAll();
        } else if (chosen == topAct) {
            verticalScrollBar()->setValue(verticalScrollBar()->minimum());
        } else if (chosen == bottomAct) {
            scrollToBottom();
        }
        return true;
    }
    return QGraphicsView::eventFilter(object, event);
}

// Much faster than QGraphicsScene::itemAt()!
ChatLineContent* ChatWidget::getContentFromPos(QPointF scenePos) const
{
    if (chatLineStorage->empty())
        return nullptr;

    auto itr = std::lower_bound(chatLineStorage->begin(), chatLineStorage->end(), scenePos.y(),
                                ChatLine::lessThanBSRectBottom);

    // find content
    if (itr != chatLineStorage->end() && (*itr)->sceneBoundingRect().contains(scenePos))
        return (*itr)->getContent(scenePos);

    return nullptr;
}

bool ChatWidget::isOverSelection(QPointF scenePos) const
{
    if (selectionMode == SelectionMode::Precise) {
        ChatLineContent* content = getContentFromPos(scenePos);

        if (content != nullptr)
            return content->isOverSelection(scenePos);
    } else if (selectionMode == SelectionMode::Multi) {
        if (selGraphItem->rect().contains(scenePos))
            return true;
    }

    return false;
}

qreal ChatWidget::useableWidth() const
{
#ifdef Q_OS_ANDROID
    // Hidden mobile scrollbars retain stale geometry; use the actual viewport.
    return qMax<qreal>(0, viewport()->width() - margins.left() - margins.right());
#endif
    /* 【根因修复·2026-10-10】原来用 sizeHint()（滚动条的**期望**宽度）参与计算。
     *
     * 但 sizeHint 是"理想情况下该有多宽"，实际宽度由样式决定：
     * 日志实测同一场景下 hint=4 而 actual=14，差了 10px。
     *
     * 后果是行宽被按 4px 的滚动条预留计算，而内容实际按 14px 的空间排布，
     * 两者永远对不上。于是每次 resize（包括高度没变的 517->517）
     * 都可能判定"行宽变了"而触发整场重排 —— 用户看到的就是消息区反复闪动。
     *
     * 改用 width()：它在滚动条可见时返回实际占位宽度，
     * 不可见时返回 0，与真实布局完全一致。
     * 代价只是"预期宽度"与"实际宽度"的细微差别，对排版没有影响。
     */
    return qMax<qreal>(0, viewport()->width() - margins.right() - margins.left());
}

void ChatWidget::insertChatlinesPartial(std::map<ChatLogIdx, ChatLine::Ptr> chatLines)
{
    if (chatLines.empty()) {
        return;
    }

    for (const auto& chatLine : chatLines) {
        auto idx = chatLine.first;
        const auto& l = chatLine.second;

        /* 【崩溃根治·建行入口统一校验】
         *
         * 这里原来直接 chatLog.at(idx).getTimestamp()，连调两次且不校验内容类型。
         * 清空某好友消息后再点该好友必崩，根因就在这一段：
         *
         *   清屏会把 SessionChatLog 的索引游标复位到 0，而 nextIdx 与 items
         *   之间可能留下空洞（日志实证："idx 6 不在当前加载窗口 [ 0 , 7 ) 内"）。
         *   空洞处的 at() 返回 invalid 占位项，占位项没有真实时间戳，
         *   却照样被拿去建日期行、并把该 idx 写进 idxInfoMap。
         *   于是行容器里出现"内容无效、时间戳是垃圾"的行，
         *   后续取内容、算布局、绘图全部基于垃圾值，虚调用进 QtWidgets 即崩。
         *
         * 校验放在建行的唯一入口：非真实消息一律不建行、不入索引，
         * 由界面按"这里本来就没有消息"自然跳过。
         * 判空挡不住，因为占位项不是空指针。
         */
        const ChatLogItem& item = chatLog.at(idx);
        const auto ct = item.getContentType();
        if (ct != ChatLogItem::ContentType::message && ct != ChatLogItem::ContentType::fileTransfer
            && ct != ChatLogItem::ContentType::systemMessage) {
            // 【日志降噪】这是防御性跳过，不是异常状态；此前用 qWarning 记录，
            // 一次分页/清屏会刷出上千行同样内容，日志瞬间膨胀。改为调试级：
            // 默认不写盘，需要取证时设 QTOX_DIAG_LOG=1 再复现。
            qDebug() << "[ChatClear修复] 跳过无效索引 idx=" << idx.get()
                     << "内容类型=" << static_cast<int>(ct)
                     << "（分页窗口空洞，非真实消息）";
            continue;
        }

        chatLineStorage->insertChatMessage(idx, item.getTimestamp(), l);
        {
            // 记录真实插入下标，供排版起点使用（插入即算，避免后续插入使迭代器失效）
            const int pos = static_cast<int>(
                std::distance(chatLineStorage->begin(), chatLineStorage->find(idx)));
            requestLayoutFrom(pos);
        }

        l->addToScene(scene);

        // Optimization copied from previous implementation of upwards
        // rendering. This will be changed when we call updateVisibility
        // later
        l->visibilityChanged(false);
    }

    const int changedPos = chatLineStorage->syncDateLines(
        [this](const QDateTime& dayStart) {
            auto dateLine = createDateMessage(dayStart, documentCache, settings, style);
            dateLine->addToScene(scene);
            dateLine->visibilityChanged(false);
            return dateLine;
        },
        [](const ChatLine::Ptr& removed) {
            if (removed) {
                removed->removeFromScene();
            }
        });
    if (changedPos >= 0) {
        requestLayoutFrom(changedPos);
    }
}

void ChatWidget::requestLayoutFrom(int index)
{
    if (index >= 0 && (pendingLayoutStart < 0 || index < pendingLayoutStart)) {
        pendingLayoutStart = index;
    }
}

bool ChatWidget::trimRenderedWindow()
{
    if (!stickToBottomRequested || hasPendingRender() || !chatLineStorage->hasIndexedMessage()
        || verticalScrollBar()->isSliderDown()
        || chatLineStorage->lastIdx() + 1 < chatLog.getNextIdx()) {
        return false;
    }
    const auto first = clampedAdd(chatLog.getNextIdx(), -settings.getChatMaxWindowSize(), chatLog);
    if (first <= chatLineStorage->firstIdx()) {
        return false;
    }
    const size_t previousSize = chatLineStorage->size();
    // 只卸下超出窗口的头部图元，保留后续行的坐标；不能删一行就从头重新排千条历史。
    removeLines(chatLineStorage->firstIdx(), first, false);
    const size_t removed = previousSize - chatLineStorage->size();
    layoutPrefixValidCount = layoutPrefixValidCount > removed ? layoutPrefixValidCount - removed : 0;
    if (chatLineStorage->hasIndexedMessage()) {
        const auto message = chatLineStorage->find(chatLineStorage->firstIdx());
        if (message != chatLineStorage->begin()) {
            // 仍属于同一天时日期行继续保留，只把它移到首条保留消息之前，避免顶部留空洞。
            const auto date = chatLineStorage->front();
            const qreal top = (*message)->sceneBoundingRect().top()
                              - lineSpacing - date->sceneBoundingRect().height();
            date->moveBy(top - date->sceneBoundingRect().top());
        }
    }
    return removed != 0;
}

void ChatWidget::commitRenderBatch(const ChatLine::Ptr& anchor, qreal oldAnchorTop,
                                  bool geometryChanged)
{
    const bool layoutChanged = pendingLayoutStart >= 0;
    const int count = static_cast<int>(chatLineStorage->size());
    if (layoutChanged && pendingLayoutStart < count) {
        // 追加只排新增后缀；进度与送达标记未改变高度时不会进入此分支。
        layout(pendingLayoutStart, count, useableWidth());
    }
    pendingLayoutStart = -1;
    geometryChanged = trimRenderedWindow() || geometryChanged;

    if (layoutChanged || geometryChanged || stickBottomAfterRender) {
        auto* bar = verticalScrollBar();
        const int previousValue = bar->value();
        const bool followBottom = stickToBottomRequested && !bar->isSliderDown();
        {
            const QScopedValueRollback<bool> geometryUpdate(updatingSceneRect, true);
            if (QGraphicsView::scene() != scene) {
                setScene(scene);
            }
            updateSceneRect();
            // 阅读历史时按同一条消息的实际位移补偿，不能按滚动范围比例重新定位。
            if (!followBottom && anchor != nullptr
                && chatLineStorage->find(anchor) != chatLineStorage->end()) {
                const qreal delta = anchor->sceneBoundingRect().top() - oldAnchorTop;
                bar->setValue(std::clamp(previousValue + qRound(delta),
                                         bar->minimum(), bar->maximum()));
            }
        }
        checkVisibility();
        if(isGroupChat && followBottom)settleGroupViewport();
        updateTypingNotification();
        updateMultiSelectionRect();
        updateBackToBottomButton();
    }

    scrollMonitoringEnabled = true;
    if (!hasPendingRender() && stickBottomAfterRender) {
        if (!chatLineStorage->hasIndexedMessage()
            || chatLineStorage->lastIdx() + 1 >= chatLog.getNextIdx()) {
            stickBottomAfterRender = false;
        } else {
            // 显式“回到最新”可能发生在历史分页中，先补齐最新窗口再定位。
            scrollToBottom(false);
        }
    }
}

void ChatWidget::settleGroupViewport()
{
    if(viewportSettlementPending)return;
    viewportSettlementPending=true;
    // Qt 可在场景提交后继续更新视口范围；下一轮只核对几何，不重建消息。
    QTimer::singleShot(0,this,[this]{
        if(isVisible() && stickToBottomRequested && !hasPendingRender() && !workerTimer->isActive()
            && !chatLineStorage->empty() && !verticalScrollBar()->isSliderDown()){
            const auto tail=chatLineStorage->back()->sceneBoundingRect();
            const auto visible=mapToScene(viewport()->rect()).boundingRect();
            const qreal reserve=margins.bottom()+(typingNotification
                ? (typingNotification->sceneBoundingRect().height()+lineSpacing)*typingReserveProgress:0);
            if(sceneRect().height()>viewport()->height()+1 && tail.height()>0
                && (tail.bottom()<visible.top() || tail.bottom()>visible.bottom()+1
                    || visible.bottom()-tail.bottom()>reserve+4)){
                const QScopedValueRollback<bool> geometryUpdate(updatingSceneRect,true);
                commitRenderBatch({},0,true);
                const auto current=chatLineStorage->back()->sceneBoundingRect();
                ensureVisible(QRectF(current.left(),current.bottom()-1,1,1),0,margins.bottom());
                checkVisibility();updateTypingNotification();updateBackToBottomButton();
                qtoxDiagnosticEvent(QStringLiteral("群聊布局"),QStringLiteral("延迟范围校正"),
                    QStringLiteral("行数=%1 尾部=%2 原视口底=%3").arg(chatLineStorage->size())
                        .arg(current.bottom()).arg(visible.bottom()),3000);
            }
        }
        viewportSettlementPending=false;
    });
}

void ChatWidget::insertChatlines(std::map<ChatLogIdx, ChatLine::Ptr> chatLines)
{
    const ChatLine::Ptr anchor = visibleLines.isEmpty() ? ChatLine::Ptr() : visibleLines.first();
    const qreal anchorTop = anchor != nullptr ? anchor->sceneBoundingRect().top() : 0.0;
    insertChatlinesPartial(chatLines);
    commitRenderBatch(anchor, anchorTop);
    emitRenderFinishedIfIdle();
}

bool ChatWidget::stickToBottom() const
{
    // 【防跳动·根因修复】这里原来直接返回 stickToBottomRequested —— 不行。
    //
    // 旧逻辑的错在于 scrollToBottom() 进函数第一件事就是
    // stickToBottomRequested = true，于是"用户原本是不是在底部"这个信息
    // 在被读取之前就被抹掉了：commitRenderBatch 里 const bool stickToBtm = stickToBottom();
    // 永远读到 true，于是每来一条新消息都 setValue(max) 把视口拽回底部。
    // 用户只要往上翻了一下历史，正在看的内容就被强行拉走 —— 肉眼看到的"忽闪跳屏"。
    //
    // 粘底的正确语义：**只有用户本来就在底部（或明确要求贴底）时才继续贴底。**
    // 这里以滚动条实际位置为准，与是否已经渲染到最新无关，
    // 因此不能复用上面那个 reachedLatest 变量。
    if (stickToBottomRequested || stbLocked) {
        return true;
    }
    auto* bar = verticalScrollBar();
    if (bar == nullptr) {
        return true;
    }
    // 离底部这个距离内算作"仍在底部"：滚动条按行/整页步进，
    // 阈值过小会在用户刚发完消息、位置还差几像素时就判定为离开底部。
    constexpr int kStickThresholdPx = 4;
    return bar->value() >= bar->maximum() - kStickThresholdPx;
}

void ChatWidget::scrollToBottom()
{
    // 对外入口：按钮 / 右键"到底部"等，场景矩形可能已过期，必须重算
    scrollToBottom(true);
    qtoxDiagnosticEvent(QStringLiteral("消息视口"), QStringLiteral("回到最新请求"),
        QStringLiteral("群聊=%1 待渲染=%2 重排=%3 行数=%4 可见行=%5 滚动=%6/%7 场景高=%8")
            .arg(isGroupChat).arg(hasPendingRender()).arg(workerTimer->isActive())
            .arg(chatLineStorage->size()).arg(visibleLines.size())
            .arg(verticalScrollBar()->value()).arg(verticalScrollBar()->maximum())
            .arg(sceneRect().height()), 3000);
}

void ChatWidget::scrollToBottom(bool sceneRectStale)
{
    // 粘底请求置位：后续异步 range 变化 / 重布局也持续贴底
    stickToBottomRequested = true;
    stbLocked = true;

    if (hasPendingRender() || workerTimer->isActive()) {
        // 先完成本批排版，再统一定位，不能滚到尚未更新的旧底部。
        stickBottomAfterRender = true;
        return;
    }

    // 若渲染窗口尾部还没覆盖真正的最后一条消息，先扩尾渲染到最新，渲染完成后再回来钉底。
    // 否则 setValue(max) 只滚到"当前已渲染内容"的底部，点一次只挪一节。
    const ChatLogIdx nextIdx = chatLog.getNextIdx();
    const bool reachedLatest = !chatLineStorage->hasIndexedMessage()
        || chatLineStorage->lastIdx() + 1 >= nextIdx;

    if (!reachedLatest) {
        // 扩尾渲染：把窗口末尾拉到真正的最新一条，完成后由收尾阶段再钉一次底。
        // 这里不再挂 renderFinished 回调——时间片渲染下回调会在消息构建前触发，
        // 反复重入 scrollToBottom 会同步递归。
        scrollMonitoringEnabled = false;
        stickBottomAfterRender = true;
        setRenderedWindowEnd(nextIdx);
        return;
    }

    scrollMonitoringEnabled = true;
    // 【防跳动·去重】这里原本又调了一次 updateSceneRect()，但调用点的情形并不相同：
    //   commitRenderBatch（已在 L1495 更新过）、onScrollRangeChanged —— 场景矩形是新的，
    //       再算一遍纯属重复，会导致同一条消息 setValue(max) 钉两遍（肉眼可见的闪一下）。
    //       实测日志里每条消息 scrollToBottom 连续出现 3 次，其中两次
    //       "setValue 863->863" 的前后值完全相同，就是这个重复。
    //   回到底部按钮、右键"到底部"、stickBottomAfterRender 收尾 —— 场景矩形可能已过期，
    //       必须在这里重算，否则滚动条 maximum 是旧的。
    // 因此由调用方显式声明是否需要重算，而不是无条件重算或一律不重算。
    if (sceneRectStale) {
        // 范围提交会在保护区内钉到底部，期间的scrollContentsBy不刷新可见行。
        // 必须共用完整提交入口，恢复离屏时释放的文档，不能只更新滚动位置。
        commitRenderBatch({}, 0, true);
    }
    const int vBefore = verticalScrollBar()->value();
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
    // 【诊断】闪屏定位：scrollToBottom 收尾时又钉了一次滚动条
    qDebug().nospace() << "[ChatFlicker]   scrollToBottom(ev=" << flickEventId
                       << ") reachedLatest=" << reachedLatest
                       << "setValue " << vBefore << "->" << verticalScrollBar()->value()
                       << "max=" << verticalScrollBar()->maximum();
}

void ChatWidget::startResizeWorker(bool relayoutFromTop, size_t firstDirtyIndex)
{
    // 【诊断】闪屏定位：整场重排的起点。关键字段 workerStartIndex —— 决定这一轮
    // 从第几行开始排。旧实现恒为 0，即"重建一条尾部消息"也要重排整段历史。
    qDebug() << "[ChatFlicker] startResizeWorker(ev=" << flickEventId << ")"
             << "relayoutFromTop=" << relayoutFromTop
             << "firstDirty=" << firstDirtyIndex
             << "storage=" << chatLineStorage->size()
             << "workerLastIndex=" << workerLastIndex
             << "useableW=" << useableWidth()
             << "sceneH=" << sceneRect().height()
             << "max=" << verticalScrollBar()->maximum();

    /* 【崩溃修复】没有任何消息行时不启动重排 worker。
     *
     * 现场日志：startResizeWorker(ev=0) ... storage=0 之后程序直接崩溃，
     * 收敛判定与"worker 从…起排"两条日志都没打出来，
     * 说明崩在这段入口逻辑里 —— 空容器上取首/尾元素即越界。
     *
     * 空会话本就没有任何东西要排版，直接返回是最正确的处理。 */
    const int storageCount = static_cast<int>(chatLineStorage->size());
    if (storageCount <= 0) {
        workerStartIndex = 0;
        workerLastIndex = 0;
        workerTickCount = 0;
        flickWorkerTicks = 0;
        flickWorkerLines = 0;
        ++layoutGeneration;
        return;
    }

    if (chatLineStorage->empty()) {
        scrollMonitoringEnabled = true;
        emitRenderFinishedIfIdle();
        return;
    }

    // 【修复闪屏】已有布局过程在跑时，只有当"新的脏行比当前进度更靠前"才需要回退重排；
    // 否则原样接着排即可。
    // 旧实现对 !relayoutFromTop 一律直接 start() 返回，但 workerLastIndex 始终是 0
    // 的时代就已经错了；现在再补上"脏行更靠前"的判断，避免漏排。
    if (workerTimer->isActive() && !relayoutFromTop) {
        if (firstDirtyIndex < workerLastIndex) {
            qDebug() << "[ChatFlicker]   脏行更靠前, 回退重排到" << firstDirtyIndex
                     << "(原进度" << workerLastIndex << ")";
            workerTimer->stop();
        } else {
            workerTimer->start();
            return;
        }
    }

    if (workerTimer->isActive()) {
        workerTimer->stop();
    }

    if (!visibleLines.isEmpty()) {
        workerAnchorLine = visibleLines.first();
        workerAnchorTop = workerAnchorLine->sceneBoundingRect().top();
    } else {
        workerAnchorLine = ChatLine::Ptr();
        workerAnchorTop = 0.0;
    }

    // switch to busy scene displaying the busy notification if there is a lot
    // of text to be resized
    int txt = 0;
    for (const ChatLine::Ptr& line : *chatLineStorage) {
        if (txt > 500000)
            break;
        for (ChatLineContent* content : line->content)
            txt += content->getText().size();
    }
    // 【修复发/收消息时历史消息整体闪一下】busyScene 的用途是「整场从头重排」这种
    // 真正昂贵的场景（换主题、窗口宽度变化），此时把历史整片换成"忙"提示是合理的。
    // 但「往尾部追加一条消息」也会走到本函数：历史长时 commitRenderBatch 的
    // allLinesAtEnd 常为 false（渲染窗口没覆盖到最新一条，先扩尾渲染再落回这里），
    // 而追加只是接着排后面的行、根本不需要遮住历史。
    // 一旦误切 busyScene，整个历史场景会被换下、稍后再由 setScene(scene) 换回，
    // 用户看到的就是「发一条 / 收一条消息，历史消息整体忽闪一下然后才稳定」。
    // 故只有整场重排才允许切 busyScene，尾部追加一律留在真实场景。
    if (txt > 500000) {
        if (relayoutFromTop) {
            qDebug() << "[ChatFlicker] startResizeWorker 切 busyScene"
                     << "txt=" << txt << "relayoutFromTop=" << relayoutFromTop;
            setScene(busyScene);
        } else {
            qDebug() << "[ChatFlicker] 追加消息命中 50 万字阈值，但非整场重排，保留真实场景"
                     << "txt=" << txt;
        }
    }

    // 【修复闪屏】从第一个脏行起排，而不是恒从 0。整场重排的调用点
    // (forceRelayout / resizeEvent / 换字体换主题) 传 firstDirtyIndex=0，
    // 语义与旧实现完全一致，不受影响。
    // 【防跳动·根治重排量】原来 startIdx 恒为 0：一次整场重排要把全部历史
    // （实测 storage=100）逐帧排完，100 行 / 每帧 50 行 = 跨 2 帧，场景高度
    // 每帧都在变 —— 这正是"跨帧重排会闪"的直接来源。
    //
    // 关键约束：layout(start, ...) 是从第 start-1 行的已有位置接着往下排的，
    // 所以起点必须落在"视口顶部那一行"或更早，才不会让视口内各行位置错乱。
    // 视口外上方的行用户根本看不到，它们的高度变化对画面零影响，排它们纯属浪费。
    // 故：取"视口顶部所在行"作为起点（留少量余量给行高估算误差），
    // 只重排视口附近 + 尾部，真正把跨帧帧数压到 1。
    const size_t storageSize = chatLineStorage->size();
    size_t startIdx = relayoutFromTop ? 0 : std::min(firstDirtyIndex, storageSize);
    if (relayoutFromTop) {
        // 找到视口顶部所在的行下标。visibleLines 已按 y 排好序，
        // 直接用 visibleLines.first() 的存储下标即可。
        size_t visibleStart = 0;
        if (!visibleLines.isEmpty()) {
            for (size_t i = 0; i < chatLineStorage->size(); ++i) {
                if ((*chatLineStorage)[i] == visibleLines.first()) {
                    visibleStart = i;
                    break;
                }
            }
        }
        // 留 8 行余量：行高是估算的，往前多排几行能吸收误差，避免边界行错位。
        // 视口空（还没显示过）时 visibleStart 保持 0，退回旧行为。
        size_t candidate = visibleStart > 8 ? visibleStart - 8 : 0;
        // 【防塌陷】前缀坐标必须可信。若第 candidate-1 行的坐标不是在当前行宽下
        // 布局的，layout() 读到的 bottom() 是错的，整段会被压到 y=0。
        //
        // 【黑屏修复·差一格】这里原先写 `candidate <= layoutPrefixValidCount`，
        // 而 layout() 内部的锚点校验也是同一口径。两处必须一致，否则 worker
        // 算出 startIdx=candidate（认为前缀可信），layout() 却判定失效回退到 0，
        // 于是每次 layout() 都把已排好的整段推倒重来 —— worker 帧帧推进但场景高度
        // 永远重置，表现为「消息区一直黑屏忽闪跳动」。
        // 实测日志对应：
        //     layout 前缀失效: start=102 prefixValidCount=101
        //     整场重排收敛到视口被否决: 候选=102 prefixValidCount=101
        // 追加新消息后 storage 从 103 长到 104，新插入行的坐标还是 (0,0)，
        // 上一轮 layout 的 end 只记到 101，前缀标记没覆盖到它们。
        // 现在统一按"锚点行自身是否已排过版"判定：前缀区间可信(candidate <= count)
        // **或** 锚点行确实有有效坐标(高度 > 0 / 它就是第 0 行)。
        const bool prefixRangeOk = (candidate == 0)
                                   || (candidate <= layoutPrefixValidCount)
                                   || (layoutPrefixValidWidth >= 0
                                       && qFuzzyCompare(layoutPrefixValidWidth + 1.0,
                                                        useableWidth() + 1.0));
        const bool anchorPlaced = (candidate == 0)
                                  || (candidate - 1 < chatLineStorage->size()
                                      && ((*chatLineStorage)[candidate - 1]->sceneBoundingRect().bottom() > 0.0
                                          || candidate - 1 == 0));
        const bool prefixOk = prefixRangeOk && anchorPlaced;
        if (prefixOk) {
            startIdx = candidate;
            qDebug().nospace() << "[ChatFlicker]   整场重排收敛到视口: 视口顶行=" << visibleStart
                               << "起点=" << startIdx << " (原为 0, prefixOk=true)";
        } else {
            startIdx = 0;
            qDebug().nospace() << "[ChatFlicker]   整场重排收敛到视口被否决: 视口顶行=" << visibleStart
                               << "候选=" << candidate << " prefixValidCount=" << layoutPrefixValidCount
                               << " prefixW=" << layoutPrefixValidWidth << " useableW=" << useableWidth()
                               << " -> 回退到 0";
        }
    }
    if (startIdx >= storageSize && storageSize > 0) {
        startIdx = storageSize - 1;  // 至少把最后一行排上版，否则它停在 y=0
    }

    workerStartIndex = startIdx;
    workerLastIndex = startIdx;
    workerTickCount = 0;
    flickWorkerTicks = 0;
    flickWorkerLines = 0;
    layoutGeneration++;

    // 【诊断】这行是判断"是否跨帧重排"的关键：startIdx 接近 storageSize 说明
    // 只是尾部几行需要重排（不该闪）；startIdx==0 且 storage>50 才是灾难性全量重排。
    qDebug().nospace() << "[ChatFlicker]   worker 从" << startIdx << "起排 / 共"
                       << storageSize << "行, 需排" << (storageSize - startIdx)
                       << "行, stepSize=50 => 预计帧数"
                       << ((storageSize - startIdx + 49) / 50);

    workerTimer->start();
}

void ChatWidget::mouseDoubleClickEvent(QMouseEvent* ev)
{
#ifdef Q_OS_ANDROID
    mousePressEvent(ev);return;
#endif
    const QPointF scenePos = mapToScene(ev->pos());
    ChatLineContent* content = getContentFromPos(scenePos);
    const ChatLine::Ptr line = findLineByPosY(scenePos.y());

    if (content != nullptr) {
        content->selectionDoubleClick(scenePos);
        selClickedCol = content->getColumn();
        selClickedRow = line;
        selFirstRow = line;
        selLastRow = line;
        selectionMode = SelectionMode::Precise;

        emit selectionChanged();
    }

    if (lastClickButton == ev->button()) {
        // Counts the second click of double click
        clickCount++;
    } else {
        clickCount = 1; // restarting counter
        lastClickButton = ev->button();
    }
    lastClickPos = ev->pos();

    // Triggers on even click counts
    handleMultiClickEvent();
}

QString ChatWidget::selectionAuthor(const ChatLine::Ptr& line) const
{
    const auto idx=getIdxFromLine(line);
    if(chatLineStorage->contains(idx) && (*chatLineStorage)[idx]==line && idx>=chatLog.getFirstIdx() && idx<chatLog.getNextIdx()){
        const auto& item=chatLog.at(idx);
        if(item.getSender()==idHandler.getSelfPublicKey())return idHandler.getUsername();
        if(!item.getDisplayName().isEmpty())return item.getDisplayName();
    }
    if(const auto* message=dynamic_cast<const ChatMessage*>(line.get()))return message->copySenderName();
    return {};
}

QString ChatWidget::getSelectedText() const
{
    // 按显示顺序收集全部文字选区，保留首尾消息的局部选择。
    if (!selectingMessages) {
        QStringList selected,authors;
        for (const auto& line : *chatLineStorage) {
            if (!line)continue;
            QStringList parts;
            for (auto* content : line->content)
                if (content && !content->getSelectedText().isEmpty())parts.append(content->getSelectedText());
            if(!parts.isEmpty()){selected.append(parts.join(QLatin1Char('\n')));authors.append(selectionAuthor(line));}
        }
        if(selected.size()>1)
            for(int i=0;i<selected.size();++i)
                if(!authors[i].isEmpty())selected[i]=authors[i]+QStringLiteral("：")+selected[i];
        if (!selected.isEmpty())return selected.join(QLatin1Char('\n'));
    }

    if (!selectingMessages && selectionMode == SelectionMode::Precise) {
        // 【自定义】防御：气泡模式下系统消息行可能只有 1 列，selClickedCol 可能越界
        if (selClickedRow == nullptr || selClickedCol < 0
            || selClickedCol >= static_cast<int>(selClickedRow->content.size())
            || selClickedRow->content[selClickedCol] == nullptr) {
            return {};
        }
        return selClickedRow->content[selClickedCol]->getSelectedText();
    }

    // 【自定义】气泡模式下选择消息模式：按日期+时间+内容格式复制
    if (selectingMessages && !selectedMessageIdxs.isEmpty()) {
        qDebug() << "[CopyDebug] getSelectedText: bubble mode, selectedCount=" << selectedMessageIdxs.size();
        QString out;
        QString lastDate;
        int skippedStorage = 0, skippedSize = 0, skippedNull = 0, skippedEmpty = 0, copied = 0;

        for (const ChatLogIdx& idx : selectedMessageIdxs) {
            if (!chatLineStorage->contains(idx)) {
                skippedStorage++;
                continue;
            }
            const ChatLine::Ptr& line = (*chatLineStorage)[idx];

            // 【自定义】气泡模式：用 ChatMessage::contentColumn 判断文字所在列
            auto* msgObj = dynamic_cast<ChatMessage*>(line.get());
            const int textCol = (msgObj != nullptr) ? msgObj->getContentColumn() : 1;

            // 跳过空消息/系统消息
            if (line->content.size() <= textCol || textCol < 0 || line->content[textCol] == nullptr) {
                skippedSize++;
                continue;
            }
            if (line->content[textCol]->getText().isEmpty()) {
                skippedEmpty++;
                continue;
            }

            // 获取消息时间
            QDateTime msgDateTime;
            if (msgObj != nullptr) {
                msgDateTime = msgObj->getMessageDate();
            }

            const QString author = selectionAuthor(line);
            const QString body = line->content[textCol]->getText();
            if (selectedMessageIdxs.size() == 1) {
                return body;
            }
            const QString msg = author.isEmpty()?body:author+QStringLiteral("：")+body;
            const QString date = msgDateTime.isValid() ? msgDateTime.toString("yyyy-MM-dd") : QString();
            const QString time = msgDateTime.isValid() ? msgDateTime.toString("HH:mm") : QString();

            // 日期变化时添加日期行
            if (!date.isEmpty() && date != lastDate) {
                if (!out.isEmpty()) {
                    out += QStringLiteral("\n");
                }
                out += QStringLiteral("【日期】") + date + QStringLiteral("\n");
                lastDate = date;
            }

            // 添加【时间】内容
            if (!time.isEmpty()) {
                out += QStringLiteral("【%1】 %2\n").arg(time, msg);
            } else {
                out += msg + QStringLiteral("\n");
            }
            copied++;
        }

        qDebug() << "[CopyDebug] getSelectedText result: copied=" << copied
                 << "skippedStorage=" << skippedStorage
                 << "skippedSize=" << skippedSize
                 << "skippedEmpty=" << skippedEmpty
                 << "outLen=" << out.length();
        return out.trimmed();
    }

    // 普通模式Multi选择：保持原有格式
    if (selectionMode == SelectionMode::Multi) {
        // build a nicely formatted message
        QString out;

        forEachLineIn(selFirstRow, selLastRow, *chatLineStorage, [&](ChatLine::Ptr& line) {
            auto* msgObj = dynamic_cast<ChatMessage*>(line.get());
            const int textCol = (msgObj != nullptr) ? msgObj->getContentColumn() : 1;
            // 【自定义】防御：气泡模式下系统消息/日期行可能列数不足，跳过不参与复制
            if (line->content.size() <= textCol || textCol < 0 || line->content[textCol] == nullptr)
                return;
            if (line->content[textCol]->getText().isEmpty())
                return;

            const QString author = selectionAuthor(line);
            const int timeCol = textCol + 1;
            const QString timestamp = (timeCol < line->content.size() && line->content[timeCol] != nullptr)
                                          ? line->content[timeCol]->getText()
                                          : QString();
            const QString msg = line->content[textCol]->getText();

            out += QString(out.isEmpty() ? QStringLiteral("[%2] %1: %3")
                                         : QStringLiteral("\n[%2] %1: %3"))
                       .arg(author, timestamp, msg);
        });

        return out;
    }

    return {};
}

QString ChatWidget::selectedTextForCopy() const
{
    if (selectingMessages) return getSelectedText();
    struct SelectedLine { QString text; QString author; QDate date; };
    QList<SelectedLine> selected;
    for (const auto& line : *chatLineStorage) {
        if (!line) continue;
        QStringList parts;
        for (auto* content : line->content)
            if (content && !content->getSelectedText().isEmpty()) parts.append(content->getSelectedText());
        if (parts.isEmpty()) continue;
        const auto idx = getIdxFromLine(line);
        QDate date;
        if (chatLineStorage->contains(idx) && (*chatLineStorage)[idx] == line
            && idx >= chatLog.getFirstIdx() && idx < chatLog.getNextIdx())
            date = chatLog.at(idx).getTimestamp().date();
        selected.append({parts.join(QLatin1Char('\n')), selectionAuthor(line), date});
    }
    if (selected.isEmpty()) return getSelectedText();
    QStringList result;
    QDate previous;
    for (const auto& line : selected) {
        if (selected.size() > 1 && line.date.isValid() && line.date != previous) {
            result.append(QStringLiteral("【日期】") + line.date.toString(QStringLiteral("yyyy-MM-dd")));
            previous = line.date;
        }
        result.append(selected.size() > 1 && !line.author.isEmpty()
                          ? line.author + QStringLiteral("：") + line.text : line.text);
    }
    return result.join(QLatin1Char('\n'));
}

QString ChatWidget::messageTextForCopy(ChatLogIdx fallbackIdx) const
{
    const QString selection = selectedTextForCopy();
    if (!selection.isEmpty()) {
        // 选区必须原样复制，不能去标签或裁掉用户选中的空格、换行。
        return selection;
    }
    if (fallbackIdx < chatLog.getFirstIdx() || fallbackIdx >= chatLog.getNextIdx()) {
        return {};
    }
    const ChatLogItem& item = chatLog.at(fallbackIdx);
    if (item.getContentType() != ChatLogItem::ContentType::message
        || item.getContentAsMessage().message.isRecalled) {
        return {};
    }
    // 没有选区时保留原有整条复制行为，清除旧消息中残留的显示标记。
    QString text = item.getContentAsMessage().message.content;
    static const QRegularExpression htmlTag(QStringLiteral("<[^>]*>"));
    text.remove(htmlTag);
    return text.trimmed();
}

void ChatWidget::copyText(const QString& text, bool toSelectionBuffer) const
{
    auto* clipboard = QApplication::clipboard();
    if (clipboard != nullptr && !text.isNull()) {
        clipboard->setText(text, toSelectionBuffer ? QClipboard::Selection : QClipboard::Clipboard);
    }
}

bool ChatWidget::isEmpty() const
{
    return chatLineStorage->empty();
}

bool ChatWidget::hasTextToBeCopied() const
{
    if (selectingMessages && !selectedMessageIdxs.isEmpty())
        return true;
    return selectionMode != SelectionMode::None;
}

/**
 * @brief Finds the chat line object at a position on screen
 * @param pos Position on screen in global coordinates
 * @sa getContentFromPos()
 */
ChatLineContent* ChatWidget::getContentFromGlobalPos(QPoint pos) const
{
    return getContentFromPos(mapToScene(mapFromGlobal(pos)));
}

/* 从全局坐标获取所在的聊天行 */
ChatLine::Ptr ChatWidget::getChatLineFromGlobalPos(QPoint pos) const
{
    const QPointF scenePos = mapToScene(mapFromGlobal(pos));
    return findLineByPosY(scenePos.y());
}

/* 从聊天行反查 ChatLogIdx */
ChatLogIdx ChatWidget::getIdxFromLine(const ChatLine::Ptr& line) const
{
    return chatLineStorage->getIdx(line);
}

/* 清空后重置所有指向消息行的引用。
 *
 * 崩溃现场：只有"清空过消息"的那个会话点开会崩，其它会话正常。
 * 崩溃点 ChatLine::getContent 入口、异常 0xc0000005，即行对象已失效。
 *
 * 原因：clear() 把所有行移出场景并从存储中擦除，
 * 但悬停行与锚点行仍持有那些行对象的引用。它们已不在场景中、内容不可用，
 * 此后任何一次鼠标移动或点击都会经由悬停行去取内容，于是踩到野指针。
 *
 * 要清的是"指向已移除行"的引用本身，与智能指针是否析构无关。
 */
void ChatWidget::resetLineReferences()
{
    /* 【崩溃根治·补齐全量】原先只重置了悬停行与锚点行，漏掉了其余成员。
     *
     * 崩溃现场（事件日志）：异常 0xc0000005，出错指令是
     *     cmpb $0x0,0xc(%rcx)      // 读消息行的脱离标记
     * 崩在这条指令上，说明传进来的行对象指向已释放内存 —— 不是空指针，
     * 因此判空挡不住，必须把引用本身清掉。
     *
     * ChatWidget 共有八个成员持有消息行引用，清空时必须**全部**重置，
     * 漏掉任何一个都会在后续交互时踩到野指针：
     *     hoveredLine / workerAnchorLine   悬停与重排锚点
     *     visibleLines                     视口内可见行
     *     typingNotification / busyNotification  提示行与占位行
     *     selClickedRow / selFirstRow / selLastRow  选区三行
     *
     * 放在同一个方法里统一处理，避免以后再加成员又漏。 */
    hoveredLine = ChatLine::Ptr();
    workerAnchorLine = ChatLine::Ptr();
    visibleLines.clear();
    typingNotification = ChatLine::Ptr();
    busyNotification = ChatLine::Ptr();
    selClickedRow = ChatLine::Ptr();
    selFirstRow = ChatLine::Ptr();
    selLastRow = ChatLine::Ptr();
}

/* 历史清空、索引归零后重建视图。
 *
 * 崩溃转储给出的调用链：ChatWidget::renderItem -> loadHistoryIntoSessionChatLog
 * -> 崩溃在取内容，出错指令以消息行为基址读成员，即拿到野指针。
 *
 * 索引已归零而行容器仍按旧索引建立，两者错位，必须整体重建。
 * 重建前先把所有指向旧行的引用清掉，避免重建过程中又被用到。
 */
void ChatWidget::rebuildAfterHistoryReset()
{
    resetLineReferences();
    clear();

    // 行容器与索引已归零，重建布局基准，前缀可信标记一并作废
    layoutPrefixValidCount = 0;
    layoutPrefixValidWidth = -1.0;
    lastLayoutWidth = -1.0;
    workerStartIndex = 0;
    workerLastIndex = 0;
    layoutGeneration++;

    updateSceneRect();
}

void ChatWidget::clear()
{
    pendingLayoutStart = -1;
    lastObservedNextIdx = chatLog.getNextIdx();
    qDebug() << "[CrashTrace] ChatWidget::clear ENTER";
    /* 清空视图状态：交由同一组件处理，不在此处散写 */
    resetLineReferences();
    clearSelection();

    if (workerTimer->isActive()) {
        workerTimer->stop();
        workerAnchorLine = ChatLine::Ptr();
    }

    renderSliceTimer->stop();

    renderJobQueue.clear();
    // 【修复闪屏】整表清空后内容指纹表必须一起作废，
    // 否则重新渲染时会被误判成"内容没变"而整片跳过，聊天区就空了。
    renderedItemSignature.clear();
    stickBottomAfterRender = false;
    expandingWindow = false;

    // 【黑屏修复·配套】clear() 把所有行都从 storage 移除了，前缀可信标记必须
    // 一起清零。旧代码漏了这一步：clear() 之后 layoutPrefixValidCount 仍保留着
    // clear 之前的大数值，后续第一次 layout() 会误判"前缀可信"，拿已被移除的行
    // 的坐标当锚点，把整段历史压到 y≈0（实测场景高度 6679 -> 53、滚动条 max=0），
    // 表现为一进会话就黑屏且滚不动。
    layoutPrefixValidCount = 0;
    layoutPrefixValidWidth = -1.0;
    lastLayoutWidth = -1.0;
    /* 【修复·连闪】workerLayoutWidth 是"上一次真正排版用过的行宽"，
     * 是判断宽度是否真的变了的基准。clear() 里若把它一并清成 -1，
     * 后续每次 resize 都会因为"基准无效"而判成"行宽变了"，
     * 触发一次多余的整场重排 —— 实测就是连闪三下的来源。
     * 这里刻意保留它：会话内容清空，但"行宽没变"这件事依然成立。 */
    workerLastIndex = 0;
    workerStartIndex = 0;
    layoutGeneration++;

    setScene(scene);
    scrollMonitoringEnabled = true;
    renderCompletionFns.clear();

      for (auto it = chatLineStorage->begin(); it != chatLineStorage->end();) {
          /* 【崩溃修复】槽位可能为空（分页卸载/重建过程会留下空位），
           * 对空槽位调用成员函数即空指针崩溃 —— 现场崩溃点正是
           * ChatLine::getContent 入口，异常码 0xc0000005。先判空再操作。 */
          if (*it == nullptr) {
              it = chatLineStorage->erase(it);
              continue;
          }
          if (!isActiveFileTransfer(*it)) {
              (*it)->removeFromScene();
              it = chatLineStorage->erase(it);
          } else {
              it++;
          }
      }

    visibleLines.clear();
    stbLocked = true;

    setTypingNotification();
    checkVisibility();
    updateSceneRect();

    emit renderFinished();
}

void ChatWidget::reloadMessages()
{
    clear();
    const ChatLogIdx begin =
        clampedAdd(chatLog.getNextIdx(), -settings.getChatMaxWindowSize(), chatLog);
    renderMessages(begin, chatLog.getNextIdx());
    scrollToBottom();
}

void ChatWidget::refreshAvatars()
{
    refreshTypingAvatar();
    if (!chatLineStorage->hasIndexedMessage()) {
        return;
    }
    const auto end = std::min(chatLineStorage->lastIdx() + 1, chatLog.getNextIdx());
    QMap<QString, QPixmap> avatars;
    for (auto idx = std::max(chatLineStorage->firstIdx(), chatLog.getFirstIdx()); idx < end; idx = idx + 1) {
        if (!chatLineStorage->contains(idx)) continue;
        auto* message = dynamic_cast<ChatMessage*>((*chatLineStorage)[idx].get());
        if (message == nullptr || !message->hasSenderAvatar()) continue;
        const auto& item = chatLog.at(idx);
        if (item.getContentType() != ChatLogItem::ContentType::message
            && item.getContentType() != ChatLogItem::ContentType::fileTransfer) continue;
        const auto key = item.getSender().toString();
        if (!avatars.contains(key)) {
            QPixmap avatar = avatarProvider ? avatarProvider(item.getSender()) : QPixmap();
            if (avatar.isNull())
                avatar = generateLetterAvatar(item.getDisplayName(), 96, item.getSender().getByteArray());
            avatars.insert(key, avatar);
        }
        message->setSenderAvatar(avatars.value(key));
    }
}

void ChatWidget::copySelectedText(bool toSelectionBuffer) const
{
    qDebug() << "[CopyDebug] copySelectedText called, selectingMessages=" << selectingMessages
             << "selectedCount=" << selectedMessageIdxs.size();
    const QString text = selectedTextForCopy();
    qDebug() << "[CopyDebug] text length=" << text.length() << "isNull=" << text.isNull()
             << "isEmpty=" << text.isEmpty();
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard == nullptr)
        return;

    // 【自定义】文件消息复制：检测选中消息是否包含文件，写入文件URL到剪贴板
    QList<QUrl> fileUrls;
    auto collectFileUrl = [&](ChatLine::Ptr line) {
        if (!line || line->content.size() < 2 || line->content[1] == nullptr)
            return;
        auto* proxy = qobject_cast<ChatLineContentProxy*>(line->content[1]);
        if (proxy && proxy->getWidgetType() == ChatLineContentProxy::FileTransferWidgetType) {
            auto* ftWidget = qobject_cast<FileTransferWidget*>(proxy->getWidget());
            if (ftWidget) {
                const QString fp = ftWidget->getFilePath();
                if (!fp.isEmpty()) {
                    fileUrls.append(QUrl::fromLocalFile(fp));
                }
            }
        }
    };

    // 【修复局部复制】气泡消息常常同时含文字与文件/图片代理。
    // 原写法只要 collectFileUrl 命中就整段走文件分支：
    // 上面 getSelectedText() 取到的用户局部选区（"复制其中一个词"）被丢弃，
    // 剪贴板里只剩完整文件路径 —— 表现就是"想复制一句话却复制出整个气泡"。
    // 现在只在没有文字选区时回落到文件/URL 复制：
    // 用户明确选中了文字，就复制文字；什么都没选时才把文件当复制对象。
    const bool hasTextSelection = !text.isEmpty();
    if (!hasTextSelection) {
        if (selectingMessages && !selectedMessageIdxs.isEmpty()) {
            for (const auto& idx : selectedMessageIdxs) {
                if (chatLineStorage->contains(idx)) {
                    collectFileUrl((*chatLineStorage)[idx]);
                }
            }
        } else if (selectionMode == SelectionMode::Precise && selClickedRow) {
            collectFileUrl(selClickedRow);
        }
    }

    if (!fileUrls.isEmpty()) {
        auto* mimeData = new QMimeData();
        mimeData->setUrls(fileUrls);
        // 同时写入纯文本文件名作为回退
        QStringList names;
        for (const auto& u : fileUrls) names.append(u.toLocalFile());
        mimeData->setText(names.join(QStringLiteral("\n")));
        clipboard->setMimeData(mimeData, toSelectionBuffer ? QClipboard::Selection : QClipboard::Clipboard);
        qDebug() << "[CopyFile] copied" << fileUrls.size() << "file URLs to clipboard";
        return;
    }

    copyText(text, toSelectionBuffer);
}

void ChatWidget::setTypingNotificationVisible(bool visible)
{
    const bool changed = typingNotificationVisible != visible;
    typingNotificationVisible = visible;
    if (typingNotification == nullptr) setTypingNotification();
    if (typingNotification.get() != nullptr) {
        if (visible) refreshTypingAvatar();
        if (visible) {
            if (typingNotification->getContent(0))
                typingNotification->getContent(0)->setOpacity(typingReserveProgress);
            typingNotification->setVisible(true);
        }
        if (auto* indicator = dynamic_cast<TypingIndicator*>(typingNotification->getContent(0)))
            indicator->setActive(visible && isVisible());
        updateTypingNotification();
        if (changed) {
            if (!typingReserveAnimation) {
                typingReserveAnimation = new QVariantAnimation(this);
                typingReserveAnimation->setDuration(180);
                typingReserveAnimation->setEasingCurve(QEasingCurve::InOutCubic);
                connect(typingReserveAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
                    typingReserveProgress = value.toReal();
                    if (typingNotification && typingNotification->getContent(0))
                        typingNotification->getContent(0)->setOpacity(typingReserveProgress);
                    updateSceneRect();
                    updateTypingNotification();
                    checkVisibility();
                    updateBackToBottomButton();
                });
                connect(typingReserveAnimation, &QVariantAnimation::finished, this, [this] {
                    if (!typingNotificationVisible && typingNotification) typingNotification->setVisible(false);
                });
            }
            typingReserveAnimation->stop();
            typingReserveAnimation->setStartValue(typingReserveProgress);
            typingReserveAnimation->setEndValue(visible ? 1.0 : 0.0);
            typingReserveAnimation->start();
        }
    }
}

void ChatWidget::setTypingNotificationName(const QString& displayName)
{
    if (typingPeers.isEmpty()) typingPeers.append({typingSender, displayName});
    if (typingPeers.size() == 1) typingPeers[0].second = displayName;
    if (!typingNotification) setTypingNotification();
    refreshTypingAvatar();
    updateTypingNotification();
}

void ChatWidget::setTypingNotificationSender(const ToxPk& sender, const QString& displayName)
{
    typingSender = sender;
    typingPeers = {{sender, displayName}};
    if (!typingNotification) setTypingNotification();
    refreshTypingAvatar();
}

void ChatWidget::setTypingNotificationParticipants(const QVector<QPair<ToxPk, QString>>& peers)
{
    typingPeers = peers;
    setTypingNotificationVisible(!peers.isEmpty());
}

void ChatWidget::refreshTypingAvatar()
{
    if (!typingNotificationVisible || !typingNotification) return;
    auto* indicator = dynamic_cast<TypingIndicator*>(typingNotification->getContent(0));
    if (!indicator) return;
    QVector<QPair<QPixmap, QString>> participants;
    for (int i = 0; i < typingPeers.size(); ++i) {
        const auto& peer = typingPeers[i];
        QPixmap avatar;
        if (i < 4) {
            avatar = avatarProvider && !peer.first.isEmpty() ? avatarProvider(peer.first) : QPixmap();
            if (avatar.isNull()) avatar = generateLetterAvatar(peer.second, 96, peer.first.getByteArray());
        }
        participants.append({avatar, peer.second});
    }
    indicator->setParticipants(participants);
}

void ChatWidget::scrollToLine(ChatLine::Ptr line)
{
    if (line.get() == nullptr)
        return;

    updateSceneRect();
    verticalScrollBar()->setValue(line->sceneBoundingRect().top());
}

void ChatWidget::restoreViewportAroundAnchor(const ChatLine::Ptr& anchor, qreal oldAnchorTop)
{
    if (anchor.get() == nullptr)
        return;

    // 锚点行在重排中移动了多少，就把视口同步移动多少：用户正在看的内容原地不动，
    // 重排期间用户自己滚过的距离也一并保留。
    // 【修复】旧实现是 scrollToLine(anchor)，强行把锚点行顶到视口上沿，完全无视
    // "重排期间用户又滚了多少"和"上方新增了多高"，于是向上翻历史时视口被一把
    // 拽到半中间（用户反馈"反弹"），怎么也滚不到最顶。
    auto* bar = verticalScrollBar();
    const qreal delta = anchor->sceneBoundingRect().top() - oldAnchorTop;
    const int target = bar->value() + qRound(delta);
    bar->setValue(std::clamp(target, bar->minimum(), bar->maximum()));
}

void ChatWidget::selectAll()
{
    qDebug() << "[CopyDebug] selectAll() called: empty=" << chatLineStorage->empty()
             << "isBubble=" << isBubbleLayout()
             << "storageSize=" << chatLineStorage->size();
    if (chatLineStorage->empty())
        return;

    // 【自定义】气泡模式下全选：进入选择消息模式并选中所有消息
    if (isBubbleLayout()) {
        setSelectingMessages(true);
        selectedMessageIdxs.clear();

        // 【修复全选只能选中约 50 条】原来这里遍历的是 *chatLineStorage，
        // 而 storage 是「当前已渲染的滑动窗口」（实测恒为 50 行），窗口之外的历史
        // 根本不在选中集合里，于是「全选」实际只选中了当前看得见的那几十条。
        // 真正的消息全集在 chatLog 里，索引区间是 [getFirstIdx(), getNextIdx())。
        // 选中态按 idx 记录，updateMessageSelectionBars() 已有
        // 「!chatLineStorage->contains(idx) 就跳过」的保护，所以未渲染的行不会画勾，
        // 用户向上滚到那里时会自动显示为已勾选。
        const ChatLogIdx end = chatLog.getNextIdx();
        for (ChatLogIdx idx = chatLog.getFirstIdx(); idx < end; idx = idx + 1) {
            const ChatLogItem& item = chatLog.at(idx);
            // 与转发逻辑(onForwardSelectedTriggered)保持一致：只选真正可转发的消息
            if (item.getContentType() != ChatLogItem::ContentType::message) {
                continue;
            }
            if (item.getContentAsMessage().message.isRecalled) {
                continue;
            }
            selectedMessageIdxs.append(idx);
        }
        qDebug() << "[CopyDebug] selectAll: 完整会话选中 count=" << selectedMessageIdxs.size()
                 << "范围=[" << chatLog.getFirstIdx().get() << "," << end.get() << ")"
                 << "已渲染窗口=" << chatLineStorage->size();
        updateMessageSelectionBars();
        emit messageSelectionChanged();
        return;
    }

    // 普通模式：保持原有全选逻辑
    clearSelection();

    selectionMode = SelectionMode::Multi;
    selFirstRow = chatLineStorage->front();
    selLastRow = chatLineStorage->back();

    emit selectionChanged();
    updateMultiSelectionRect();
}

void ChatWidget::fontChanged(const QFont& font)
{
    for (const ChatLine::Ptr& l : *chatLineStorage) {
        l->fontChanged(font);
    }
}

void ChatWidget::updateMessageFont()
{
    const QFont messageFont = settings.getChatMessageFont();
    if (property("qtoxMessageFont").value<QFont>() == messageFont) return;
    setProperty("qtoxMessageFont", messageFont);
    fontChanged(messageFont);
    setTypingNotification();
    forceRelayout();
}

void ChatWidget::reloadTheme()
{
    setStyleSheet(style.getStylesheet("chatArea/chatArea.qss", settings));
    updateBackgroundBrush();
    selectionRectColor = style.selectionColors().overlay;
    selGraphItem->setBrush(QBrush(selectionRectColor));
    selGraphItem->setPen(QPen(Qt::NoPen));
    setTypingNotification();

    for (const ChatLine::Ptr& l : *chatLineStorage) {
        l->reloadTheme();
    }
    updateMessageFont();

    // 【自定义】主题切换后立即按新主题重绘勾选圆圈与选中高亮，保证始终跟随当前主题
    if (selectingMessages) {
        updateMessageSelectionBars();
    }

    // 【自定义】回到最新按钮颜色跟随主题（构造函数中该按钮可能尚未创建）
    if (backToBottomBtn) {
        const QColor backGreen = style.controlAccent(Style::ColorPalette::TransferGood);
        backToBottomBtn->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: %1; border: none; border-radius: 15px;"
            " min-width: 30px; max-width: 30px; min-height: 30px; max-height: 30px; }"
            "QPushButton:hover { background-color: %2; border: none; border-radius: 15px; }")
            .arg(backGreen.name(), backGreen.darker(115).name()));
    }

    // 【自定义】主题切换后刷新勾选圆圈/竖条颜色，保证任何主题下都清晰
    if (selectingMessages) {
        updateMessageSelectionBars();
    }
}

void ChatWidget::refreshBackground()
{
    // 换主题会重算样式表并重置背景画刷/调色板，这里重建一次背景状态，
    // 使用户自定义的背景图不因换主题而失效。
    if (backgroundDeferToParent) {
        // 让位模式：本体与 viewport 都要透明，否则深色主题下视图本体会刷成
        // 纯黑盖住下层背景。样式表重置后需重新应用一次。
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAutoFillBackground(false);
        if (viewport() != nullptr) {
            viewport()->setAttribute(Qt::WA_NoSystemBackground, true);
            viewport()->setAttribute(Qt::WA_TranslucentBackground, true);
            viewport()->setAutoFillBackground(false);
        }
        setStyleSheet(QStringLiteral("QAbstractScrollArea, QAbstractItemView"
                                     " { background: transparent; border: none; }"));
    }
    updateBackgroundBrush();
    viewport()->update();
}

void ChatWidget::updateBackgroundBrush()
{
    if (backgroundDeferToParent) {
        setBackgroundBrush(Qt::NoBrush);
    } else if (backgroundPixmap.isNull()) {
        setBackgroundBrush(QBrush(style.getColor(Style::ColorPalette::GroundBase), Qt::SolidPattern));
    } else {
        setBackgroundBrush(Qt::NoBrush);
    }
}

void ChatWidget::setBackgroundImage(const QString& path)
{
    if (backgroundImagePath == path) {
        return;
    }
    backgroundImagePath = path;
    if (path.isEmpty()) {
        backgroundPixmap = QPixmap();
    } else {
        backgroundPixmap = QPixmap(path);
        if (backgroundPixmap.isNull()) {
            qWarning() << "Failed to load chat background image:" << path;
        } else {
            // 【健壮性】手机拍摄照片动辄 4000×3000 以上，QImage→QPixmap 是
            // 每像素 4 字节常驻内存，多个聊天窗口各存一份很容易把内存吃穿，
            // 在内存较小的机器上会直接被系统杀掉（表现为"一点开就崩溃"）。
            // 背景最终只按控件大小缩放显示，超过 3840 的长边没有任何收益，
            // 这里在载入时一次性等比降采样，既省内存也避免每帧平滑缩放的开销。
            constexpr int kMaxBackgroundEdge = 3840;
            if (backgroundPixmap.width() > kMaxBackgroundEdge
                || backgroundPixmap.height() > kMaxBackgroundEdge) {
                const QPixmap scaled = backgroundPixmap.scaled(
                    kMaxBackgroundEdge, kMaxBackgroundEdge, Qt::KeepAspectRatio,
                    Qt::SmoothTransformation);
                if (!scaled.isNull()) {
                    qInfo() << "聊天背景图过大，已等比缩小:" << backgroundPixmap.size() << "->"
                            << scaled.size() << path;
                    backgroundPixmap = scaled;
                }
            }
        }
    }
    updateBackgroundBrush();
    viewport()->update();
}

void ChatWidget::drawBackground(QPainter* painter, const QRectF& rect)
{
    // 让位模式：背景由外层容器（GenericChatForm）绘制，本控件不画背景。
    if (backgroundDeferToParent) {
        return;
    }
    if (backgroundPixmap.isNull()) {
        QGraphicsView::drawBackground(painter, rect);
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform);

    // 【修复背景不铺满】drawBackground 只在场景矩形范围内被调用，而场景矩形
    // 的高度由消息内容决定：消息少时它比视口矮，超出的上下区域根本不会进入
    // drawBackground，于是露出主题底色形成大片空白（上下都有）。
    // 这里把绘制范围改成「整个视口」在场景坐标系中的矩形，并让它与传入的
    // rect 取并集，保证任何情况下整块消息区都被背景图覆盖。
    QRectF paintRect = mapToScene(viewport()->rect()).boundingRect();
    if (!rect.isNull() && !rect.isEmpty()) {
        paintRect = paintRect.united(rect);
    }

    const QSizeF pixSize(backgroundPixmap.size());
    if (pixSize.width() > 0.0 && pixSize.height() > 0.0 && !paintRect.isEmpty()) {
        // cover：保持纵横比缩放并居中铺满整个聊天区
        const qreal scale =
            qMax(paintRect.width() / pixSize.width(), paintRect.height() / pixSize.height());
        const QSizeF scaledSize = pixSize * scale;
        QRectF target(paintRect.center(), scaledSize);
        target.moveCenter(paintRect.center());
        painter->drawPixmap(target, backgroundPixmap, QRectF(QPointF(0, 0), pixSize));
    }
    painter->restore();
}

void ChatWidget::startSearch(const QString& phrase, const ParameterSearch& parameter)
{
    disableSearchText();

    bool bForwardSearch = false;
    switch (parameter.period) {
    case PeriodSearch::WithTheFirst: {
        bForwardSearch = true;
        searchPos.logIdx = chatLog.getFirstIdx();
        searchPos.numMatches = 0;
        break;
    }
    case PeriodSearch::WithTheEnd:
    case PeriodSearch::None: {
        bForwardSearch = false;
        searchPos.logIdx = chatLog.getNextIdx();
        searchPos.numMatches = 0;
        break;
    }
    case PeriodSearch::AfterDate: {
        bForwardSearch = true;
        searchPos.logIdx = firstItemAfterDate(parameter.date, chatLog);
        searchPos.numMatches = 0;
        break;
    }
    case PeriodSearch::BeforeDate: {
        bForwardSearch = false;
        searchPos.logIdx = firstItemAfterDate(parameter.date, chatLog);
        searchPos.numMatches = 0;
        break;
    }
    }

    if (bForwardSearch) {
        onSearchDown(phrase, parameter);
    } else {
        onSearchUp(phrase, parameter);
    }
}

void ChatWidget::onSearchUp(const QString& phrase, const ParameterSearch& parameter)
{
    auto result = chatLog.searchBackward(searchPos, phrase, parameter);
    handleSearchResult(result, SearchDirection::Up);
}

void ChatWidget::onSearchDown(const QString& phrase, const ParameterSearch& parameter)
{
    auto result = chatLog.searchForward(searchPos, phrase, parameter);
    handleSearchResult(result, SearchDirection::Down);
}

void ChatWidget::handleSearchResult(SearchResult result, SearchDirection direction)
{
    if (!result.found) {
        emit messageNotFoundShow(direction);
        return;
    }

    disableSearchText();

    searchPos = result.pos;

    auto selectText = [this, result] {
        // With fast changes our callback could become invalid, ensure that the
        // index we want to view is still actually visible
        if (!chatLineStorage->contains(searchPos.logIdx))
            return;

        auto msg = (*chatLineStorage)[searchPos.logIdx];
        scrollToLine(msg);

        // 【自定义】气泡模式下文本列索引不同，改用 getContentColumn()
        auto* msgObj = dynamic_cast<ChatMessage*>(msg.get());
        const int textCol = msgObj != nullptr ? msgObj->getContentColumn() : 1;
        auto* text = qobject_cast<Text*>(msg->getContent(textCol));
        /* 【崩溃修复】getContent 列号越界时返回空指针，
         * 直接调用会崩溃（现场崩溃点即 ChatLine::getContent）。 */
        if (text != nullptr) {
            text->selectText(result.exp, std::make_pair(result.start, result.len));
        }
    };

    // If the requested element is visible the render completion callback will
    // not be called, we need to figure out which path we're going to take
    // before we take it.
    if (chatLineStorage->contains(searchPos.logIdx)) {
        jumpToIdx(searchPos.logIdx);
        selectText();
    } else {
        renderCompletionFns.emplace_back(selectText);
        jumpToIdx(searchPos.logIdx);
    }
}

void ChatWidget::forceRelayout()
{
    startResizeWorker(true);
}

void ChatWidget::checkVisibility()
{
    if (hoveredLine != nullptr) {
        setLineActionButtonsVisible(hoveredLine.get(), false);
        hoveredLine.reset();
    }
    if (chatLineStorage->empty())
        return;

    // find first visible line
    auto lowerBound = std::lower_bound(chatLineStorage->begin(), chatLineStorage->end(),
                                       getVisibleRect().top(), ChatLine::lessThanBSRectBottom);

    // find last visible line
    auto upperBound = std::lower_bound(lowerBound, chatLineStorage->end(),
                                       getVisibleRect().bottom(), ChatLine::lessThanBSRectTop);

    // set visibility
    QList<ChatLine::Ptr> newVisibleLines;
    for (auto itr = lowerBound; itr != upperBound; ++itr) {
        newVisibleLines.append(*itr);

        if (!visibleLines.contains(*itr))
            (*itr)->visibilityChanged(true);

        visibleLines.removeOne(*itr);
    }

    // these lines are no longer visible
    for (const ChatLine::Ptr& line : visibleLines)
        line->visibilityChanged(false);

    visibleLines = newVisibleLines;

    if (!visibleLines.isEmpty()) {
        emit firstVisibleLineChanged(visibleLines.at(0));
    }
}

void ChatWidget::scrollContentsBy(int dx, int dy)
{
    QGraphicsView::scrollContentsBy(dx, dy);
    if (updatingSceneRect) {
        return;
    }
    checkVisibility();
    updateBackToBottomButton();

    /* 分页：向上滚动接近顶部时由桥接层判断是否装回更早一批 */
    if (pagingBridge_ != nullptr) {
        PagingWindowState state;
        state.firstIdx = chatLog.getFirstIdx();
        state.nextIdx = chatLog.getNextIdx();
        state.distanceFromTop = distanceFromTop();
        pagingBridge_->onScrolled(state);
    }
}

/* ==========================================================================
 * 分页加载：本类只提供渲染层能力，策略与触发在外部组件
 *
 *   PagedHistoryLoader  决定「窗口多大 / 何时加载 / 何时回收」
 *   ChatLogPagingBridge 把策略事件翻译成本类的渲染动作
 *
 * 这里保留的都是纯渲染动作与状态查询，不含任何策略判断。
 * ========================================================================== */

bool ChatWidget::workerTimerBusy() const
{
    return workerTimer->isActive();
}

bool ChatWidget::renderSliceBusy() const
{
    return renderSliceTimer->isActive();
}

/**
 * @brief 视口左上角在场景坐标里的 y（距顶像素）
 *
 * 用 mapToScene(QPoint(0,0)).y() 而非 verticalScrollBar()->value()：
 * 场景自身原点不在 0（calculateSceneRect 的 top 通常是负的 margins.top），
 * 直接拿滚动条值当「距顶」会在场景滚动后失准。
 */
qreal ChatWidget::distanceFromTop() const
{
    return mapToScene(QPoint(0, 0)).y() - sceneRect().top();
}

/**
 * @brief 摘掉被回收 idx 区间的渲染行
 *
 * 与 removeLines() 的区别：不带「目标不在渲染窗口内就返回」的短路。
 * 被回收的行恰恰常是用户还没滚到、尚未渲染的那些，那种情况下仍需要
 * 走完流程（至少要触发一次重排），否则残留的 ChatLine 会指向已回收的
 * ChatLogItem，下次 layout() 读到已销毁对象 —— 访问违规 0xC0000005。
 *
 * @note 调用前对应的 ChatLogItem 已被 erase，顺序不能颠倒。
 */
void ChatWidget::dropEvictedRenderedLines(ChatLogIdx begin, ChatLogIdx end)
{
    bool removedAny = false;
    if (chatLineStorage->hasIndexedMessage()) {
        for (ChatLogIdx idx = begin; idx < end; ++idx) {
            if (!chatLineStorage->contains(idx)) {
                continue;
            }
            auto it = chatLineStorage->find(idx);
            if (it == chatLineStorage->end()) {
                continue;
            }
            (*it)->removeFromScene();
            chatLineStorage->erase(it);
            removedAny = true;
        }
    }

    /* 删到行才重排：没删到说明被回收区间完全在渲染窗口外，
     * 此时 storage 与场景都还是自洽的，不需要重排。 */
    if (removedAny && chatLineStorage->hasIndexedMessage()) {
        layout(0, chatLineStorage->size(), useableWidth());
        updateSceneRect();
        checkVisibility();
    }
}

/* 【自定义】回到最新按钮：定位在视口右下角，离开底部显示、回到底部隐藏 */
// 靠近底部 = 距底部不超过 1/3 视口高度(下限 60px)。
// 与 updateBackToBottomButton() 同一口径: 图片加载/滚动条抖动/range 变化都会让
// value 差几像素到不了 maxVal, 用精确相等判粘底会被这种抖动永久误判成"用户滚开了"。
bool ChatWidget::isNearBottom() const
{
    QScrollBar* bar = verticalScrollBar();
    if (!bar) {
        return true;
    }
    // 这里的宽松阈值（视口 1/3）是给"回到底部"按钮的显示判定用的：
    // 离底还有一段距离时就把按钮露出来，符合直觉。
    // 注意不要拿它去判"粘底请求位"—— 那会让用户往上滚三分之一屏仍被当成贴底，
    // 粘底永远解不开（见 onScrollValueChanged 里的说明）。
    const int threshold = qMax(viewport()->height() / 3, 60);
    return bar->maximum() - bar->value() <= threshold;
}

void ChatWidget::updateBackToBottomButton()
{
    if (backToBottomBtn == nullptr) {
        return;
    }
#ifdef Q_OS_ANDROID
    MobileScroll::placeFloatingButton(this, viewport(), backToBottomBtn, qRound(8 * Style::uiScaleFactor()));
#else
    const QPoint vpPos = viewport()->pos();
    backToBottomBtn->move(vpPos.x() + viewport()->width() - 38,
                          vpPos.y() + viewport()->height() - 38);
#endif

    QScrollBar* bar = verticalScrollBar();
    if (isNearBottom()) {
        backToBottomBtn->hide();
    } else {
        backToBottomBtn->show();
    }
}

void ChatWidget::resizeEvent(QResizeEvent* ev)
{
    // 后台群聊首次布局、输入框高度变化均属于几何更新，不是用户上翻历史。
    const QScopedValueRollback<bool> viewGeometry(updatingSceneRect,
                                                 updatingSceneRect || isGroupChat);
    bool stb = stickToBottom();

    // 【诊断】跳动溯源：整场重排有三个入口，全部经过 startResizeWorker(true)，
    // 但只有 resizeEvent 能在日志里看出"是谁把视口高度改了"。这里先把触发前后的
    // 关键量打全，再由 startResizeWorker 打出 relayoutFromTop 结论，两条日志合看
    // 即可判断本次整场重排是"输入框变高"还是"窗口真的变窄"。
    const qreal preUseableW = useableWidth();
    const int preViewH = viewport()->height();
    const int preValue = verticalScrollBar()->value();
    const int preMax = verticalScrollBar()->maximum();
    const bool preStb = stickToBottomRequested;
    const bool preWorkerBusy = workerTimer->isActive();

// 【防跳动】先记下视口高度变化量，粘底判定要用它扣掉程序化位移。
  // 只改高度不改滚动条范围时，distToBottom 会凭空多出这个差值。
  //
  // 【根因修复·2026-10-10】判据必须用"视口实际高度是否变化"（preViewportH 与
  // 事件处理后的 viewport()->height() 比较），**不能用 widget 自身尺寸**。
  //
  // 原实现写成 `ev->size().height() != ev->oldSize().height()`，于是：
  //   1) 日志里 517->517 这种"高度根本没变"的事件，也被判成高度变化
  //      → lastViewportHeightDelta 拿到 ±50 的过期值
  //      → 触发 viewH 517->517 的高度补偿 + 重新布局
  //      → 用户看到消息区整体忽闪一下
  //   2) 更糟的是 Qt 在 resize 后补发的 resizeEvent 里 oldSize 已是新值，
  //      同一份 delta 会被反复当成"正在变化"，放大成 467↔517 的持续振荡。
  //
  // 改为以视口真实高度为准后：高度没变就是没变，一个像素都不补偿、不重排。
  const int preViewportH = viewport()->height();
  lastViewportHeightDelta = 0;
  viewportHeightChanging = false;
  QTimer::singleShot(0, this, [this, preViewportH]() {
      const int delta = viewport()->height() - preViewportH;
      if (delta == 0) {
          // 视口高度没变 → 不存在需要补偿的位移。
          // 这是最高频的情况（纯滚动条宽度抖动、焦点切换等），
          // 必须彻底跳过，否则就是"发一条消息闪一下"的元凶。
          viewportHeightChanging = false;
          lastViewportHeightDelta = 0;
          return;
      }
      viewportHeightChanging = true;
      lastViewportHeightDelta = delta;
  });
  // 视口高度补偿只对本次 resizeEvent 引发的滚动事件有效。
  // Qt 在 resize 后还会补发若干 onScrollValueChanged，这里排一个 0 延迟定时器，
  // 等这些补发事件跑完之后立刻把标记复位。
  // 否则这个标记会一直挂着，直到下一次 resize 才被清掉；
  // 期间用户每一次真实滚动都会被减去那个早已过期的 delta，
  // 轻则把 distToBottom 算成负数（钳到 0，强制粘底，滚不动），
  // 重则让粘底状态在用户上翻时也不释放。
  QMetaObject::invokeMethod(
      this, [this]() { viewportHeightChanging = false; lastViewportHeightDelta = 0; },
      Qt::QueuedConnection);

    if (ev->size().width() != ev->oldSize().width()) {
        // 【修复发/收消息时历史消息整体闪一下】宽度变了不等于要整场重排。
        // 旧实现只看 widget 宽度变化就 startResizeWorker(true)，而纵向滚动条出现/消失
        // 同样会让 widget 宽度抖 ±滚动条宽度（实测 574↔578，差 4px = sbHintW），
        // 于是形成死循环：场景塌到只剩一行 → 滚动条不再需要 → 视口变宽 → 触发整场重排
        // → 场景涨回 → 滚动条回来 → 视口变窄 → 又触发一次。
        // 用户看到的就是「发一条 / 收一条消息，历史消息整体忽闪一下然后才稳定」。
        // 判据不能靠 ev->oldSize() 反推旧行宽：日志实测反推会算出 562 甚至 -13（oldSize
        // 宽度为 0），全是误判；而 useableWidth() 在 574/578 两个方向上恒为 566。
        // 故直接和「各行上次实际排版所用的行宽」比较，没变就无需重排。
const qreal newUseableW = useableWidth();

      /* 【修复·窗口初始化期宽度抖动导致连续三次整场重排】
       *
       * 日志实测的一次闪跳：
       *     13:19:43.048  整场重排  -1 -> 801
       *     13:19:43.265  整场重排  -1 -> 811
       *     13:19:43.796  整场重排  811 -> 811   ← 宽度完全相同仍重排
       *
       * 原因有两层：
       *   1) 进会话时窗口尚未完成首次布局，widget 宽度在 819/823/819 之间抖动
       *      （差值来自纵向滚动条出现/消失）。每一次都被当成"行宽真的变了"，
       *      于是连续触发全量重排。
       *   2) 最致命的是第三次：811 -> 811，两边**完全相等**仍重排。
       *      因为上一轮重排尚未跑完，lastLayoutWidth 还停留在旧值，
       *      这次比较用的是过期基准。
       *
       * 处理：
       *   - 引入 kWidthJitterPx 容差。行宽在容差内的变化属于滚动条抖动，
       *     不重排（重排代价远大于这点视觉差）。
       *   - 重排已经在跑时，若新行宽与"本轮重排所用行宽"一致，直接跳过，
       *     避免重复排队。
       */
      // workerLastIndex > 0 表示至少有一行完成过排版（clear() 会把它清零）
      const bool hasLaidOutBefore = layoutPrefixValidCount > 0;

      /* 【根因修复·连闪三下】
       *
       * 日志实测（F 盘日志，10-12）：
       *     07:46:43.265  整场重排  -1 -> 857   (窗口 875)
       *     07:46:43.416  整场重排  -1 -> 867   (窗口 879)
       *     07:46:43.683  整场重排  -1 -> 867
       *
       * 上一版我只加了一个"行宽抖动容差"，但那个判断挂在 lastLayoutWidth 上，
       * 而 clear() 会把它重置成 -1 —— 于是 `lastLayoutWidth > 0.0` 不成立，
       * 抖动分支直接失效，落到下面的"无条件整场重排"。
       *
       * 换句话说：**我比较的基准是已被清零的无效值，等于每次都判"变了"。**
       *
       * 这里换用 workerLayoutWidth（本轮重排实际使用的行宽，未重排时为 -1）
       * 作为基准：只要和上一次真正排版用过的行宽一致，就说明这次 resize
       * 没带来新的宽度变化，不必重排。
       *
       * 容差取滚动条宽度量级：窗口 875 -> 879 是纵向滚动条出现/消失造成的，
       * 可用行宽随之变 857 -> 867。真实拖动窗口的位移远大于此。
       */
      static constexpr qreal kWidthJitterPx = 16.0;
      // 基准行宽：优先用本轮重排记录，没有则退回上次排版记录
      const qreal baseWidth = workerLayoutWidth > 0.0 ? workerLayoutWidth : lastLayoutWidth;

      if (baseWidth > 0.0 && qAbs(baseWidth - newUseableW) < kWidthJitterPx) {
          // 行宽与上次真正排版时基本一致（滚动条抖动 / 边框微调），无需重排。
          // 注意必须自成一支、后面不再继续判断 —— 否则会穿透到下面的
          // "行宽真的变了"分支，同一次抖动被算成两次重排（实测 691<->701 来回各排一次）。
          qDebug().nospace() << "[ChatFlicker] resizeEvent 行宽抖动"
                             << baseWidth << "->" << newUseableW
                             << "(容差 " << kWidthJitterPx << "px, 跳过整场重排)";
      } else if (!hasLaidOutBefore
                 || !qFuzzyCompare(baseWidth + 1.0, newUseableW + 1.0)) {
            startResizeWorker(true);
            workerLayoutWidth = newUseableW;  // 记录本轮重排的行宽，供上面的判断
            stb = false; // let the resize worker handle it
            qDebug() << "[ChatFlicker] resizeEvent 行宽真的变了 -> 整场重排"
                     << baseWidth << "->" << newUseableW;
        } else {
            qDebug() << "[ChatFlicker] resizeEvent 行宽未变（滚动条抖动）-> 跳过整场重排"
                     << "widgetW" << ev->oldSize().width() << "->" << ev->size().width()
                     << "useableW=" << newUseableW;
        }
} else {
        // 【诊断】宽度没变但仍进了 resizeEvent：只可能是视口高度变了（输入框增高、
        // 拖动分隔条、消息区重新可见）。这一支不触发整场重排，但会影响 isNearBottom()
        // 的阈值判定，是"粘底反复开合"的高发场景，单独打点。
        qDebug().nospace() << "[ChatFlicker] resizeEvent 宽度未变(ev=" << flickEventId
                           << ") viewH " << preViewH << "->" << viewport()->height()
                           << "useableW=" << useableWidth()
                           << "stb=" << preStb;
    }

    QGraphicsView::resizeEvent(ev);

    // 【防跳动】视口高度变化时不能直接 scrollToBottom()。
    // 旧实现无条件跳底：输入框增高 → 视口矮 75px → 这里跳一次底；
    // 输入框缩回 → 视口高 75px → 又跳一次底。两次跳动叠加 onScrollValueChanged
    // 里的粘底翻转（distToBottom 恒为 75 > 阈值 8），就形成日志里 observed 的
    // true->false->true 抖动 —— 消息区忽闪、历史消息突然窜进屏幕。
    //
    // 现在改成：worker 正在跨帧重排时完全不碰视口（重排收尾会自己钉底）；
    // 空闲时按高度差做精确补偿，保持"最新消息仍在底部"的视觉不变，且不经过
    // 粘底翻转路径。
    if (stb) {
        if (workerTimer->isActive()) {
            qDebug().nospace() << "[ChatFlicker] resizeEvent 高度变化但 worker 跨帧中"
                               << "-> 交给 worker 收尾统一钉底, 跳过本次滚动";
        } else if (lastViewportHeightDelta != 0) {
            // 视口变矮 -> 底部上移；变高 -> 底部下移。按差量精确补偿，
            // 保证底部那条消息在屏幕上不动。
            auto* bar = verticalScrollBar();
            // 视口变矮（delta<0）时滚动范围会变大，要继续贴底就得让 value 变大，
            // 所以是减去 delta。写成加号会朝反方向补偿，直接把视图推离底部。
            const int target = bar->value() - lastViewportHeightDelta;
            const int clamped = qBound(bar->minimum(), target, bar->maximum());
            if (clamped != bar->value()) {
                // updatingSceneRect 之外的程序化补偿：置位 monitoring 让
                // onScrollValueChanged 不把它当成用户滚动而解除粘底。
                scrollMonitoringEnabled = false;
                bar->setValue(clamped);
                scrollMonitoringEnabled = true;
                stickToBottomRequested = true;
                stbLocked = true;
            }
            qDebug().nospace() << "[ChatFlicker] resizeEvent 高度补偿"
                               << "delta=" << lastViewportHeightDelta
                               << "value=" << bar->value();
        } else {
            scrollToBottom();
        }
    }

    updateBusyNotification();
    updateBackToBottomButton();

    // 【诊断】跳动溯源：把 resize 前后的量并成一行，方便直接 diff 出
    // "是视口高度变化还是滚动条宽度变化"引起的位移。
    qDebug().nospace() << "[ChatFlicker] resizeEvent(ev=" << flickEventId << ")"
                       << "old=" << ev->oldSize().width() << "x" << ev->oldSize().height()
                       << "new=" << ev->size().width() << "x" << ev->size().height()
                       << "viewport=" << viewport()->width() << "x" << viewport()->height()
                       << "useableW=" << preUseableW << "->" << useableWidth()
                       << "sbHintW=" << verticalScrollBar()->sizeHint().width()
                       << "sbActualW=" << verticalScrollBar()->width()
                       << "value=" << preValue << "->" << verticalScrollBar()->value()
                       << "max=" << preMax << "->" << verticalScrollBar()->maximum()
                       << "stbLocked=" << preStb << "->" << stickToBottomRequested
                       << "stb=" << preStb << "->" << stickToBottom()
                       << "workerBusy=" << preWorkerBusy << "->" << workerTimer->isActive();
}

void ChatWidget::updateMultiSelectionRect()
{
    if (selectionMode == SelectionMode::Multi && selFirstRow && selLastRow) {
        QRectF selBBox;
        selBBox = selBBox.united(selFirstRow->sceneBoundingRect());
        selBBox = selBBox.united(selLastRow->sceneBoundingRect());

        if (selGraphItem->rect() != selBBox)
            scene->invalidate(selGraphItem->rect());

        selGraphItem->setRect(selBBox);
        selGraphItem->show();
    } else {
        selGraphItem->hide();
    }
}

void ChatWidget::updateTypingNotification()
{
    ChatLine* notification = typingNotification.get();
    if (notification == nullptr)
        return;

    // Anchor the indicator to the scene bottom so it scrolls with the latest
    // messages instead of following the viewport while reading history.
    const qreal h = notification->sceneBoundingRect().height();
    // Derive the viewport's bottom at the maximum scroll position. This also
    // works when the scene is shorter than the viewport and Qt centers it.
    const auto* bar = verticalScrollBar();
    const qreal latestBottom = getVisibleRect().bottom() + bar->maximum() - bar->value();
    const qreal posY = latestBottom - h - 4;
    /* 【崩溃根治】正在输入提示行可能被清空置空，排版前先判空 */
    if (notification == nullptr) {
        return;
    }
    // 整组提示统一右移，内部头像、动画和文字的间距保持不变。
    const qreal leftInset = qMin(qMax(qreal(0), useableWidth()),
                                 qreal(qRound(16 * Style::uiScaleFactor())));
    const qreal notificationWidth = qMax(qreal(0), useableWidth() - leftInset);
    notification->layout(notificationWidth, QPointF(leftInset, posY));
    const qreal laidOutHeight = notification->sceneBoundingRect().height();
    if (!qFuzzyCompare(h + 1.0, laidOutHeight + 1.0)) {
        notification->layout(notificationWidth, QPointF(leftInset, latestBottom - laidOutHeight - 4));
    }
}

void ChatWidget::updateBusyNotification()
{
    // reposition the busy notification (centered)
    /* 【崩溃根治】占位提示行可能被清空置空，排版前先判空 */
    if (busyNotification == nullptr) {
        return;
    }
    busyNotification->layout(useableWidth(), getVisibleRect().topLeft()
                                                 + QPointF(0, getVisibleRect().height() / 2.0));
}

ChatLine::Ptr ChatWidget::findLineByPosY(qreal yPos) const
{
    /*【命中校验·Bug 修复】原来二分找到"第一个底部不低于该纵坐标的行"就直接返回，
     * 不检查这个点是否真的落在该行的矩形内。点在两行之间的空隙（气泡间距、
     * 日期分隔行附近）时会返回相邻那条，于是右键操作落在隔壁消息上——
     * 表现为"点 D 的消息却对 F 的消息生效"，转发、复制、撤回、收藏全部错位。
     * 聊天记录分页加载后行持续增删重排，更容易撞上这个问题。
     *
     * 修法：以二分结果为中心，向前向后有限步搜索第一个真正包含该纵坐标的行；
     * 都包含不到就返回空指针，让调用方按"没点到消息"处理，
     * 绝不返回一条并不包含该点的消息。
     * 安全性：原有 9 处调用方都自带命中兜底（先判 content != nullptr，
     * 或对空指针做了保护），因此这里收紧语义不会让它们出错。 */
    constexpr int kMaxNeighbourSteps = 8;

    const auto first = chatLineStorage->begin();
    const auto last = chatLineStorage->end();

    // 二分定位：第一个底部不低于该纵坐标的行
    auto itr = std::lower_bound(first, last, yPos, ChatLine::lessThanBSRectBottom);
    if (itr == last) {
        return {};
    }

    // 向更靠上的方向回看（含二分结果本身），最多 kMaxNeighbourSteps 步
    auto it = itr;
    for (int step = 0; step <= kMaxNeighbourSteps; ++step) {
        const QRectF r = (*it)->sceneBoundingRect();
        if (r.top() <= yPos && yPos <= r.bottom()) {
            return *it;
        }
        if (it == first) {
            break;
        }
        --it;
    }

    // 再向更靠下的方向看，最多 kMaxNeighbourSteps 步
    it = itr;
    for (int step = 1; step <= kMaxNeighbourSteps; ++step) {
        ++it;
        if (it == last) {
            break;
        }
        const QRectF r = (*it)->sceneBoundingRect();
        if (r.top() <= yPos && yPos <= r.bottom()) {
            return *it;
        }
    }

    return {};
}

void ChatWidget::removeLines(ChatLogIdx begin, ChatLogIdx end, bool relayout)
{
    if (!chatLineStorage->hasIndexedMessage()) {
        // No indexed lines to remove
        return;
    }

    // 【崩溃修复】删除"最后一条"时不能被 clamp 吃掉。
    //
    // 原写法直接把 begin/end clamp 到 [firstIdx, lastIdx+1]：
    // 取消录音删的是 lastVoiceRecordStartIdx，它恒为最后一条系统消息的 idx，
    // clamp 后 begin == end == lastIdx，下面的 for(idx=begin; idx<end; ++idx)
    // 一次都不跑 —— chatLineStorage 里那条 ChatLine 删不掉，而存储层
    // SessionChatLog::items 已把对应 ChatLogItem erase 掉，留下悬垂引用，
    // 随后的 layout() 读它就崩（实测：删除录音后进程硬崩，无 Qt 异常输出）。
    //
    // 修法分两步：
    //   1) begin 超出已渲染窗口（比 lastIdx 还大）才真的无事可做，直接返回；
    //      注意不能用 contains(begin) 判断 —— 它对"尚未被渲染的合法 idx"
    //      也返回 false，而那种情况恰恰需要继续走后面的 clamp。
    //   2) clamp 后若 end <= begin，把 end 撑到 begin+1，保证循环体至少跑一次。
    if (begin > chatLineStorage->lastIdx()) {
        return;
    }

    begin = std::max<ChatLogIdx>(begin, chatLineStorage->firstIdx());
    end = std::min<ChatLogIdx>(end, chatLineStorage->lastIdx() + 1);
    if (end <= begin) {
        end = begin + 1;
    }

    // NOTE: Optimization potential if this find proves to be too expensive.
    // Batching all our erases into one call would be more efficient
    // 按索引边界删除：每次 erase 都会让 lines 的迭代器失效，循环条件里重新 find(end)
    // 一旦 end 所在消息被连带删除，find(end) 就返回 end()，循环会一路删空整个窗口。
    for (ChatLogIdx idx = begin; idx < end; ++idx) {
        if (!chatLineStorage->contains(idx)) {
            continue;
        }
        auto it = chatLineStorage->find(idx);
        if (it == chatLineStorage->end()) {
            continue;
        }
        (*it)->removeFromScene();
        chatLineStorage->erase(it);
        // 【修复闪屏】行被删了，它的指纹也必须删掉，
        // 否则同一下标后来装进别的消息时会被误判成"没变"而跳过渲染。
        renderedItemSignature.erase(idx);
    }

    /* 【分页回收·前端孤行清理】回收最旧的一批消息时，原本位于它们前面的日期行
     * 不会跟着被回收（它没有消息索引，上面那个按索引删除的循环碰不到它），
     * 于是留在最前面成了孤行：它标记的那一天消息已经不在窗口里，表现为
     * 顶部冒出一条与下面消息对不上的日期，甚至两条日期行紧挨着。
     * 这里把这类孤行清掉；可能连续多条，所以用循环。
     * 必须先 removeFromScene 再从存储删除，否则会在场景里留下残影。 */
    while (ChatLine::Ptr orphan = chatLineStorage->frontOrphanedDateLine()) {
        orphan->removeFromScene();
        chatLineStorage->popFrontDateLine();
    }

    // We need to re-layout anything that is after any line we removed. We could
    // probably be smarter and try to only re-render anything under what we
    // removed, but with the sliding window there doesn't seem to be much need
    if (relayout && chatLineStorage->hasIndexedMessage() && begin <= chatLineStorage->lastIdx()) {
        layout(0, chatLineStorage->size(), useableWidth());
    }
}

QRectF ChatWidget::calculateSceneRect() const
{
    // 【修复忽闪+裁切】取"最后一行真实底部"与"当前 back() 几何"的较大者。
    // back() 刚被插入/重建还没 layout() 时坐标在 y≈0，单用它会把场景从 20407
    // 塌成 284 并让 Qt 把滚动重置到 0（整段历史空白一帧）；反过来刚 clear() 完
    // 旧值可能偏大，取 max 只会短暂多留空白，不会忽闪也不会裁切。
    qreal bottom = 0.0;
    qreal top = 0.0;
    if (!chatLineStorage->empty()) {
        top = chatLineStorage->front()->sceneBoundingRect().top();
        bottom = chatLineStorage->back()->sceneBoundingRect().bottom();
    }

    // 仅为可见输入提示预留空间，隐藏后的旧高度不能继续扩展历史范围。
    if (typingNotification && typingReserveProgress > 0.0)
        bottom += (typingNotification->sceneBoundingRect().height() + lineSpacing) * typingReserveProgress;

    return {
        static_cast<qreal>(-margins.left()),
        top - margins.top(),
        useableWidth(),
        bottom - top + margins.bottom() + margins.top(),
    };
}

void ChatWidget::onSelectionTimerTimeout()
{
    const int scrollSpeed = 10;

    switch (selectionScrollDir) {
    case AutoScrollDirection::Up:
        verticalScrollBar()->setValue(verticalScrollBar()->value() - scrollSpeed);
        break;
    case AutoScrollDirection::Down:
        verticalScrollBar()->setValue(verticalScrollBar()->value() + scrollSpeed);
        break;
    default:
        break;
    }
    if (selectionScrollDir != AutoScrollDirection::NoDirection
        && selectionMode != SelectionMode::None)
        updateDragSelection(mapToScene(viewport()->mapFromGlobal(QCursor::pos())));
}

void ChatWidget::onWorkerTimeout()
{
    const uint32_t generation = layoutGeneration;
    // 【黑屏修复】每帧只排 50 行, 历史 137 行就要跨 3 帧; 帧与帧之间 Qt 会重绘,
    // 场景高度每帧都在变 —— 这就是「消息区黑屏忽闪跳动」的物理成因。
    // 现在一帧内排完剩下的所有行(上限 400 行, 超过才分帧, 那属于换主题级别的
    // 整场重排, 本来就该有 busyScene 提示)。startResizeWorker 已把起点收敛到
    // 视口顶部, 剩下的量通常只有视口高度那几十行, 单帧毫无压力。
    const int stepSize = 400;
    const size_t sizeBefore = chatLineStorage->size();
    const int idxBefore = static_cast<int>(workerLastIndex);

    for (int i = 0; i < stepSize; ++i) {
        if (generation != layoutGeneration) {
            workerTimer->stop();
            qDebug() << "[ChatFlicker]   worker 被 generation 变更打断";
            return;
        }

        if (static_cast<size_t>(workerLastIndex) >= chatLineStorage->size()) {
            break;
        }

        // 【黑屏修复】原来每次只排 1 行, 一帧最多 50 行。改为**一次把本帧要排的
        // 区间整体排掉**, 避免 137 行跨 3 帧、每帧场景高度都在变导致黑屏闪动。
        // 区间上界按 stepSize 截断, 最后一帧自然排到 storageSize。
        const size_t chunkEnd = std::min<size_t>(
            chatLineStorage->size(),
            static_cast<size_t>(workerLastIndex) + static_cast<size_t>(stepSize));
        qDebug().nospace() << "[CrashTrace] resizeWorker layout chunk ["
                           << workerLastIndex << "," << chunkEnd
                           << ") storage=" << chatLineStorage->size();
        layout(static_cast<int>(workerLastIndex), static_cast<int>(chunkEnd), useableWidth());
        workerLastIndex = chunkEnd;
        break;
    }

    ++workerTickCount;
    ++flickWorkerTicks;
    flickWorkerLines += static_cast<int>(workerLastIndex) - idxBefore;

    // 【诊断】逐帧进度。user 实机症状「历史>50条、发消息瞬间聊天区忽闪跳动」=
    // 这一行反复出现且 tick>1：说明在跨帧逐帧重排整段历史，每帧场景都在变，
    // 无 GPU 的 Win10/11 虚拟机上肉眼可见。修好后发消息应该 tick==1。
    qDebug().nospace() << "[ChatFlicker]   worker#" << workerTickCount
                       << "排了" << (static_cast<int>(workerLastIndex) - idxBefore) << "行"
                       << "进度" << idxBefore << "->" << static_cast<int>(workerLastIndex)
                       << "/" << static_cast<int>(sizeBefore)
                       << "起点=" << workerStartIndex
                       << "剩余=" << static_cast<int>(sizeBefore) - static_cast<int>(workerLastIndex)
                       << "sceneH=" << sceneRect().height()
                       << "sbMax=" << verticalScrollBar()->maximum();

    // done?
    if (workerLastIndex >= chatLineStorage->size() || generation != layoutGeneration) {
        workerTimer->stop();
        if (generation != layoutGeneration)
            return;

        if (hasPendingRender()) {
            // 时间片渲染还在继续，场景高度每片都在变，此刻定位视口会落到错误位置
            // （scrollToLine 常恰好落在新 maximum 上，进而被当成用户粘底并触发扩尾，
            // 渲染窗口整体前移）。等最后一个分片收尾时 startResizeWorker() 会重跑本流程。
            return;
        }

        // 【诊断】本轮 worker 收尾小结：ticks==1 表示一轮内排完（不会闪）；
        // ticks>1 就是跨帧重排，是闪屏的充分条件。
        qDebug().nospace() << "[ChatFlicker]   worker 收尾: 共" << workerTickCount
                           << "帧, 排了" << flickWorkerLines << "行, 起点=" << workerStartIndex
                           << (flickWorkerTicks > 1 ? "  <<< 跨帧重排, 会闪" : "  (单帧, 不会闪)");

        // 【黑屏修复】只有真的切到过 busyScene 才需要切回来。
        // 旧代码在这里无条件 setScene(scene)：QGraphicsView::setScene() 会
        // 重新关联场景并重建视口，即使场景对象和原来完全相同也会清空视口一帧，
        // 表现为「每次消息区重排都黑一下」。
        // 注意：成员 `QGraphicsScene* scene` 遮蔽了 QGraphicsView::scene()，
        // 写成 scene() 编译不过（"expression cannot be used as a function"）；
        // viewport() 返回 QWidget* 也没有 scene()。用 this-> 前缀显式取基类版本。
        if (this->QGraphicsView::scene() != scene) {
            setScene(scene);
        }

        // 与文字追加、文件进度共用一次场景与滚动提交，收尾不再重复钉底。
        commitRenderBatch(workerAnchorLine, workerAnchorTop, true);
        workerAnchorLine.reset();

        // 【防塌陷】如果前缀失效导致过早回退到 0 或之前场景曾异常塌陷，这里
        // 可能还留有极小的场景高度。重排收尾时发现场景高度明显小于内容总高度
        // （也就是 backY+lineSpacing >> sceneH），说明上一步排版坐标错了，立刻
        // 发起一次整场重排从 0 重建坐标，确保场景恢复正常。
        if (!chatLineStorage->empty()) {
            const qreal sceneH = sceneRect().height();
            const qreal contentH = chatLineStorage->back()->sceneBoundingRect().bottom()
                - chatLineStorage->front()->sceneBoundingRect().top() + margins.top() + margins.bottom();
            if (contentH > 500.0 && sceneH < contentH * 0.5) {
                qDebug().nospace() << "[ChatFlicker] worker 收尾检测到场景高度与内容不符"
                                   << "sceneH=" << sceneH << "contentH=" << contentH
                                   << " -> 立即触发整场重排";
                workerTimer->stop();
                layoutPrefixValidCount = 0;
                layoutPrefixValidWidth = -1.0;
                startResizeWorker(true);
                return;
            }
        }

        scrollMonitoringEnabled = true;

        emitRenderFinishedIfIdle();
    }
}

void ChatWidget::onMultiClickTimeout()
{
    clickCount = 0;
}

void ChatWidget::onMessageUpdated(ChatLogIdx idx)
{
    const ChatLogIdx nextIdx = chatLog.getNextIdx();
    if (idx < chatLog.getFirstIdx() || idx >= nextIdx) {
        return;
    }
    if (nextIdx < lastObservedNextIdx) {
        lastObservedNextIdx = chatLog.getFirstIdx();
    }
    const bool appended = idx >= lastObservedNextIdx && idx + 1 == nextIdx;
    lastObservedNextIdx = std::max(lastObservedNextIdx, idx + 1);
    const bool follow = stickToBottom();
    const bool ownAppend = appended && chatLog.at(idx).getSender() == idHandler.getSelfPublicKey();
    if (ownAppend || (appended && follow)) {
        stickToBottomRequested = true;
        stbLocked = true;
        // 自己发送新内容才回到最新，文件进度和已送达通知不能冒充一次发送。
        if (chatLineStorage->hasIndexedMessage() && idx > chatLineStorage->lastIdx() + 1) {
            setRenderedWindowEnd(nextIdx);
        }
    }
    if (shouldRenderMessage(idx)) {
        renderMessage(idx);
    }
    // 此处只入队，不在新行尚未排版时滚动；由 commitRenderBatch 统一提交。
}

void ChatWidget::onItemRemoved(ChatLogIdx idx)
{
    if (chatLineStorage->contains(idx)) {
        const auto line = (*chatLineStorage)[idx];
        for (int column = 0; line && column < line->getColumnCount(); ++column) {
            if (auto* proxy = dynamic_cast<ChatLineContentProxy*>(line->getContent(column)))
                if (auto* voice = qobject_cast<VoiceMessagePlayer*>(proxy->getWidget())) voice->discardAudio();
        }
    }
    // 阅后即焚：从UI渲染中移除指定消息
    const bool selectionChanged = selectedMessageIdxs.removeAll(idx) > 0;
    clearSelection();
    hoveredLine.reset();
    workerAnchorLine.reset();
    visibleLines.clear();
    removeLines(idx, idx + 1, false);
    layoutPrefixValidCount = 0;
    if (!chatLineStorage->empty()) layout(0, chatLineStorage->size(), useableWidth());
    updateSceneRect();
    checkVisibility();
    if (selectionChanged) {
        updateMessageSelectionBars();
        emit messageSelectionChanged();
    }
    viewport()->update();
}

void ChatWidget::renderMessage(ChatLogIdx idx)
{
    renderMessages(idx, idx + 1);
}

void ChatWidget::renderMessages(ChatLogIdx begin, ChatLogIdx end)
{
    const ChatLogIdx nextIdx = chatLog.getNextIdx();
    if (begin >= nextIdx) {
        emitRenderFinishedIfIdle();
        return;
    }

    if (end > nextIdx) {
        end = nextIdx;
    }

    // 【根治·气泡忽闪】把所有待办任务按区间并集合并，而不是只合并完全相同的区间。
    //
    // 现场日志（error_log\qtox.log）在群组里发一条消息时打出：
    //   renderSlice cursor=0 sliceEnd=1 jobEnd=1 queue=8
    //   renderSlice cursor=1 sliceEnd=2 jobEnd=2 queue=7
    //   ...
    // 即"发一条消息"会排出 8 个各自只覆盖一行的任务。旧逻辑只合并
    // begin/end 完全相同的任务，于是这 8 个任务被逐片消费，每片都会走一遍
    // removeFromScene + 重新插入 + 重新排版：旧行已摘除、新行还没排版完的那一帧
    // 视口里什么都画不出来 —— 这就是用户看到的"气泡忽闪一下"。
    //
    // 现在按区间并集合并：重叠或相邻的任务合成一个连续区间，一轮渲染全部覆盖。
    // 未变化的行在 renderItem 里会命中"内容指纹相同就跳过"，不会重建，
    // 所以扩大区间只会多走一次轻量判断，不会产生新的重建。
    //
    // 注意取的是每个任务**还没做完**的那一段（cursor→end），
    // 而不是它当初的起点：已经渲染完的前缀不必再来一遍。
    std::vector<std::pair<ChatLogIdx, ChatLogIdx>> intervals;
    intervals.reserve(renderJobQueue.size() + 1);
    for (const auto& queued : renderJobQueue) {
        intervals.emplace_back(queued.cursor, queued.end);
    }
    intervals.emplace_back(begin, end);

    std::sort(intervals.begin(), intervals.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    std::vector<std::pair<ChatLogIdx, ChatLogIdx>> merged;
    merged.reserve(intervals.size());
    for (const auto& iv : intervals) {
        if (!merged.empty() && iv.first <= merged.back().second) {
            // 与上一个区间重叠或相邻：并成一段
            if (iv.second > merged.back().second) {
                merged.back().second = iv.second;
            }
        } else {
            merged.push_back(iv);
        }
    }

    renderJobQueue.clear();
    for (const auto& iv : merged) {
        // cursor 复位到区间起点：确保合并后这一段真的被完整重绘一遍
        renderJobQueue.push_back({iv.first, iv.second, iv.first});
    }

    renderSliceTimer->start();
}

bool ChatWidget::hasPendingRender() const
{
    return !renderJobQueue.empty();
}

void ChatWidget::emitRenderFinishedIfIdle()
{
    if (!hasPendingRender()) {
        emit renderFinished();
    }
}

void ChatWidget::renderSliceTick()
{
    if (renderJobQueue.empty()) {
        renderSliceTimer->stop();
        return;
    }
    // 宽度/字体重排与消息追加不可同时修改同一批坐标，等待正在进行的排版结束。
    if (workerTimer->isActive()) {
        renderSliceTimer->start(5);
        return;
    }
    ChatLine::Ptr anchor = workerAnchorLine != nullptr ? workerAnchorLine
                           : (visibleLines.isEmpty() ? ChatLine::Ptr() : visibleLines.first());
    const qreal anchorTop = workerAnchorLine != nullptr ? workerAnchorTop
                           : (anchor != nullptr ? anchor->sceneBoundingRect().top() : 0.0);
    const bool workerCompleted = workerAnchorLine != nullptr;
    workerAnchorLine.reset();

    RenderJob& job = renderJobQueue.front();
    ChatLogIdx sliceEnd = clampedAdd(job.cursor, DEF_INITIAL_RENDER_WINDOW, chatLog);
    sliceEnd = std::min(sliceEnd, job.end);
    std::map<ChatLogIdx, ChatLine::Ptr> linesToRender;

    for (auto idx = job.cursor; idx < sliceEnd; ++idx) {
        const ChatLogItem& item = chatLog.at(idx);
        const auto type = item.getContentType();
        if (type == ChatLogItem::ContentType::message && item.getContentAsMessage().message.isRecalled) {
            if (chatLineStorage->contains(idx)) removeLines(idx, idx + 1);
            continue;
        }
        if (type == ChatLogItem::ContentType::fileTransfer
            && VoiceMessageRecall::recalled(item.getSender(), item.getContentAsFile().file)) {
            if (chatLineStorage->contains(idx)) removeLines(idx, idx + 1);
            continue;
        }
        if (type != ChatLogItem::ContentType::message
            && type != ChatLogItem::ContentType::fileTransfer
            && type != ChatLogItem::ContentType::systemMessage) {
            continue;
        }
        const bool existing = chatLineStorage->contains(idx);
        ChatLine::Ptr line = existing ? (*chatLineStorage)[idx] : ChatLine::Ptr();
        if (existing && line == nullptr) {
            continue;
        }
        const ChatLine::Ptr oldLine = line;
        const QRectF oldBounds = line != nullptr ? line->sceneBoundingRect() : QRectF();
        const bool hideName = needsToHideName(idx, chatLineStorage->contains(idx - 1)
                                                  || idx != job.cursor);
        const quint64 signature = itemSignature(item, hideName);
        if (existing && signature != 0) {
            const auto found = renderedItemSignature.find(idx);
            if (found != renderedItemSignature.end() && found->second == signature) {
                continue;
            }
        }

        renderItem(item, hideName, colorizeNames, line);
        if (line == nullptr) {
            continue;
        }
        if (signature != 0) {
            renderedItemSignature[idx] = signature;
        }
        if (!existing) {
            linesToRender.emplace(idx, line);
            continue;
        }

        const auto it = chatLineStorage->find(idx);
        if (it == chatLineStorage->end()) {
            continue;
        }
        const int position = static_cast<int>(std::distance(chatLineStorage->begin(), it));
        if (line != oldLine) {
            // 替换也保留阅读锚点，提交前在同一调用内完成插入和排版。
            if (anchor == oldLine) {
                anchor = line;
            }
            oldLine->removeFromScene();
            chatLineStorage->erase(idx);
            requestLayoutFrom(position);
            linesToRender.emplace(idx, line);
        } else if (oldBounds.width() > 0.0) {
            // 先测量本行，进度条和送达图标不改变高度时，后面的千条历史完全不动。
            line->layout(oldBounds.width(), oldBounds.topLeft());
            if (qAbs(line->sceneBoundingRect().height() - oldBounds.height()) > 0.01) {
                requestLayoutFrom(position + 1);
            }
        } else {
            requestLayoutFrom(position);
        }
    }
    insertChatlinesPartial(linesToRender);
    if (sliceEnd >= job.end) {
        renderJobQueue.pop_front();
    } else {
        job.cursor = sliceEnd;
    }

    // 每片都把新增行、场景范围和阅读位置提交完整，再把控制权交还事件循环。
    // 不关闭 QWidget 更新，不强制整片重画，也不把未排版的图元留给下一帧。
    commitRenderBatch(anchor, anchorTop, workerCompleted);
    if (renderJobQueue.empty()) {
        emitRenderFinishedIfIdle();
    } else {
        renderSliceTimer->start();
    }
}

void ChatWidget::setRenderedWindowStart(ChatLogIdx begin)
{
    // End of the window is pre-determined as a hardcoded window size relative
    // to the start
    auto end = clampedAdd(begin, settings.getChatMaxWindowSize(), chatLog);

    // Use invalid + equal ChatLogIdx to force a full re-render if we do not
    // have an indexed message to compare to
    ChatLogIdx currentStart = ChatLogIdx(-1);
    ChatLogIdx currentEnd = ChatLogIdx(-1);

    if (chatLineStorage->hasIndexedMessage()) {
        currentStart = chatLineStorage->firstIdx();
        currentEnd = chatLineStorage->lastIdx() + 1;
    }

    // If the window is already where we have no work to do
    if (currentStart == begin && currentEnd == end) {
        scrollMonitoringEnabled = true;
        emitRenderFinishedIfIdle();
        return;
    }

    // NOTE: This is more than an optimization, this is important for
    // selection consistency. If we re-create lines that are already rendered
    // the selXXXRow members will now be pointing to the wrong ChatLine::Ptr!
    // Please be sure to test selection logic when scrolling around loading
    // boundaries if changing this logic.
    //
    // 【根治·收发一条消息就整块重刷】改为先求"已渲染窗口"与"请求窗口"的交集，
    // 交集内的行原样保留，只删掉两端真正超出新窗口的行，只补渲染新窗口里真正缺的行。
    //
    // 现场（群聊，日志 error_log\qtox.log）：第 0 条是不可渲染的系统行，
    // 已渲染窗口是 [1,2)，来新消息后"滚到底"把窗口请求成 [0,3)。
    // 旧逻辑两个"局部更新"分支都要求 begin/end 落在旧窗口内部，这里两者都不满足，
    // 于是掉进最后的"整体换窗口"分支：把已有消息全部删掉、从 0 重画一遍。
    // 又因为第 0 行始终不可渲染，下一次收消息还是同样的局面 —— 于是每来一条消息
    // 就整块重建一次，用户看到的就是消息区忽闪、整片刷新。
    //
    // 只有两个窗口完全不重叠（跳到很远的历史）时，才需要整体换窗口。
    const ChatLogIdx keepFrom = std::max(currentStart, begin);
    const ChatLogIdx keepTo = std::min(currentEnd, end);

    if (keepFrom < keepTo) {
        if (currentStart < keepFrom) {
            // 头部超出新窗口
            removeLines(currentStart, keepFrom);
        }
        if (keepTo < currentEnd) {
            // 尾部超出新窗口
            removeLines(keepTo, currentEnd);
        }
        if (begin < keepFrom) {
            // 新窗口在头部多出来的部分
            renderMessages(begin, keepFrom);
        }
        if (keepTo < end) {
            // 新窗口在尾部多出来的部分（收新消息就走到这里，只补新增的几条）
            renderMessages(keepTo, end);
        }

        if (begin == keepFrom && end == keepTo) {
            // 只删不补：没有渲染任务，收尾状态在这里恢复
            scrollMonitoringEnabled = true;
            emitRenderFinishedIfIdle();
        }
    } else {
        removeLines(currentStart, currentEnd);
        renderMessages(begin, end);
    }
}

void ChatWidget::setRenderedWindowEnd(ChatLogIdx end)
{
    // Off by 1 since the maxWindowSize is not inclusive
    auto start = clampedAdd(end, -settings.getChatMaxWindowSize() + 1, chatLog);

    setRenderedWindowStart(start);
}

void ChatWidget::onRenderFinished()
{
    // We have to back these up before we run them, because people might queue
    // on _more_ items on top of the ones we want. If they do this while we're
    // iterating we can hit some memory corruption issues
    auto renderCompletionFnsLocal = renderCompletionFns;
    renderCompletionFns.clear();

    while (!renderCompletionFnsLocal.empty()) {
        renderCompletionFnsLocal.back()();
        renderCompletionFnsLocal.pop_back();
    }

    // NOTE: this is a regression from previous behavior. We used to be able to
    // load an infinite amount of chat and copy paste it out. Now we limit the
    // user to 300 elements and any time the elements change our selection gets
    // invalidated. This could be improved in the future but for now I  do not
    // believe this is a serious usage impediment. Chats can be exported if a
    // user really needs more than 300 messages to be copied
    if ((selFirstRow != nullptr && !chatLineStorage->contains(selFirstRow))
        || (selLastRow != nullptr && !chatLineStorage->contains(selLastRow))
        || (selClickedRow != nullptr && !chatLineStorage->contains(selClickedRow))) {
        // FIXME: Segfault when selecting while scrolling down
        clearSelection();
    }

    /* 分页维护：处理不经由滚动触发的窗口变化（引用跳转逐页装回、
     * 之前因排版忙碌而推迟的加载请求）。桥接层内部会判断渲染是否已收尾，
     * 未收尾则推迟到下一轮 —— onRenderFinished 里 renderCompletionFns 的回调
     * 常常又追加新渲染任务，此刻直接执行是等不到稳定点的。 */
    if (pagingBridge_ != nullptr) {
        pagingBridge_->requestMaintenance();
    }
}

void ChatWidget::onScrollValueChanged(int value)
{
    if (updatingSceneRect) {
        // setSceneRect() 引发的程序化滚动，由 updateSceneRect() 统一收尾，不参与用户滚动判定
        return;
    }

    // 【修复】用"粘底请求位"代替脆弱的 value==maximum 推断：
    // - 到达最大值 → 确认粘底（含程序补发、切换聊天、点按钮）
    // - 在非窗口变换期间（monitoring 开启）离开最大值 → 用户滚开/主动跳转，解除粘底
    // 【修复收消息不回到底部】原来用精确相等 value == maxVal 判粘底。图片异步加载、
    // 滚动条出现/消失、输入框变高都会让 range 与 value 在同一次事件里错开几像素,
    // 于是走 else 分支把 stickToBottomRequested 清成 false —— 粘底被一次抖动永久关掉,
    // 之后收到新消息只更新场景矩形不滚视图, 用户必须手动滚到底。
    // 改用"靠近底部"阈值判定, 与 updateBackToBottomButton() 同一口径。
    //
    // 【修复卡死】isNearBottom() 的阈值原为视口高 1/3（>=60px），用户往上滚三分之一屏
    // 仍被判定为贴底，粘底永不解除；再叠加下面 else 分支要求 !hasPendingRender()，
    // 而时间片渲染期间 renderJobQueue 几乎总是非空 —— 两条合起来使
    // stickToBottomRequested/stbLocked 长期为 true，onScrollRangeChanged 里
    // if (stbLocked) setValue(max) 每次范围变化都把用户拽回底部。
    // 表现就是"往上滚不动 + 被反复拽回造成的跳动"。
    // 处置：阈值改为固定 8px（只容忍像素级抖动），并允许在无程序化滚动时解除粘底。
    const int nearBottomThreshold = 8;
    QScrollBar* sb = verticalScrollBar();
    const int rawDistToBottom = sb->maximum() - sb->value();

    // 【防跳动】扣除程序化视口高度变化带来的固定差值。
    // 输入框变高/变矮只改视口高度、不改滚动条范围，distToBottom 会凭空出现
    // 一个恒定差值（实测 75px）。这个差值不是用户滚动，若照原样参与判定就会
    // 把粘底误清，随后 stbLocked 又把视图拽回底部 —— 日志里 distToBottom=75
    // 的 true->false->true 反复翻转就是这么来的。
    // 只在"本轮确实由视口高度变化引起"且"没有 worker 跨帧重排"时扣减；
    // 真实的用户上滚不含这部分量，不受影响。
    int distToBottom = rawDistToBottom;
    if (viewportHeightChanging && !workerTimer->isActive() && lastViewportHeightDelta != 0) {
        // 视口变矮（delta<0）会让滚动范围凭空变大，distToBottom 随之多出 |delta|，
        // 那是几何变化不是用户滚动，必须抵消掉，否则会把「本来就贴底」误判成
        // 「离开底部 40px」而解除粘底 —— 日志里的 true->false 抖动就是这么来的。
        // 注意是加 delta（delta 为负即减去），不是减 delta。
        distToBottom += lastViewportHeightDelta;
        qDebug().nospace() << "[ChatStuck] 视口高度程序化变化, 扣减差值"
                           << "raw=" << rawDistToBottom
                           << "delta=" << lastViewportHeightDelta
                           << "effective=" << distToBottom;
    }
    if (distToBottom < 0) {
        distToBottom = 0;
    }

    const bool wasStick = stickToBottomRequested;

    if (distToBottom <= nearBottomThreshold) {
#ifdef Q_OS_ANDROID
        if (QScroller::scroller(viewport())->state() == QScroller::Inactive)
#endif
            stickToBottomRequested = true;
    } else if (scrollMonitoringEnabled && !updatingSceneRect) {
        // 时间片渲染期间场景高度还在变化，Qt 可能把滚动值重置为 0，
        // 这类几何变化不是用户主动滚动，不能据此解除粘底。
        // 但 hasPendingRender() 在时间片渲染下几乎恒为 true，会让粘底永远解不开，
        // 故只排除"正在改场景矩形"这一种确属程序化的情形。
        stickToBottomRequested = false;
    }
    stbLocked = stickToBottomRequested;

    // 【诊断】粘底开合溯源：打印每一次粘底状态翻转的距离与原因条件。
    // 看到 dist 很大却 stillStick=true，即为卡死现场。
    if (wasStick != stickToBottomRequested) {
        qDebug().nospace() << "[ChatStuck] 粘底翻转(ev=" << flickEventId << ")"
                           << wasStick << "->" << stickToBottomRequested
                           << "distToBottom=" << distToBottom
                           << "(raw=" << rawDistToBottom << ")"
                           << "threshold=" << nearBottomThreshold
                           << "monitoring=" << scrollMonitoringEnabled
                           << "updatingSceneRect=" << updatingSceneRect
                           << "pendingRender=" << hasPendingRender()
                           << "value=" << sb->value() << "max=" << sb->maximum();
    }

    if (!chatLineStorage->hasIndexedMessage()) {
        // This could be a little better. On a cleared screen we should probably
        // be able to scroll, but this makes the rest of this function easier
        return;
    }

    // When we hit the end of our scroll bar we change the content that's in the
    // viewport. In this process our scroll value may end up changing again! We
    // avoid this by changing our scroll position to match where it was before
    // started our viewport change, but we need to filter out any intermediate
    // scroll events triggered before we get to that point
    if (!scrollMonitoringEnabled) {
        return;
    }

    if (value == verticalScrollBar()->minimum()) {
        auto idx =
            clampedAdd(chatLineStorage->firstIdx(), -settings.getChatWindowChunkSize(), chatLog);

        if (idx != chatLineStorage->firstIdx()) {
            // 【修复】这里不再 scrollToLine(旧的顶行)：那会把视口硬拽到该行、
            // 忽略上方新增高度与用户期间的滚动，表现为"翻历史时反弹到半中间"。
            // 视口由布局过程收尾时按锚点位移量统一复位（restoreViewportAroundAnchor）。
            renderCompletionFns.emplace_back([this] {
                scrollMonitoringEnabled = true;
            });

            scrollMonitoringEnabled = false;
            setRenderedWindowStart(idx);
        } else {
            emitRenderFinishedIfIdle();
        }

    } else if (value == verticalScrollBar()->maximum()) {
        auto idx = clampedAdd(chatLineStorage->lastIdx(), settings.getChatWindowChunkSize(), chatLog);

        if (idx != chatLineStorage->lastIdx() + 1) {
            if (expandingWindow) {
                // 扩尾渲染还没落地，忽略这次"到底"信号。
                // 扩尾本身会把滚动值重新钉到新底部，若不挡住就会变成
                // 扩尾→钉底→再扩尾的自我循环，窗口被反复整体前移。
                return;
            }
            expandingWindow = true;

            // FIXME: This should be the top line
            auto currentBottomIdx = chatLineStorage->lastIdx();
            auto currentTopPx = mapToScene(0, 0).y();
            auto currentBottomPx = (*chatLineStorage)[currentBottomIdx]->sceneBoundingRect().bottom();
            auto bottomOffset = currentBottomPx - currentTopPx;

            renderCompletionFns.emplace_back([this, currentBottomIdx, bottomOffset] {
                auto it = chatLineStorage->find(currentBottomIdx);
                if (it != chatLineStorage->end()) {
                    updateSceneRect();
                    // 【修复】用户正粘底时扩尾完成后钉到绝对底部，而不是按偏移重固定，
                    // 否则新渲染内容让滚动条最大值变大后，视口停留在"旧底部"处，需额外滚动
                    if (stickToBottomRequested)
                        verticalScrollBar()->setValue(verticalScrollBar()->maximum());
                    else
                        verticalScrollBar()->setValue((*it)->sceneBoundingRect().bottom() - bottomOffset);
                }
                expandingWindow = false;
                scrollMonitoringEnabled = true;
            });

            scrollMonitoringEnabled = false;
            setRenderedWindowEnd(idx);
        } else {
            emitRenderFinishedIfIdle();
        }
    }

    // 【自定义】滚动后重新固定"正在输入"提示到可视区左下角，避免提示停在旧场景坐标处
    // 看起来跟着消息跑到上方/中间
    updateTypingNotification();
}

void ChatWidget::onScrollRangeChanged(int /*min*/, int max)
{
    if (updatingSceneRect || hasPendingRender() || workerTimer->isActive()) {
        return;
    }
    // 【修复卡死】内容高度变化时重新钉到最新最大值，避免新消息/图片加载使 range
    // 变化后视口留在旧位置。
    //
    // 但"粘底请求位"是异步重入的：图片异步加载、输入框变高都会在用户已经手动
    // 向上滚动之后才触发 rangeChanged，此时若仍无条件 setValue(max)，就会把用户
    // 从他想去的位置一把拽回底部 —— 表现是"滚不动"和"被反复拽回的跳动"。
    //
    // 豁免两种情形：
    //   1) 用户正按住滚动条/滚轮（bar->isSliderDown()）：这是明确的用户意图，
    //      任何程序化钉底都必须让位。
    //   2) 滚动条实际已经离开底部：说明粘底在 onScrollValueChanged 里已被解除，
    //      此时再钉底就是死循环，直接返回。
    auto* bar = verticalScrollBar();
#ifdef Q_OS_ANDROID
    if (QScroller::scroller(viewport())->state() != QScroller::Inactive) return;
#endif
    if (bar->isSliderDown()) {
        return;
    }
    if (!stickToBottomRequested && bar->value() < bar->maximum()) {
        return;
    }
    if (stbLocked) {
        bar->setValue(max);
    }
}

void ChatWidget::handleMultiClickEvent()
{
    // Ignore single or double clicks
    if (clickCount < 2)
        return;

    switch (clickCount) {
    case 3:
        const QPointF scenePos = mapToScene(lastClickPos);
        ChatLineContent* content = getContentFromPos(scenePos);
        const ChatLine::Ptr line = findLineByPosY(scenePos.y());

        if (content != nullptr) {
            content->selectionTripleClick(scenePos);
            selClickedCol = content->getColumn();
            selClickedRow = line;
            selFirstRow = line;
            selLastRow = line;
            selectionMode = SelectionMode::Precise;

            emit selectionChanged();
        }
        break;
    }
}

void ChatWidget::showEvent(QShowEvent* event)
{
    if (typingNotification)
        if (auto* indicator = dynamic_cast<TypingIndicator*>(typingNotification->getContent(0)))
            indicator->setActive(typingNotificationVisible);
    std::ignore = event;
    if (isGroupChat) {
        // 等父布局给出最终视口后统一提交；不重新构建历史，也不强制拉走阅读位置。
        // 后台渲染完成的会话可能没有新的滚动信号，不能等待用户滚动才恢复可见行。
        QTimer::singleShot(0, this, [this] {
            if (!isVisible() || hasPendingRender() || workerTimer->isActive()) return;
            commitRenderBatch({}, 0, true);
            const auto visible = getVisibleRect();
            qtoxDiagnosticEvent(QStringLiteral("群聊布局"), QStringLiteral("显示提交"),
                QStringLiteral("行数=%1 场景高=%2 可视顶=%3 可视高=%4 滚动=%5/%6 粘底=%7 可见行=%8")
                    .arg(chatLineStorage->size()).arg(sceneRect().height())
                    .arg(visible.top()).arg(visible.height())
                    .arg(verticalScrollBar()->value()).arg(verticalScrollBar()->maximum())
                    .arg(stickToBottomRequested).arg(visibleLines.size()), 1000);
        });
    }
    // Empty.
    // The default implementation calls centerOn - for some reason - causing
    // the scrollbar to move.
}

void ChatWidget::hideEvent(QHideEvent* event)
{
    if (typingNotification)
        if (auto* indicator = dynamic_cast<TypingIndicator*>(typingNotification->getContent(0)))
            indicator->setActive(false);
    std::ignore = event;
    // Purge accumulated lines from the chat log. We do not purge messages while
    // the chat log is open because it causes flickers. When a user leaves the
    // chat we take the opportunity to remove old messages. If a user only has
    // one friend this could end up accumulating chat logs until they restart
    // qTox, but that isn't a regression from previously released behavior.

    const std::size_t maxWindowSize = settings.getChatMaxWindowSize();

    if (chatLineStorage->size() > maxWindowSize) {
        while (chatLineStorage->size() > maxWindowSize) {
            auto it = chatLineStorage->begin();
            (*it)->removeFromScene();
            chatLineStorage->erase(it);
        }

        if (chatLineStorage->hasIndexedMessage()) {
            layout(0, chatLineStorage->size(), useableWidth());
        }

        startResizeWorker(true);
    }
}

void ChatWidget::focusInEvent(QFocusEvent* ev)
{
    QGraphicsView::focusInEvent(ev);

    if (selectionMode != SelectionMode::None) {
        selGraphItem->setBrush(QBrush(selectionRectColor));

        auto endIt = chatLineStorage->find(selLastRow);
        // Increase by one since this selLastRow is inclusive, not exclusive
        // like our loop expects
        if (endIt != chatLineStorage->end()) {
            endIt++;
        }

        for (auto it = chatLineStorage->begin(); it != chatLineStorage->end() && it != endIt; ++it)
            (*it)->selectionFocusChanged(true);
    }
}

void ChatWidget::focusOutEvent(QFocusEvent* ev)
{
    QGraphicsView::focusOutEvent(ev);

    if (selectionMode != SelectionMode::None) {
        selGraphItem->setBrush(QBrush(selectionRectColor.lighter(120)));

        auto endIt = chatLineStorage->find(selLastRow);
        // Increase by one since this selLastRow is inclusive, not exclusive
        // like our loop expects
        if (endIt != chatLineStorage->end()) {
            endIt++;
        }

        for (auto it = chatLineStorage->begin(); it != chatLineStorage->end() && it != endIt; ++it)
            (*it)->selectionFocusChanged(false);
    }
}

void ChatWidget::wheelEvent(QWheelEvent* event)
{
    QGraphicsView::wheelEvent(event);
    checkVisibility();
}

void ChatWidget::retranslateUi()
{
    copyAction->setText(tr("复制"));
    selectAllAction->setText(tr("全选消息"));
}

bool ChatWidget::isActiveFileTransfer(ChatLine::Ptr l)
{
    /* 【崩溃修复】空行对象直接判否，调用方不必各自判空。 */
    if (l == nullptr) {
        return false;
    }
    const int count = l->getColumnCount();
    for (int i = 0; i < count; ++i) {
        ChatLineContent* content = l->getContent(i);
        auto* proxy = qobject_cast<ChatLineContentProxy*>(content);
        if (proxy == nullptr)
            continue;

        QWidget* widget = proxy->getWidget();
        auto* transferWidget = qobject_cast<FileTransferWidget*>(widget);
        if ((transferWidget != nullptr) && transferWidget->isActive())
            return true;
    }

    return false;
}

void ChatWidget::setTypingNotification()
{
    if (typingNotification != nullptr) typingNotification->removeFromScene();
    typingNotification = ChatMessage::createTypingNotification(documentCache, settings, style);
    typingNotification->visibilityChanged(true);
    typingNotification->setVisible(typingNotificationVisible);
    if (auto* indicator = dynamic_cast<TypingIndicator*>(typingNotification->getContent(0)))
        indicator->setActive(typingNotificationVisible && isVisible());
    typingNotification->addToScene(scene);
    refreshTypingAvatar();
    updateTypingNotification();
}


quint64 ChatWidget::itemSignature(const ChatLogItem& item, bool hideName) const
{
    // 只对普通文字消息算指纹。文件传输的进度、系统提示等每轮都可能变，
    // 一律按老规矩重绘（返回 0 表示"不可跳过"）。
    if (item.getContentType() != ChatLogItem::ContentType::message) {
        return 0;
    }

    const auto& chatLogMessage = item.getContentAsMessage();
    const auto& msg = chatLogMessage.message;

    quint64 sig = qHash(item.getDisplayName());
    sig = sig * 31 + qHash(item.getSender().getByteArray());
    sig = sig * 31 + static_cast<quint64>(item.getTimestamp().toMSecsSinceEpoch());
    sig = sig * 31 + static_cast<quint64>(chatLogMessage.state);
    sig = sig * 31 + qHash(msg.content);
    sig = sig * 31 + (msg.isAction ? 1u : 0u);
    sig = sig * 31 + (msg.isEdited ? 1u : 0u);
    sig = sig * 31 + (msg.isRecalled ? 1u : 0u);
    sig = sig * 31 + (msg.isRead ? 1u : 0u);
    sig = sig * 31 + qHash(msg.replyToId);
    for (const auto& reaction : msg.reactions) sig = sig * 31 + qHash(reaction);
    // 折叠状态（连续同发言人的消息只显示一次头像与名字）一变，
    // 行的形状就变，必须重绘。
    sig = sig * 31 + (hideName ? 1u : 0u);
    return sig;
}

void ChatWidget::renderItem(const ChatLogItem& item, bool hideName, bool colorizeNames_,
                            ChatLine::Ptr& chatMessage)
{
    const auto& sender = item.getSender();

    const bool isSelf = sender == idHandler.getSelfPublicKey();

    // 头像模式：为需要显示发送者列的条目准备发送者头像（真实头像，无则用 identicon 兜底）
    QPixmap senderAvatar;
    // 【群聊气泡头像：连续消息只显示一次】
    //
    // 约定：同一发言人连发多条时，第一条显示头像和名字，后续折叠 —— 这是聊天软件的
    // 通行做法，群聊里一人连发十几条时不会拉出一长串重复头像。
    //
    // 踩过的坑（两次）：
    //   1. 起初把 hideName 理解为"连头像一起省掉"，导致后续气泡头像位置在、内容空，
    //      看起来是"头像坏了"。实际上折叠是**设计行为**，不是故障。
    //   2. 修第 1 点时图省事改成"群聊一律显示头像"，直接把这个约定也一起推翻了，
    //      于是每条消息都顶着头像 —— 矫枉过正。
    //
    // 所以这里保留 hideName 折叠（不要再动！），只补一条：折叠时若头像确实取不到，
    // 就沿用上一条同发送者气泡的头像，避免出现"空头像位"。
    const bool avatarWanted
        = settings.getChatDisplayStyle() == Settings::ChatDisplayStyle::SenderAvatar
          || settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble;
    if (avatarWanted) {
        /* 【性能修复】折叠的消息不该再取头像。
         *
         * 原来不管折不折叠都先调 avatarProvider 取一次真实头像，
         * 折叠判断放在取完之后 —— 同一发言人连发几十条时，
         * 这几十条会各取一次同样的头像，现场日志里同一个公钥被反复请求，
         * 实测 GUI 事件循环被阻塞近 2 秒，侧栏半天出不来。
         *
         * 折叠时头像位根本不建，取了也用不上，直接跳过；
         * 真正需要显示的那一条才取。 */
        const bool collapsed = hideName;
        if (!collapsed && avatarProvider) {
            senderAvatar = avatarProvider(sender);
        }
        if (senderAvatar.isNull() && !collapsed) {
            senderAvatar = generateLetterAvatar(
                item.getDisplayName(), 96, sender.getByteArray());
        }
        // isNull 记录的是"从 profile 取到的真实头像"是否为空，
        // 折叠分支此时可能因未取到而为空，需要与真正的加载失败区分开。
        qDebug().nospace() << "[GrpLog] AVATAR_FETCH sender=" << sender.toString().left(16)
                           << " name=" << item.getDisplayName()
                           << " 折叠=" << (collapsed ? "是(连发,复用上一条头像)" : "否(显示头像)")
                           << " 真实头像为空=" << (senderAvatar.isNull() ? "是" : "否");
    } else if (settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble) {
        // 气泡模式下完全不需要头像列（纯文字版式）时才会走到这里。
        qDebug().nospace() << "[GrpLog] AVATAR_SKIPPED(noAvatarColumn)"
                           << " sender=" << sender.toString().left(16)
                           << " name=" << item.getDisplayName();
    }

    qDebug() << "[FT_DEBUG] ChatWidget::renderItem contentType=" << (int)item.getContentType();
    switch (item.getContentType()) {
    case ChatLogItem::ContentType::message: {
        const auto& chatLogMessage = item.getContentAsMessage();

        // 【自定义】群消息渲染打点：记录渲染时机、发送者、状态（决定气泡样式）
        qDebug().nospace() << "[GrpLog] MSG_RENDER"
                           << " sender=" << sender.toString().left(8)
                           << " self=" << (isSelf ? "1" : "0")
                           << " state=" << static_cast<int>(chatLogMessage.state)
                           << " len=" << chatLogMessage.message.content.size();

        // 【群聊气泡头像：同一发言人连发多条只显示一次头像】
        //
        // showSenderInfo 决定"要不要建头像列"，bubbleTopLabel 决定"要不要显示名字"。
        // 折叠时（hideName）两者都要关掉：
        //   - 只关名字 → 头像列照建，但内容空 → 出现一块空白（原 bug）
        //   - 只关头像 → 名字仍重复 → 不符合预期
        // 两者必须一起随 hideName 关闭，这正是"连发多条只显示一次头像+名字"的实现。
        renderMessageRaw(item.getDisplayName(), isSelf, colorizeNames_, chatLogMessage, chatMessage,
                         documentCache, smileyPack, settings, style, senderAvatar,
                         isGroupChat && !hideName, isGroupChat && !hideName,
                         isGroupChat && hideName);

        break;
    }
    case ChatLogItem::ContentType::fileTransfer: {
        qDebug() << "[FT_DEBUG] ChatWidget::renderItem -> fileTransfer branch";
        const auto& file = item.getContentAsFile();
        qDebug() << "[FT_DEBUG] renderFile calling with name=" << file.file.fileName << "status=" << file.file.status;
        renderFile(item.getDisplayName(), file.file, isSelf, item.getTimestamp(), chatMessage,
                   senderAvatar);
        qDebug() << "[FT_DEBUG] renderFile done, chatMessage null?=" << (chatMessage.get() == nullptr);
        break;
    }
    case ChatLogItem::ContentType::systemMessage: {
        const auto& systemMessage = item.getContentAsSystemMessage();

        // 【自定义】屏蔽所有"谁上线/下线/加入/离开/改名"系统播报，
        // 无论是否历史库里已存，一律渲染为不可见，彻底去掉。
        // 注意：peerStateChange 仍是"被设为管理员/移除管理员/被踢出群聊"等合法通知，不在此屏蔽。
        const bool isPresence =
            systemMessage.messageType == SystemMessageType::userJoinedConference
            || systemMessage.messageType == SystemMessageType::userLeftConference
            || systemMessage.messageType == SystemMessageType::selfJoinedConference
            || systemMessage.messageType == SystemMessageType::selfLeftConference
            || systemMessage.messageType == SystemMessageType::userWentOffline
            || systemMessage.messageType == SystemMessageType::peerNameChanged;
        if (isPresence) {
            chatMessage = ChatMessage::createChatInfoMessage(systemMessage.toString(),
                                                             ChatMessage::INFO,
                                                             systemMessage.timestamp, documentCache,
                                                             settings, style);
            chatMessage->setVisible(false); // 完全不可见，且不留空白内容
            break;
        }

        auto chatMessageType = getChatMessageType(systemMessage);

        // 【自定义】气泡模式下：通话记录（呼出/呼入/结束）做成气泡显示，不居中
        const bool isBubbleMode = (settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble);
        const bool isCallMsg = (systemMessage.messageType == SystemMessageType::outgoingCall
                                || systemMessage.messageType == SystemMessageType::incomingCall
                                || systemMessage.messageType == SystemMessageType::callEnd);
        // 【自定义】录音提示（开始/完成/失败/取消）：本人视角，做成自己一侧的绿色气泡
        const bool isVoiceMsg = (systemMessage.messageType == SystemMessageType::voiceRecordStarted
                                 || systemMessage.messageType == SystemMessageType::voiceRecordFinished
                                 || systemMessage.messageType == SystemMessageType::voiceRecordFailed
                                 || systemMessage.messageType == SystemMessageType::voiceRecordCancelled);
        if (isBubbleMode && (isCallMsg || isVoiceMsg)) {
            const bool isOutgoing = isCallMsg ? (systemMessage.messageType == SystemMessageType::outgoingCall)
                                              : true;
            const bool isSelf = isOutgoing;
            const QString displayName = isSelf ? QString() : item.getDisplayName();
            // 构造一个 ChatLogMessage 用于气泡渲染
            ChatLogMessage bubbleMsg;
            bubbleMsg.message.content = systemMessage.toString();
            bubbleMsg.message.isAction = false;
            bubbleMsg.message.isEdited = false;
            bubbleMsg.message.timestamp = systemMessage.timestamp;
            bubbleMsg.state = MessageState::complete;
            renderMessageRaw(displayName, isSelf, colorizeNames_, bubbleMsg,
                             chatMessage, documentCache, smileyPack, settings, style,
                             senderAvatar, isGroupChat);
            // 【自定义】录音失败/取消：气泡文字强制红色，与"录音中/完成"区分
            if (isVoiceMsg
                && (systemMessage.messageType == SystemMessageType::voiceRecordFailed
                    || systemMessage.messageType == SystemMessageType::voiceRecordCancelled)) {
                auto* msgObj = dynamic_cast<ChatMessage*>(chatMessage.get());
                if (msgObj != nullptr) {
                    auto* text = qobject_cast<Text*>(msgObj->getContent(msgObj->getContentColumn()));
                    if (text != nullptr) {
                        text->setForceColor(QColor(0xd6, 0x4d, 0x3a));
                    }
                }
            }
        } else {
            chatMessage = ChatMessage::createChatInfoMessage(systemMessage.toString(), chatMessageType,
                                                             systemMessage.timestamp, documentCache,
                                                             settings, style);
            // Ignore caller's decision to hide the name. We show the icon in the
            // slot of the sender's name so we always want it visible
            hideName = false;
        }
        break;
    }
    }

    if (hideName) {
        // 【自定义】气泡模式下 col0 是已读状态/零宽占位，不隐藏
        auto* msg = dynamic_cast<ChatMessage*>(chatMessage.get());
        if (msg == nullptr || !msg->isBubbleMode()) {
            /* 【崩溃根治】原来直接 getContent(0)->hide()。取不到内容时这就是
             * 对空指针调用虚函数，崩在 Qt 的 QGraphicsItem::setVisible 里
             * （异常码 0xc0000005）。同理 getContent 也不要在这里裸解引用，
             * 判空统一收口到 ChatLine::hideContent，调用方只表达意图。 */
            qDebug() << "[CrashTrace] renderItem hideName -> ChatLine::hideContent(0)";
            chatMessage->hideContent(0);
        }
    }
}

void ChatWidget::renderFile(QString displayName, ToxFile file, bool isSelf, QDateTime timestamp,
                            ChatLine::Ptr& chatMessage, const QPixmap& senderAvatar)
{
    qDebug() << "[FT_DEBUG] renderFile entry name=" << file.fileName << "status=" << file.status << "isSelf=" << isSelf;
    const bool isVoice = file.fileName.endsWith(".opus", Qt::CaseInsensitive);

    if (isVoice && file.status == ToxFile::FINISHED) {
        if (!chatMessage) {
            chatMessage = ChatMessage::createVoiceMessage(displayName, file, timestamp,
                                                           documentCache, settings, style, isSelf,
                                                           senderAvatar);
        } else {
            auto* msg = dynamic_cast<ChatMessage*>(chatMessage.get());
            const int contentCol = msg != nullptr ? msg->getContentColumn() : 1;
            auto* proxy = dynamic_cast<ChatLineContentProxy*>(chatMessage->getContent(contentCol));
            if (proxy) {
                if (qobject_cast<VoiceMessagePlayer*>(proxy->getWidget())) {
                    return; // already replaced, skip
                }
            }
            // 【自定义】气泡模式：语音消息按 192 方框显示，并保留名字标签
            const bool bubbleMode =
                settings.getChatLayoutStyle() == Settings::ChatLayoutStyle::Bubble;
            auto* player = new VoiceMessagePlayer(file.filePath);
            if (bubbleMode) {
                player->setBubbleMode(true, displayName);
            } else {
                player->setMinimumWidth(280);
            }
            player->setFileStatus(file.status == ToxFile::FINISHED,
                                  style.getColor(Style::ColorPalette::TransferGood),
                                  style.getColor(Style::ColorPalette::TransferBad));
            auto* newProxy = new ChatLineContentProxy(player, 280, 0.6f);
            if (bubbleMode) {
                newProxy->setFixedWidthMode(true);
            }
            chatMessage->replaceContent(contentCol, newProxy);
        }
        return;
    }

    if (!chatMessage) {
        qDebug() << "[FT_DEBUG] renderFile creating new message, coreFile null?=" << (coreFile == nullptr);
        assert(coreFile);
        chatMessage = ChatMessage::createFileTransferMessage(displayName, *coreFile, file, isSelf,
                                                               timestamp, documentCache, settings,
                                                               style, messageBoxManager, senderAvatar,
                                                               isGroupChat);
        qDebug() << "[FT_DEBUG] renderFile created chatMessage null?=" << (chatMessage.get() == nullptr);
        if (chatMessage) {
            auto* msg = dynamic_cast<ChatMessage*>(chatMessage.get());
            const int contentCol = msg != nullptr ? msg->getContentColumn() : 1;
            if (auto* proxy = qobject_cast<ChatLineContentProxy*>(chatMessage->getContent(contentCol))) {
                if (auto* ftWidget = qobject_cast<FileTransferWidget*>(proxy->getWidget())) {
                    connect(ftWidget, &FileTransferWidget::dismissRequested, this,
                            [this, weakLine = std::weak_ptr<ChatLine>(chatMessage)]() {
                                if (auto line = weakLine.lock()) {
                                    const ChatLogIdx idx = getIdxFromLine(line);
                                    if (chatLineStorage->contains(idx) && (*chatLineStorage)[idx] == line) {
                                        chatLog.removeMessage(idx);
                                    }
                                }
                            });
                }
            }
        }
    } else {
        auto* msg = dynamic_cast<ChatMessage*>(chatMessage.get());
        const int contentCol = msg != nullptr ? msg->getContentColumn() : 1;
        /* 【崩溃修复】getContent 列号越界时返回空指针，此处连续三次未判空，
         * 空指针一路传到 onFileTransferUpdate 上崩溃。 */
        auto* proxy = qobject_cast<ChatLineContentProxy*>(chatMessage->getContent(contentCol));
        if (proxy == nullptr) {
            return;
        }
        auto* ftWidget = qobject_cast<FileTransferWidget*>(proxy->getWidget());
        if (ftWidget == nullptr) {
            return;
        }
        ftWidget->onFileTransferUpdate(file);
    }
}

/**
 * @brief Determine if the name at the given idx needs to be hidden
 * @param idx ChatLogIdx of the message
 * @param prevIdxRendered Hint if the previous index is going to be rendered at
 * all. If the previous line is not rendered we always show the name
 * @return True if the name should be hidden, false otherwise
 */
bool ChatWidget::needsToHideName(ChatLogIdx idx, bool prevIdxRendered) const
{
    // If the previous message is not rendered we should show the name
    // regardless of other constraints

    if (!prevIdxRendered) {
        return false;
    }

    const auto& prevItem = chatLog.at(idx - 1);
    const auto& currentItem = chatLog.at(idx);

    // Always show the * in the name field for action messages
    if (currentItem.getContentType() == ChatLogItem::ContentType::message
        && currentItem.getContentAsMessage().message.isAction) {
        return false;
    }

    const qint64 messagesTimeDiff = prevItem.getTimestamp().secsTo(currentItem.getTimestamp());
    return currentItem.getSender() == prevItem.getSender() && messagesTimeDiff < repNameAfter;
}

bool ChatWidget::shouldRenderMessage(ChatLogIdx idx) const
{
    // 正在读远处历史时，不把最新消息越过中间缺口硬插到当前窗口尾部。
    return chatLineStorage->contains(idx) || !chatLineStorage->hasIndexedMessage()
           || idx == chatLineStorage->lastIdx() + 1;
}

void ChatWidget::disableSearchText()
{
    if (!chatLineStorage->contains(searchPos.logIdx)) {
        return;
    }

    auto line = (*chatLineStorage)[searchPos.logIdx];
    // 【自定义】气泡模式下文本列索引不同，改用 getContentColumn()
    auto* msgObj = dynamic_cast<ChatMessage*>(line.get());
    const int textCol = msgObj != nullptr ? msgObj->getContentColumn() : 1;
    auto* text = qobject_cast<Text*>(line->getContent(textCol));
    text->deselectText();
}

void ChatWidget::removeSearchPhrase()
{
    disableSearchText();
}

void ChatWidget::jumpToDate(QDate date)
{
    auto idx = firstItemAfterDate(date, chatLog);
    jumpToIdx(idx);
}

void ChatWidget::jumpToIdx(ChatLogIdx idx)
{
    if (idx == chatLog.getNextIdx()) {
        idx = chatLog.getNextIdx() - 1;
    }

    if (chatLineStorage->contains(idx)) {
        scrollToLine((*chatLineStorage)[idx]);
        return;
    }

    // If the requested idx is not currently rendered we need to request a
    // render and jump to the requested line after the render completes
    renderCompletionFns.emplace_back([this, idx] {
        if (chatLineStorage->contains(idx)) {
            scrollToLine((*chatLineStorage)[idx]);
        }
    });

    // If the chat log is empty it's likely the user has just cleared. In this
    // case it makes more sense to present the jump as if we're coming from the
    // bottom
    const int windowChunkSize = settings.getChatWindowChunkSize();
    if (chatLineStorage->hasIndexedMessage() && idx > chatLineStorage->lastIdx()) {
        setRenderedWindowEnd(clampedAdd(idx, windowChunkSize, chatLog));
    } else {
        setRenderedWindowStart(clampedAdd(idx, -windowChunkSize, chatLog));
    }
}

ChatLogIdx ChatWidget::getRenderedStartIdx() const
{
    if (!chatLineStorage->hasIndexedMessage()) {
        return ChatLogIdx(-1);
    }
    return chatLineStorage->firstIdx();
}

ChatLogIdx ChatWidget::getRenderedEndIdx() const
{
    if (!chatLineStorage->hasIndexedMessage()) {
        return ChatLogIdx(-1);
    }
    return chatLineStorage->lastIdx();
}
