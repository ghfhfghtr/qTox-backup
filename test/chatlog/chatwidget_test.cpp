#include <QGraphicsSceneMouseEvent>
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/chatlog/chatwidget.h"
#include "src/chatlog/content/typingindicator.h"
#include "src/chatlog/content/text.h"
#include "src/chatlog/content/image.h"
#include "src/chatlog/content/notificationicon.h"
#include "src/model/friend.h"
#include "src/widget/genericchatroomwidget.h"
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/tool/chattextedit.h"

#include "src/chatlog/chatlogpagingbridge.h"
#include "src/chatlog/documentcache.h"
#include "src/core/core.h"
#include "mock/mockbootstraplistgenerator.h"
#include "mock/mockcoresettings.h"
#include "src/core/icoreidhandler.h"
#include "src/model/ichatlog.h"
#include "src/persistence/settings.h"
#include "src/persistence/paths.h"
#include "src/persistence/smileypack.h"
#include "src/widget/style.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QApplication>
#include <QClipboard>
#include <QGraphicsItem>
#include <QImage>
#include <QMap>
#include <QPaintEvent>
#include <QPainter>
#include <QObject>
#include <QScrollBar>
#include <QPushButton>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextLayout>
#include <QtTest/QtTest>

#include <algorithm>

class MockChatLog : public IChatLog
{
    Q_OBJECT
public:
    explicit MockChatLog(size_t numMessages, int messagesPerDay_ = 10);
    ~MockChatLog() override;

    const ChatLogItem& at(ChatLogIdx idx) const override;
    SearchResult searchForward(SearchPos pos, const QString& phrase,
                               const ParameterSearch& parameter) const override;
    SearchResult searchBackward(SearchPos pos, const QString& phrase,
                                const ParameterSearch& parameter) const override;
    ChatLogIdx getFirstIdx() const override;
    ChatLogIdx getNextIdx() const override;
    std::vector<IChatLog::DateChatLogIdxPair> getDateIdxs(const QDate& startDate,
                                                          size_t maxDates) const override;
    void addSystemMessage(const SystemMessage& message) override;
    /* 分页加载：测试桩通过「造出更多历史」来模拟 loadOlderMessages，
     * 这样 ChatWidget 的分页分支（滚动触发、窗口回收、引用跳转兜底）
     * 在自动化测试里也能被真正跑到，而不是因 dynamic_cast 探测失败被跳过。 */
    size_t evictBefore(ChatLogIdx beforeIdx) override;
    bool supportsPagedHistory() const override { return true; }
    size_t loadOlderMessages(size_t pageSize) override;

    /// 测试控制：模拟"数据库里还有 rows 条更早的历史没载入"
    /// 必须同时抬高 idxBase —— ChatWidget 的 hasMoreOlder() 判的是
    /// getFirstIdx() > 0，只设 remainingHistory 不够（窗口起点仍是 0，
    /// 分页分支永远不会触发，见 testPagingLoadsOlderOnScrollUp 首条断言）。
    void setRemainingHistory(size_t rows)
    {
        remainingHistory = rows;
        if (idxBase < rows) {
            idxBase = rows;
        }
    }
    /// 测试观测：loadOlderMessages 被调用的次数
    int loadOlderCallCount() const { return loadCalls; }
    /// 测试观测：evictBefore 实际卸载的条数累计
    size_t evictedTotal() const { return evictedRows; }
    void removeMessage(ChatLogIdx idx) override;

    void addMessage(const QString& content);
    void addGroupMessage(const QString& content)
    {
        Message msg;
        msg.content = content;
        msg.timestamp = QDateTime::currentDateTime();
        items.emplace_back(ToxPk(QString(64, QChar(char16_t('a' + items.size() % 5)))), QStringLiteral("群成员"),
                           ChatLogMessage{MessageState::complete, msg});
        emit itemUpdated(ChatLogIdx(items.size() - 1));
    }
    void addFileTransfer();
    void notifyUpdated(ChatLogIdx idx) { emit itemUpdated(idx); }
    ChatLogIdx addOwnPendingMessage();
    void deliverMessage(ChatLogIdx idx);
    void advanceFile(ChatLogIdx idx, uint64_t bytes);

    /// 测试控制：把窗口头部若干条当作"不可渲染的空条目"（内容类型 unloaded）。
    /// 真实场景里这对应分页窗口开头被回收、尚未装载的条目：会话里"有"这个下标，
    /// 但界面上没有它对应的行，于是已渲染窗口的起点会大于会话的首下标。
    void setUnloadedBefore(size_t n) { unloadedBefore = n; }

    /// 测试控制：只写入会话、不触发 itemUpdated。
    /// 用于复现现场真实顺序：新消息先进入会话，界面先"滚到底"，之后才渲染该条。
    ChatLogIdx addMessageSilently(const QString& content, const QString& name=QStringLiteral("Sender"));

private:
    std::vector<ChatLogItem> items;
    int messagesPerDay;

    /* ---- 分页加载测试状态 ----
     * remainingHistory 模拟"数据库里还有多少条更早的历史没载入"。
     * 首条消息的 idx 一旦大于 0，IChatLog::getFirstIdx() 就该报告它，
     * 但 MockChatLog 用 vector 存储、idx 恒从 0 起，所以这里单独用
     * idxBase 记录"逻辑上更早还有多少条"，让 hasMoreOlder() 判断成立。 */
    size_t remainingHistory = 0;
    size_t idxBase = 0;
    size_t unloadedBefore = 0;
    int loadCalls = 0;
    size_t evictedRows = 0;
};

MockChatLog::MockChatLog(size_t numMessages, int messagesPerDay_)
    : messagesPerDay(messagesPerDay_)
{
    for (size_t i = 0; i < numMessages; ++i) {
        Message msg;
        msg.content = QString("Message %1").arg(i);
        // Every messagesPerDay messages, increment the day
        msg.timestamp = QDateTime(QDate(2020, 1, 1).addDays(i / messagesPerDay), QTime(12, 0))
                            .addSecs(i % messagesPerDay);
        items.emplace_back(ToxPk(), QString("Sender %1").arg(i % 5),
                           ChatLogMessage{MessageState::complete, msg});
    }
}

MockChatLog::~MockChatLog() = default;

const ChatLogItem& MockChatLog::at(ChatLogIdx idx) const
{
    /* idx 是全局序号，items 是当前窗口（可能只覆盖 [idxBase, idxBase+size)）。
     * 必须减去 idxBase 才能定位 —— 否则分页测试里 idxBase>0 时全部越界，
     * 实测报 0xC0000005 访问违规。
     * 越界时返回 unloaded 占位项而非崩溃：真实实现（SessionChatLog::at）
     * 在 idx 不在窗口时也是返回占位项，行为对齐。 */
    const size_t offset = idx.get() - idxBase;
    if (idx.get() < idxBase || idx.get() < unloadedBefore || offset >= items.size()) {
        qWarning() << "MockChatLog::at: idx" << idx.get() << "超出窗口 ["
                   << idxBase << "," << idxBase + items.size() << ")";
        static const ChatLogItem placeholder;
        return placeholder;
    }
    return items.at(offset);
}

SearchResult MockChatLog::searchForward(SearchPos pos, const QString& phrase,
                                        const ParameterSearch& parameter) const
{
    std::ignore = parameter;
    /* idx 是全局序号，往返都要减/加 idxBase，见 at() 的注释 */
    for (size_t g = std::max(pos.logIdx.get(), idxBase); g < idxBase + items.size(); ++g) {
        const auto& item = items[g - idxBase];
        if (item.getContentType() == ChatLogItem::ContentType::message) {
            const auto& content = item.getContentAsMessage().message.content;
            if (content.contains(phrase)) {
                SearchResult result;
                result.found = true;
                result.pos.logIdx = ChatLogIdx(g);
                result.start = content.indexOf(phrase);
                result.len = phrase.length();
                return result;
            }
        }
    }
    return {};
}

SearchResult MockChatLog::searchBackward(SearchPos pos, const QString& phrase,
                                         const ParameterSearch& parameter) const
{
    std::ignore = parameter;
    size_t g = std::min(pos.logIdx.get(), idxBase + items.size() - 1);
    if (g < idxBase) {
        return {};
    }
    for (int i = static_cast<int>(g - idxBase); i >= 0; --i) {
        const auto& item = items[i];
        if (item.getContentType() == ChatLogItem::ContentType::message) {
            const auto& content = item.getContentAsMessage().message.content;
            if (content.contains(phrase)) {
                SearchResult result;
                result.found = true;
                result.pos.logIdx = ChatLogIdx(i + idxBase);
                result.start = content.indexOf(phrase);
                result.len = phrase.length();
                return result;
            }
        }
    }
    return {};
}

ChatLogIdx MockChatLog::getFirstIdx() const
{
    // idxBase 模拟"更早还有 N 条历史没载入"，见成员注释
    return ChatLogIdx(idxBase);
}

ChatLogIdx MockChatLog::getNextIdx() const
{
    return ChatLogIdx(idxBase + items.size());
}

std::vector<IChatLog::DateChatLogIdxPair> MockChatLog::getDateIdxs(const QDate& startDate,
                                                                   size_t maxDates) const
{
    std::vector<IChatLog::DateChatLogIdxPair> result;
    for (size_t i = 0; i < items.size(); i += messagesPerDay) {
        auto date = items[i].getTimestamp().date();
        if (date >= startDate) {
            result.push_back({date, ChatLogIdx(i)});
            if (result.size() >= maxDates)
                break;
        }
    }
    return result;
}

void MockChatLog::addSystemMessage(const SystemMessage& message)
{
    const ChatLogIdx newIdx(idxBase + items.size());
    items.emplace_back(message);
    emit itemUpdated(newIdx);
}

void MockChatLog::removeMessage(ChatLogIdx idx)
{
    /* idx 是全局序号，越界或不在窗口内直接忽略（见 at() 的注释） */
    if (idx < getFirstIdx() || idx >= getNextIdx()) {
        return;
    }
    emit itemRemoved(idx);
    items[idx.get() - idxBase] = ChatLogItem{};
}

/**
 * @brief 分页加载测试桩：把窗口最旧的 n 条还给"数据库"
 *
 * 语义与真实的 SessionChatLog::evictBefore() 一致：
 *   - 从 items 头部真正删除（否则 getFirstIdx/getNextIdx 与 items.size()
 *     会不一致，ChatWidget 按 idx 访问时越界，实测 0xC0000005 访问违规）；
 *   - 窗口起点 idxBase 前移到被删的条数处；
 *   - 返回实际删除的条数。
 */
size_t MockChatLog::evictBefore(ChatLogIdx beforeIdx)
{
    /* beforeIdx 是「窗口内要保留的起点」；换算成相对 items 的偏移量 */
    const size_t keepFrom = beforeIdx.get() - idxBase; // 相对偏移
    if (keepFrom >= items.size()) {
        return 0;
    }

    const size_t evicted = keepFrom;
    /* ChatLogItem 不可拷贝，必须逐个重建。
     * 注意按 ContentType 分派：系统消息/文件消息不能走
     * getContentAsMessage()，那会返回错类型的引用（实测 0xC0000005）。 */
    std::vector<ChatLogItem> keep;
    keep.reserve(items.size() - evicted);
    for (size_t i = evicted; i < items.size(); ++i) {
        const auto& it = items[i];
        switch (it.getContentType()) {
        case ChatLogItem::ContentType::message:
            keep.emplace_back(it.getSender(), it.getDisplayName(),
                              it.getContentAsMessage());
            break;
        case ChatLogItem::ContentType::fileTransfer:
            keep.emplace_back(it.getSender(), it.getDisplayName(),
                              it.getContentAsFile());
            break;
        case ChatLogItem::ContentType::systemMessage:
            keep.emplace_back(it.getContentAsSystemMessage());
            break;
        case ChatLogItem::ContentType::unloaded:
            keep.emplace_back();
            break;
        }
    }
    items.swap(keep);

    idxBase += evicted;
    evictedRows += evicted;
    return evicted;
}

/**
 * @brief 分页加载测试桩：从"数据库"造出更早的一批消息
 *
 * 语义与真实的 ChatHistory::loadOlderMessages() 一致：
 *   - 把更早的历史装进内存窗口（这里表现为 items 前面插入 + idxBase 减少）
 *   - 返回实际装入的条数
 *   - 已经到最开头时返回 0
 *
 * idxBase 减小的同时 items 前面插入对应数量的占位消息，保证
 * getNextIdx() - getFirstIdx() 始终等于 items.size()（窗口行数不变），
 * 与真实实现"装回历史会撑大窗口"的行为一致。
 */
size_t MockChatLog::loadOlderMessages(size_t pageSize)
{
    ++loadCalls;
    if (remainingHistory == 0 || idxBase == 0) {
        return 0;
    }

    const size_t n = std::min(pageSize, std::min(remainingHistory, idxBase));

    /* 在最前面插入 n 条占位消息（内容带上 "Older" 以便测试断言）。
     * 注意 ChatLogItem 内部持有 unique_ptr、不可拷贝，所以只能逐个 emplace，
     * 不能用 vector::insert 或 resize。 */
    for (size_t i = n; i > 0; --i) {
        Message msg;
        msg.content = QString("Older message %1").arg(i, 8, 10, QLatin1Char('0'));
        msg.timestamp = QDateTime(QDate(2019, 12, 1), QTime(12, 0))
                            .addSecs(static_cast<int>(i));
        items.emplace(items.begin(), ToxPk(), QString("Older Sender"),
                      ChatLogMessage{MessageState::complete, msg});
    }

    idxBase -= n;
    remainingHistory -= n;
    return n;
}

void MockChatLog::addMessage(const QString& content)
{
    Message msg;
    msg.content = content;
    msg.timestamp = QDateTime::currentDateTime();
    const ChatLogIdx newIdx(idxBase + items.size());
    // 模拟"对方"发来的消息：发送者必须与 getSelfPublicKey() 返回的 ToxPk 不同，
    // 否则 chatwidget.cpp:1960 会命中"自己发消息必钉底"，把滚离底部的视口拽回，
    // 这正是 testStickToBottom 注释要隔离的语义
    const ToxPk friendPk{QByteArray(32, 0x01)};
    items.emplace_back(friendPk, "Sender", ChatLogMessage{MessageState::complete, msg});
    emit itemUpdated(newIdx);
}

ChatLogIdx MockChatLog::addMessageSilently(const QString& content, const QString& name)
{
    Message msg;
    msg.content = content;
    msg.timestamp = QDateTime::currentDateTime();
    const ChatLogIdx newIdx(idxBase + items.size());
    const ToxPk friendPk{QByteArray(32, 0x01)};
    items.emplace_back(friendPk, name, ChatLogMessage{MessageState::complete, msg});
    return newIdx;
}

void MockChatLog::addFileTransfer()
{
    ChatLogFile file;
    file.timestamp = QDateTime::currentDateTime();
    file.file.fileName = "test.txt";
    file.file.resumeFileId = QByteArray("\x01\x02\x03\x04", 4);
    file.file.fileKind = 0;
    file.file.status = ToxFile::TRANSMITTING;
    file.file.progress = ToxFileProgress(1024 * 1024);

    const ChatLogIdx newIdx(idxBase + items.size());
    items.emplace_back(ToxPk(), "Sender", file);
    emit itemUpdated(newIdx);
}

ChatLogIdx MockChatLog::addOwnPendingMessage()
{
    Message message;
    message.content = QStringLiteral("发送状态测试");
    message.timestamp = QDateTime::currentDateTime();
    const ChatLogIdx idx(idxBase + items.size());
    items.emplace_back(ToxPk(), QStringLiteral("自己"),
                       ChatLogMessage{MessageState::pending, message});
    emit itemUpdated(idx);
    return idx;
}

void MockChatLog::deliverMessage(ChatLogIdx idx)
{
    items.at(idx.get() - idxBase).getContentAsMessage().state = MessageState::complete;
    emit itemUpdated(idx);
}

void MockChatLog::advanceFile(ChatLogIdx idx, uint64_t bytes)
{
    items.at(idx.get() - idxBase).getContentAsFile().file.progress.addSample(bytes);
    emit itemUpdated(idx);
}

class ViewportPaintObserver : public QObject
{
public:
    int fullPaints = 0;
    int paints = 0;
protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) {
            ++paints;
            const auto* widget = qobject_cast<QWidget*>(object);
            const auto* paint = static_cast<QPaintEvent*>(event);
            if (widget != nullptr && paint->region().contains(widget->rect())) {
                ++fullPaints;
            }
        }
        return false;
    }
};

class MockMessageBoxManager : public IMessageBoxManager
{
public:
    ~MockMessageBoxManager() override;
    void showInfo(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    void showWarning(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    void showError(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    bool askQuestion(const QString& title, const QString& msg, bool d = false, bool warning = true,
                     bool yesno = true) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = warning;
        std::ignore = yesno;
        return d;
    }
    bool askQuestion(const QString& title, const QString& msg, const QString& button1,
                     const QString& button2, bool d = false, bool warning = true) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = button1;
        std::ignore = button2;
        std::ignore = warning;
        return d;
    }
    void confirmExecutableOpen(const QFileInfo& file) override
    {
        std::ignore = file;
    }
};

MockMessageBoxManager::~MockMessageBoxManager() = default;

class MockCoreIdHandler : public ICoreIdHandler
{
public:
    ~MockCoreIdHandler() override;
    ToxId getSelfId() const override
    {
        return {};
    }
    ToxPk getSelfPublicKey() const override
    {
        return {};
    }
    QString getUsername() const override
    {
        return "Self";
    }
};

MockCoreIdHandler::~MockCoreIdHandler() = default;

class MockChatWidget : public ChatWidget
{
public:
    using ChatWidget::ChatWidget;
    ~MockChatWidget() override;
    bool mockActiveTransfer = false;
    bool showsMessage(const QString& message) const
    {
        const auto* view = static_cast<const QGraphicsView*>(this);
        const auto visible = mapToScene(viewport()->rect()).boundingRect();
        for (auto* item : view->scene()->items(visible)) {
            const auto* text = dynamic_cast<Text*>(item);
            if (item->isVisible() && text != nullptr && text->getText() == message)
                return true;
        }
        return false;
    }
    bool isActiveFileTransfer(ChatLine::Ptr /*l*/) override
    {
        return mockActiveTransfer;
    }
};

MockChatWidget::~MockChatWidget() = default;

class SelectionTestText : public Text
{
public:
    using Text::Text;
    QTextDocument* formattedDocument() { visibilityChanged(true); return doc; }
    QRectF metadataBox() { visibilityChanged(true); return timeMetadataRect(); }
    QRectF footerBox() { visibilityChanged(true); return readMoreControlRect(); }

    QPointF cursorPoint(int cursor)
    {
        regenerate();
        const QRect rect = boundingRect().toAlignedRect();
        for (int y = rect.top(); y <= rect.bottom(); ++y)
            for (int x = rect.left(); x <= rect.right(); ++x) {
                const QPointF point = mapToScene(QPointF(x + 0.5, y + 0.5));
                if (cursorFromPos(point) == cursor)
                    return point;
            }
        return {};
    }

    bool selectBetween(const QString& first, const QString& last)
    {
        regenerate();
        if (doc == nullptr) {
            return false;
        }
        const auto start = doc->find(first);
        const auto end = doc->find(last);
        if (start.isNull() || end.isNull()) {
            return false;
        }
        // 使用真实文档命中坐标驱动拖选，不直接修改选区内部字段。
        auto positionFor = [this](int cursor, QPointF& result) {
            const QRect rect = boundingRect().toAlignedRect();
            for (int y = rect.top(); y <= rect.bottom(); ++y) {
                for (int x = rect.left(); x <= rect.right(); ++x) {
                    const QPointF point = mapToScene(QPointF(x + 0.5, y + 0.5));
                    if (cursorFromPos(point) == cursor) {
                        result = point;
                        return true;
                    }
                }
            }
            return false;
        };
        QPointF from, to;
        if (!positionFor(start.selectionStart(), from)
            || !positionFor(end.selectionEnd(), to)) {
            return false;
        }
        selectionStarted(from);
        selectionMouseMove(to);
        return true;
    }
};

class SelectionTestLine : public ChatLine
{
public:
    explicit SelectionTestLine(Text* text)
    {
        addColumn(text, ColumnFormat(1.0, ColumnFormat::VariableSize));
    }
};

class StatusOverrideWidget : public GenericChatroomWidget
{
public:
    using GenericChatroomWidget::GenericChatroomWidget;
    void setAsActiveChatroom() override { setActive(true); }
    void setAsInactiveChatroom() override { setActive(false); }
    void updateStatusLight() override {}
    void resetEventFlags() override {}
    QString getStatusString() const override { return {}; }
    const Chat* getChat() const override { return nullptr; }
    QString visibleStatus() const { return statusMessageLabel->fullText(); }
};

class TestChatWidget : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void testInitialState();
    void testReturnToLatestPaintsMessages_data();
    void testReturnToLatestPaintsMessages();
    void testGroupMessagesStayAtVisibleBottom();
    void testHiddenGroupPresenceDoesNotLeaveGaps();
    void testScrollUpPagination();
    void testScrollDownPagination();
    void testJumpToIdx();
    void testRapidScrolling();
    void testWindowSizeLimitation();
    void testStickToBottom();
    void testSearch();
    void testSelection();
    void testTypingNotification();
    void testTypingTransitionWithIncomingMessage();
    void testJumpToDate();
    void testClear();
    void testRecallClosesGap();
    void testSystemMessage();
    void testScrollStress();
    void testResizeAndInterrupt();
    void testClearPreservesFileTransfers();
    void testHideWithManyUnindexedLinesDoesNotClearChat();
    /* ---- 分页加载（Signal 式按需加载）---- */
    void testPagingLoadsOlderOnScrollUp();
    void testPagingEvictsWhenWindowExceedsLimit();
    void testPagingDisabledWithoutSupport();
    void testPagingAtOldestDoesNotLoadForever();
    /* ---- 追加消息稳定性（不闪屏、不重刷）---- */
    void testAppendKeepsExistingLines();
    void testWindowExpandKeepsExistingLines();
    void testRepeatedAppendKeepsVisibleLinesStill();
    void testUnchangedUpdateDoesNotRepaintViewport();
    void testDeliveryDoesNotPullHistoryToBottom();
    void testThousandsOfMessagesRemainStable();
    void testFileProgressKeepsHistoryPosition();
    void testMessageCopyUsesPartialSelection();
    void testModifierClicksSelectDisjointMessagesAndRanges();
    void testMouseDragAcrossMessages_data();
    void testMouseDragAcrossMessages();
    void testThemeSelectionColors();
    void testCopiedMessagesKeepSpeakers();
    void testBubbleBodyUsesReadableMediumWeight();
    void testBubbleMetadataDoesNotOverlapAfterScaling();
    void testLongBubbleUsesFullTextWidth();
    void testLongBubbleFooterKeepsTimeSeparate();
    void testBubbleReadabilityFollowsActualBackground();
    void testAvatarRefreshPreservesIdleHistory();
    void testCollapsedAvatarSpaceStaysEmpty();
    void testTypingAvatarDoesNotMoveHistory();
    void testHiddenGroupPresenceDoesNotLeaveGaps();
    void testSidebarTypingRestoresLatestStatus();
    void testMessageFontSizeUpdatesHistoryAndDraft();

private:
    std::unique_ptr<QTemporaryDir> tempHome;
    std::unique_ptr<MockMessageBoxManager> messageBoxManager;
    std::unique_ptr<Settings> settings;
    std::unique_ptr<Style> style;
    std::unique_ptr<SmileyPack> smileyPack;
    std::unique_ptr<DocumentCache> documentCache;
    std::unique_ptr<MockCoreIdHandler> idHandler;
    std::unique_ptr<MockChatLog> chatLog;
    std::unique_ptr<MockChatWidget> chatWidget;

    void waitForRender(QSignalSpy& spy)
    {
        // 首次完成信号之后还可能发生滚动条引起的二次排版，须等到真正空闲。
        for (int i = 0; i < 2; ++i) {
            QTest::qWait(20);
            QTRY_VERIFY_WITH_TIMEOUT(!chatWidget->hasPendingRender() && !chatWidget->workerTimerBusy(), 5000);
        }
        spy.clear();
    }

    int getRenderedLineCount() const;
};

void TestChatWidget::init()
{
    tempHome = std::make_unique<QTemporaryDir>();
    qputenv("HOME", tempHome->path().toUtf8());
    qputenv("XDG_CONFIG_HOME", tempHome->path().toUtf8());

    messageBoxManager = std::make_unique<MockMessageBoxManager>();
    settings = std::make_unique<Settings>(*messageBoxManager, Paths::Portable::Portable);
    settings->getPaths().setPortablePath(tempHome->path());

    // Use smaller window sizes for faster tests
    settings->setChatMaxWindowSize(50);
    settings->setChatWindowChunkSize(20);

    style = std::make_unique<Style>();
    smileyPack = std::make_unique<SmileyPack>(*settings);
    documentCache = std::make_unique<DocumentCache>(*smileyPack, *settings);
    idHandler = std::make_unique<MockCoreIdHandler>();
    chatLog = std::make_unique<MockChatLog>(500);

    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);
}

void TestChatWidget::cleanup()
{
    chatWidget.reset();
    chatLog.reset();
    idHandler.reset();
    documentCache.reset();
    smileyPack.reset();
    style.reset();
    settings.reset();
    messageBoxManager.reset();
    tempHome.reset();
}

int TestChatWidget::getRenderedLineCount() const
{
    // scene is shadowed in ChatWidget, so we need to cast to QGraphicsView
    return static_cast<const QGraphicsView*>(chatWidget.get())->scene()->items().size();
}

void TestChatWidget::testInitialState()
{
    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    // Should be at bottom initially
    QVERIFY(vScroll->value() >= vScroll->maximum() - 1);

    // verify we have messages
    QVERIFY(vScroll->maximum() > 0);
}

void TestChatWidget::testHiddenGroupPresenceDoesNotLeaveGaps()
{
    chatWidget.reset();
    settings->setChatLayoutStyle(Settings::ChatLayoutStyle::Bubble);
    chatLog = std::make_unique<MockChatLog>(0);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                 *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->setGroupChat(true);
    chatWidget->resize(500, 600); chatWidget->show();
    QSignalSpy rendered(chatWidget.get(), &ChatWidget::renderFinished);
    chatLog->addGroupMessage(QStringLiteral("before-hidden-presence"));
    for (int i = 0; i < 20; ++i) {
        SystemMessage notice; notice.messageType = SystemMessageType::userJoinedConference;
        notice.timestamp = QDateTime::currentDateTime();
        notice.args[0] = QStringLiteral("participant");
        chatLog->addSystemMessage(notice);
    }
    chatLog->addGroupMessage(QStringLiteral("after-hidden-presence"));
    waitForRender(rendered);
    Text* before = nullptr; Text* after = nullptr;
    for (auto* item : static_cast<QGraphicsView*>(chatWidget.get())->scene()->items()) {
        auto* text = dynamic_cast<Text*>(item);
        if (!text) continue;
        if (text->getText() == QStringLiteral("before-hidden-presence")) before = text;
        if (text->getText() == QStringLiteral("after-hidden-presence")) after = text;
    }
    QVERIFY(before); QVERIFY(after);
    const qreal gap = after->sceneBoundingRect().top() - before->sceneBoundingRect().bottom();
    QVERIFY2(gap >= 0 && gap < 80, qPrintable(QStringLiteral("hidden notices left gap %1").arg(gap)));
}

void TestChatWidget::testGroupMessagesStayAtVisibleBottom()
{
    chatWidget.reset();
    settings->setChatLayoutStyle(Settings::ChatLayoutStyle::Bubble);
    chatLog = std::make_unique<MockChatLog>(0);
    for (int i = 0; i < 40; ++i) chatLog->addGroupMessage(QStringLiteral("群消息%1").arg(i));
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                 *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->setGroupChat(true);
    chatWidget->resize(600, 450);
    // 群聊常在后台创建并预载历史，之后才被切到前台。
    QTest::qWait(100);
    chatWidget->show();
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);
    QVERIFY(chatWidget->showsMessage(QStringLiteral("群消息39")));
    bool distorted=false;
    const auto distortion=connect(chatWidget.get(),&ChatWidget::renderFinished,this,[&]{
        if(distorted)return;distorted=true;
        chatWidget->setSceneRect(chatWidget->sceneRect().adjusted(0,0,0,3*chatWidget->viewport()->height()));
        chatWidget->verticalScrollBar()->setValue(chatWidget->verticalScrollBar()->maximum());
    });
    chatLog->addGroupMessage(QStringLiteral("延迟范围校正测试"));
    waitForRender(spy);QCoreApplication::processEvents();
    disconnect(distortion);
    QVERIFY(distorted);
    QVERIFY(chatWidget->showsMessage(QStringLiteral("延迟范围校正测试")));
    // 已在后台渲染的会话重新显示时，必须重新提交消息范围，不能沿用旧视口范围。
    chatWidget->hide();
    const auto bounds = chatWidget->sceneRect();
    chatWidget->setSceneRect(bounds.adjusted(0, 0, 0, 3 * chatWidget->viewport()->height()));
    chatWidget->verticalScrollBar()->setValue(chatWidget->verticalScrollBar()->maximum());
    chatWidget->show();
    waitForRender(spy);
    QVERIFY(chatWidget->showsMessage(QStringLiteral("群消息39")));
    for (int i = 0; i < 5; ++i) {
        chatWidget->setTypingNotificationParticipants({{ToxPk(QString(64, QLatin1Char('b'))), QStringLiteral("小明")}});
        chatWidget->setTypingNotificationParticipants({});
        chatLog->addGroupMessage(QStringLiteral("新群消息%1").arg(i));
        waitForRender(spy);
        QVERIFY(chatWidget->showsMessage(QStringLiteral("新群消息%1").arg(i)));
        const auto visible = chatWidget->mapToScene(chatWidget->viewport()->rect()).boundingRect();
        Text* latest = nullptr;
        for (auto* item : static_cast<QGraphicsView*>(chatWidget.get())->scene()->items()) {
            auto* text = dynamic_cast<Text*>(item);
            if (text && text->getText() == QStringLiteral("新群消息%1").arg(i)) latest = text;
        }
        QVERIFY(latest);
        QVERIFY2(visible.bottom() - latest->sceneBoundingRect().bottom() < 100,
                 qPrintable(QStringLiteral("bottom gap=%1 scene=%2 visible=%3")
                    .arg(visible.bottom() - latest->sceneBoundingRect().bottom())
                    .arg(chatWidget->sceneRect().height()).arg(visible.height())));
    }
    const auto sent = chatLog->addOwnPendingMessage();
    waitForRender(spy);
    QVERIFY(chatWidget->showsMessage(QStringLiteral("发送状态测试")));
    chatWidget->resize(600, 350);
    waitForRender(spy);
    chatLog->deliverMessage(sent);
    waitForRender(spy);
    QVERIFY(chatWidget->showsMessage(QStringLiteral("发送状态测试")));
    auto* bar = chatWidget->verticalScrollBar();
    bar->setValue((bar->minimum() + bar->maximum()) / 2);
    waitForRender(spy);
    const int historyPosition = bar->value();
    chatWidget->hide();
    chatWidget->show();
    waitForRender(spy);
    QCOMPARE(bar->value(), historyPosition);
    chatLog->addGroupMessage(QStringLiteral("阅读历史时到达的新消息"));
    waitForRender(spy);
    QCOMPARE(bar->value(), historyPosition);
}

void TestChatWidget::testReturnToLatestPaintsMessages_data()
{
    QTest::addColumn<bool>("group");
    QTest::addColumn<int>("messages");
    QTest::newRow("单聊已加载") << false << 20;
    QTest::newRow("群聊已加载") << true << 20;
    QTest::newRow("单聊历史分页") << false << 180;
    QTest::newRow("群聊历史分页") << true << 180;
}

void TestChatWidget::testReturnToLatestPaintsMessages()
{
    QFETCH(bool, group);
    QFETCH(int, messages);
    chatWidget.reset();
    settings->setChatLayoutStyle(Settings::ChatLayoutStyle::Bubble);
    chatLog = std::make_unique<MockChatLog>(0);
    settings->setChatMaxWindowSize(messages > 20 ? 30 : 3000);
    for (int i = 0; i < messages; ++i) chatLog->addGroupMessage(QStringLiteral("返回最新_%1").arg(i));
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                 *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->setGroupChat(group);
    chatWidget->resize(500, 260); chatWidget->show();
    QSignalSpy rendered(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(rendered);
    const auto latestMessage = QStringLiteral("返回最新_%1").arg(messages - 1);
    auto latestText = [&]() -> Text* {
        for (auto* item : static_cast<QGraphicsView*>(chatWidget.get())->scene()->items()) {
            auto* text = dynamic_cast<Text*>(item);
            if (text && text->getText() == latestMessage) return text;
        }
        return nullptr;
    };
    auto hasPaint = [](Text* text) {
        if (!text) return false;
        QImage image(text->boundingRect().size().toSize(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image); text->paint(&painter, nullptr, nullptr); painter.end();
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y).alpha() != 0) return true;
        return false;
    };
    QVERIFY(hasPaint(latestText()));
    auto* bar = chatWidget->verticalScrollBar();
    for (int round = 0; round < 3; ++round) {
        if (messages > 20) chatWidget->jumpToIdx(ChatLogIdx(0));
        waitForRender(rendered);
        bar->setValue(bar->minimum());
        waitForRender(rendered);
        QVERIFY(!hasPaint(latestText())); // 上翻后离屏文档确实已释放，不能只断言几何位置。
        auto* button = chatWidget->findChild<QPushButton*>(QStringLiteral("chatBackToLatestButton"));
        QVERIFY(button); QVERIFY(button->isVisible());
        button->click();
        waitForRender(rendered);
        QCOMPARE(bar->value(), bar->maximum());
        QVERIFY(chatWidget->showsMessage(latestMessage));
        QVERIFY2(hasPaint(latestText()), "已回到底部，但消息文档尚未恢复，气泡仍无法绘制");
    }
}

void TestChatWidget::testScrollUpPagination()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    const ChatLogIdx previousStart = chatWidget->getRenderedStartIdx();

    // Scroll to top
    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    vScroll->setValue(vScroll->minimum());
    waitForRender(spy);

    // Should have loaded earlier messages
    QVERIFY(chatWidget->getRenderedStartIdx() < previousStart);
    // Position can be minimum if we hit the top
}

void TestChatWidget::testScrollDownPagination()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    // Jump to the beginning
    chatWidget->jumpToIdx(ChatLogIdx(0));
    waitForRender(spy);

    const ChatLogIdx previousEnd = chatWidget->getRenderedEndIdx();

    // Scroll to bottom
    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    vScroll->setValue(vScroll->maximum());
    waitForRender(spy);

    // Should have loaded later messages
    QVERIFY(chatWidget->getRenderedEndIdx() > previousEnd);
}

void TestChatWidget::testJumpToIdx()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    // Jump to far from either end (log has 500 messages)
    chatWidget->jumpToIdx(ChatLogIdx(25));
    waitForRender(spy);

    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    // Should be somewhere in the middle
    QVERIFY(vScroll->value() > vScroll->minimum());
    QVERIFY(vScroll->value() < vScroll->maximum());
}

void TestChatWidget::testRapidScrolling()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    QScrollBar* vScroll = chatWidget->verticalScrollBar();

    for (int i = 0; i < 5; ++i) {
        vScroll->setValue(vScroll->minimum());
        QTest::qWait(20);
        vScroll->setValue(vScroll->maximum());
        QTest::qWait(20);
    }

    waitForRender(spy);
    QVERIFY(vScroll->maximum() > 0);
}

void TestChatWidget::testWindowSizeLimitation()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    // Scroll up many times
    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    for (int i = 0; i < 10; ++i) {
        const ChatLogIdx previousStart = chatWidget->getRenderedStartIdx();
        vScroll->setValue(vScroll->minimum());

        // Only wait if we expect a change
        if (previousStart > ChatLogIdx(0)) {
            waitForRender(spy);
        } else {
            QTest::qWait(100);
        }
    }

    // The number of items in the scene should be limited.
    // Each ChatLine (message) has 3 items in the scene.
    // maxWindowSize is 50, so ~150 items for messages, plus date lines.
    QVERIFY(getRenderedLineCount() < 200);
}

void TestChatWidget::testStickToBottom()
{
    // Use a fresh widget with a small log to avoid pagination interference
    chatLog = std::make_unique<MockChatLog>(20);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    QScrollBar* vScroll = chatWidget->verticalScrollBar();

    // 1. Scroll away from bottom
    vScroll->setValue(vScroll->minimum());
    waitForRender(spy);
    const int posBefore = vScroll->value();

    // 2. Add message, should NOT scroll to bottom
    chatLog->addMessage("Hello");
    waitForRender(spy);
    QVERIFY(vScroll->value() < vScroll->maximum());
    QCOMPARE(vScroll->value(), posBefore);

    // 3. Scroll to bottom
    vScroll->setValue(vScroll->maximum());
    QApplication::processEvents();
    waitForRender(spy);

    // 4. Add message, SHOULD stay at bottom
    chatLog->addMessage("World");
    waitForRender(spy);

    QVERIFY(qAbs(vScroll->value() - vScroll->maximum()) <= 1);
}

void TestChatWidget::testSearch()
{
    // Use a fresh widget for this test to ensure clean state
    chatLog = std::make_unique<MockChatLog>(500);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    // Search for "Message 250"
    ParameterSearch params;
    params.period = PeriodSearch::WithTheFirst;
    chatWidget->startSearch("Message 250", params);
    waitForRender(spy);

    // 分页窗口会改变场景坐标，搜索应验证目标及选区，不能比较不同窗口的滚动值。
    QVERIFY(chatWidget->getRenderedStartIdx() <= ChatLogIdx(250));
    QVERIFY(chatWidget->getRenderedEndIdx() >= ChatLogIdx(250));
    QVERIFY(chatWidget->showsMessage(QStringLiteral("Message 250")));

    // Test failing search
    QSignalSpy failSpy(chatWidget.get(), &ChatWidget::messageNotFoundShow);
    chatWidget->startSearch("Non-existent message", params);
    QVERIFY(failSpy.count() > 0 || failSpy.wait(500));
}

void TestChatWidget::testSelection()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    chatWidget->selectAll();
    const QString selected = chatWidget->getSelectedText();

    // It should contain some messages
    QVERIFY(!selected.isEmpty());
    QVERIFY(selected.contains("Message"));

    chatWidget->clearSelection();
    QVERIFY(chatWidget->getSelectedText().isEmpty());
}

void TestChatWidget::testTypingNotification()
{
    // Initial state: typing notification might not exist yet
    chatWidget->setTypingNotificationVisible(true);
    chatWidget->setTypingNotificationName("User A");

    // Verify it doesn't crash and that the widget is still responsive.
    chatWidget->setTypingNotificationVisible(false);
    QVERIFY(true);
}

void TestChatWidget::testTypingTransitionWithIncomingMessage()
{
    QSignalSpy rendered(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(rendered);
    chatWidget->scrollToBottom();
    chatWidget->setTypingNotificationVisible(true);
    QTest::qWait(45);
    chatLog->addMessage(QStringLiteral("输入期间到达的消息"));
    chatWidget->setTypingNotificationVisible(false);
    QTRY_VERIFY(chatWidget->showsMessage(QStringLiteral("输入期间到达的消息")));
    QTest::qWait(250);
    QCOMPARE(chatWidget->verticalScrollBar()->value(), chatWidget->verticalScrollBar()->maximum());
    chatWidget->setTypingNotificationVisible(true);
    QTest::qWait(45);
    chatWidget->setTypingNotificationVisible(false);
    QTest::qWait(45);
    chatWidget->setTypingNotificationVisible(true);
    QTest::qWait(250);
    QVERIFY(chatWidget->showsMessage(QStringLiteral("输入期间到达的消息")));
    QCOMPARE(chatWidget->verticalScrollBar()->value(), chatWidget->verticalScrollBar()->maximum());
}

void TestChatWidget::testJumpToDate()
{
    // Use a fresh widget for this test
    chatLog = std::make_unique<MockChatLog>(500);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    // Jump to 2020-01-26 (around message 250)
    const QDate targetDate(2020, 1, 26);
    chatWidget->jumpToDate(targetDate);
    waitForRender(spy);

    // 检查目标消息实际出现在视口内，分页前后的滚动值不在同一坐标范围。
    QVERIFY(chatWidget->showsMessage(QStringLiteral("Message 250")));
}

void TestChatWidget::testRecallClosesGap()
{
    auto* scene=static_cast<QGraphicsView*>(chatWidget.get())->scene();
    const auto findText=[scene](const QString& content)->Text* {
        for(auto* item:scene->items())
            if(auto* text=dynamic_cast<Text*>(item);text && text->getText()==content) return text;
        return nullptr;
    };
    auto* target=findText("Message 498");
    auto* next=findText("Message 499");
    QVERIFY(target && next);
    const qreal before=next->sceneBoundingRect().top();
    const qreal height=chatWidget->sceneRect().height();
    chatLog->removeMessage(ChatLogIdx(498));
    QTest::qWait(60);
    QVERIFY(!findText("Message 498"));
    next=findText("Message 499");QVERIFY(next);
    QVERIFY(next->sceneBoundingRect().top()<before-10);
    QVERIFY(chatWidget->sceneRect().height()<height-10);
    chatLog->removeMessage(ChatLogIdx(499));
    QTest::qWait(60);
    QVERIFY(!findText("Message 499"));
}

void TestChatWidget::testClear()
{
    const QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    QVERIFY(!chatWidget->isEmpty());
    chatWidget->clear();

    QVERIFY(chatWidget->isEmpty());
}

void TestChatWidget::testSystemMessage()
{
    // Use a fresh widget with a small log
    chatLog = std::make_unique<MockChatLog>(20);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    SystemMessage sysMsg;
    sysMsg.messageType = SystemMessageType::peerNameChanged;
    sysMsg.timestamp = QDateTime::currentDateTime();
    sysMsg.args[0] = "User A";
    sysMsg.args[1] = "User B";

    chatLog->addSystemMessage(sysMsg);
    waitForRender(spy);

    // Should be visible at the bottom
    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    QVERIFY(qAbs(vScroll->value() - vScroll->maximum()) <= 1);
}

void TestChatWidget::testScrollStress()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    // Add many messages to the existing log to stress virtualization
    for (int i = 0; i < 1000; ++i) {
        chatLog->addMessage(QString("Stress Message %1").arg(i));
    }
    waitForRender(spy);

    QScrollBar* vScroll = chatWidget->verticalScrollBar();

    auto scrollAndWait = [&](int value) {
        if (vScroll->value() == value)
            return;
        spy.clear();
        vScroll->setValue(value);
        waitForRender(spy);
    };

    // 1. Scroll up
    scrollAndWait(vScroll->minimum());
    QVERIFY(!chatWidget->isEmpty());

    // 2. Rapidly scroll down by chunks
    for (int i = 0; i < 5; ++i) {
        const int max = vScroll->maximum();
        scrollAndWait(max);

        QVERIFY(!chatWidget->isEmpty());
    }

    // 3. Jump to the middle and trigger pagination
    chatWidget->jumpToIdx(ChatLogIdx(500));
    waitForRender(spy);

    scrollAndWait(vScroll->maximum());
    scrollAndWait(vScroll->minimum());

    QVERIFY(!chatWidget->isEmpty());
}

void TestChatWidget::testResizeAndInterrupt()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    // 1. Start a heavy render by jumping to a new location
    chatWidget->jumpToIdx(ChatLogIdx(500));

    // 2. Immediately resize while the worker is likely running
    chatWidget->resize(600, 400);
    chatWidget->resize(200, 600);

    // 3. Immediately clear while worker is running
    chatWidget->clear();

    waitForRender(spy);

    QVERIFY(chatWidget->isEmpty());
    QCOMPARE(chatWidget->verticalScrollBar()->maximum(), 0);

    // 4. Re-populate and ensure it still works
    chatWidget->jumpToIdx(ChatLogIdx(0));
    waitForRender(spy);
    QApplication::processEvents();

    QVERIFY(!chatWidget->isEmpty());
    // The scrollbar should be back to AsNeeded policy (not AlwaysOff)
    QVERIFY(chatWidget->verticalScrollBarPolicy() == Qt::ScrollBarAsNeeded);
}

void TestChatWidget::testClearPreservesFileTransfers()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);

    // Add a normal message
    chatLog->addMessage("Normal message");
    waitForRender(spy);

    // Add a "file transfer" message
    chatLog->addMessage("File transfer message");
    waitForRender(spy);

    // Set the mock state: the second message is an "active transfer"
    chatWidget->mockActiveTransfer = true;

    QVERIFY(!chatWidget->isEmpty());

    chatWidget->clear();
    waitForRender(spy);

    // It should NOT be empty because we mocked an active transfer
    QVERIFY(!chatWidget->isEmpty());

    // Reset mock state and clear again
    chatWidget->mockActiveTransfer = false;
    chatWidget->clear();
    waitForRender(spy);

    // Now it should be empty
    QVERIFY(chatWidget->isEmpty());
}

void TestChatWidget::testHideWithManyUnindexedLinesDoesNotClearChat()
{
    chatLog = std::make_unique<MockChatLog>(100, 1);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);

    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    for (int i = 0; i < 6; ++i) {
        vScroll->setValue(vScroll->minimum());
        waitForRender(spy);
    }

    chatWidget->hide();
    waitForRender(spy);

    QVERIFY(!chatWidget->isEmpty());
}

/* ==========================================================================
 * 分页加载测试（Signal 式按需加载历史）
 *
 * 覆盖 ChatWidget 的四条分页路径：
 *   1. 向上滚动到顶 -> 装回更早一批
 *   2. 窗口超上限 -> 回收旧消息并移除对应渲染行
 *   3. 不支持分页的日志 -> 完全不触发（退化为全量渲染）
 *   4. 已到最开头 -> 不再无限加载
 * ========================================================================== */

/**
 * @brief 向上滚动到接近顶部时应触发加载更早一批历史
 */
void TestChatWidget::testPagingLoadsOlderOnScrollUp()
{
    auto* log = new MockChatLog(100, 1);
    /* 假装数据库里还有 300 条更早的历史没载入 */
    log->setRemainingHistory(300);
    chatLog = std::unique_ptr<MockChatLog>(log);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                   *smileyPack, *settings, *style, *messageBoxManager);

    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    /* 初始窗口起点：MockChatLog 用 idxBase 表达"更早还有多少条没载入" */
    const ChatLogIdx firstBefore = chatLog->getFirstIdx();
    QVERIFY2(firstBefore.get() > 0, "起点应为 300（模拟有更早历史）");

    /* 反复滚到顶并留出事件循环，触发分页加载 */
    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    for (int i = 0; i < 5; ++i) {
        vScroll->setValue(vScroll->minimum());
        waitForRender(spy);
        QTest::qWait(10);
    }

    QVERIFY2(chatLog->loadOlderCallCount() > 0, "向上滚动应触发 loadOlderMessages");
    QVERIFY2(chatLog->getFirstIdx().get() < firstBefore.get(),
             "装回历史后窗口起点应前移（更早的消息进入内存）");
    QVERIFY2(!chatWidget->isEmpty(), "加载后聊天区不应为空");
}

/**
 * @brief 窗口超过上限时应回收最旧消息，并移除对应渲染行
 */
/**
 * @brief 窗口超过上限时应回收最旧消息，并移除对应渲染行
 *
 * @note 走真实入口：把窗口撑大靠 PagedHistoryLoader 自己判断，
 * 而 ChatWidget 的加载入口（maybeLoadOlderHistory）在渲染/排版期间会推迟请求。
 * 所以这里先把数据窗口撑到上限之上，再让 ChatWidget 走一次渲染完成回调，
 * 由 onRenderFinished 里补触发的 pendingLoadOlder_ 驱动 loader.onLoaded()
 * -> enforceWindowLimit() -> evictBefore()。
 *
 * 另注：init() 把 chatMaxWindowSize 设成 50，渲染窗口只有 50 行，
 * 所以"向上滚"的距顶触发在这个环境里不可靠（场景高度太小），
 * 这里改为直接构造超限的窗口状态。
 */
void TestChatWidget::testPagingEvictsWhenWindowExceedsLimit()
{
    auto* log = new MockChatLog(120, 1);
    log->setRemainingHistory(8000);
    chatLog = std::unique_ptr<MockChatLog>(log);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                   *smileyPack, *settings, *style, *messageBoxManager);

    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    /* 把窗口撑到上限之上。
     * 上限已从 500 放宽到 3000（根治消息区反复闪跳，见 PagedHistoryLoader::Config 注释），
     * 所以这里也要相应多加载：120 + 100*30 = 3120 > 3000。
     * 原来只加载 6 页共 720 条，在新上限下根本不越线，回收不会触发。 */
    for (int i = 0; i < 30; ++i) {
        log->loadOlderMessages(100);
    }

    /* 分页维护只在「渲染队列排空」后执行（这是防止黑屏的正确约束）。
     * 所以反复请求，只要有一轮落在静止点上，回收就该发生。 */
    for (int i = 0; i < 20; ++i) {
        if (chatWidget->pagingBridge() != nullptr) {
            chatWidget->pagingBridge()->requestMaintenance();
        }
        QTest::qWait(25);
        if (chatLog->evictedTotal() > 0) {
            break;
        }
        /* 每轮之间把视口拉一下，促使排空后触发新一轮渲染收尾 */
        chatWidget->scrollToBottom();
        waitForRender(spy);
    }

    QVERIFY2(chatLog->evictedTotal() > 0, "窗口超过上限后应发生回收(evictBefore)");
    QVERIFY2(!chatWidget->isEmpty(), "回收后聊天区不应为空");
}

/**
 * @brief 不支持分页的日志不应触发任何加载/回收
 *
 * 用一个明确声明 supportsPagedHistory()==false 的桩，验证 ChatWidget
 * 走的是旧的全量渲染路径 —— 这条分支以前靠 dynamic_cast 探测，
 * 现在改为能力查询，必须保证"不支持"时确实什么都不做。
 */
void TestChatWidget::testPagingDisabledWithoutSupport()
{
    /* 临时把能力关掉：MockChatLog 的 supportsPagedHistory 固定返回 true，
     * 这里用局部子类覆盖为 false 来构造"不支持"的会话。 */
    class NoPagingLog : public MockChatLog
    {
    public:
        using MockChatLog::MockChatLog;
        bool supportsPagedHistory() const override { return false; }
    };

    auto* log = new NoPagingLog(100, 1);
    chatLog = std::unique_ptr<MockChatLog>(log);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                   *smileyPack, *settings, *style, *messageBoxManager);

    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    for (int i = 0; i < 5; ++i) {
        vScroll->setValue(vScroll->minimum());
        waitForRender(spy);
        QTest::qWait(10);
    }

    QVERIFY2(chatLog->loadOlderCallCount() == 0, "不支持分页时不应调用 loadOlderMessages");
    QVERIFY2(chatLog->evictedTotal() == 0, "不支持分页时不应回收消息");
    QVERIFY2(!chatWidget->isEmpty(), "全量渲染路径下聊天区仍应正常");
}

/**
 * @brief 已到最开头时不应无限加载
 *
 * remainingHistory 为 0 表示数据库里没有更早的历史了，此时反复滚到顶
 * 也不应再触发加载（否则会造成无意义的重排与滚动条抖动）。
 */
void TestChatWidget::testPagingAtOldestDoesNotLoadForever()
{
    auto* log = new MockChatLog(100, 1);
    log->setRemainingHistory(0); // 没有更早的历史
    chatLog = std::unique_ptr<MockChatLog>(log);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                   *smileyPack, *settings, *style, *messageBoxManager);

    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    const ChatLogIdx firstIdx = chatLog->getFirstIdx();

    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    for (int i = 0; i < 5; ++i) {
        vScroll->setValue(vScroll->minimum());
        waitForRender(spy);
        QTest::qWait(10);
    }

    QVERIFY2(chatLog->loadOlderCallCount() == 0, "已在最开头(窗口起点=0)不应触发加载");
    QVERIFY2(chatLog->getFirstIdx().get() == firstIdx.get(), "窗口起点不应变化");
}

/* ==========================================================================
 * 追加消息稳定性（用户诉求：发/收一条消息，只让新消息稳稳推上来）
 *
 * 观测口径：把"场景里已存在的图元指针"当作身份。追加一条消息后，
 * 原有图元必须原样存活（否则就是重建 = 用户看到的忽闪/整块重刷）。
 * ========================================================================== */
void TestChatWidget::testAppendKeepsExistingLines()
{
    /* 单日 12 条：只有一条日期行，排除跨日/分页干扰 */
    chatLog = std::make_unique<MockChatLog>(12, 12);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    auto* view = static_cast<QGraphicsView*>(chatWidget.get());
    const QList<QGraphicsItem*> before = view->scene()->items();
    QSet<QGraphicsItem*> beforeSet;
    for (auto* it : before) {
        beforeSet.insert(it);
    }

    QScrollBar* vScroll = chatWidget->verticalScrollBar();
    const int maxBefore = vScroll->maximum();
    const int valBefore = vScroll->value();

    chatLog->addMessage("NEW MESSAGE");
    waitForRender(spy);

    const QList<QGraphicsItem*> after = view->scene()->items();
    int survived = 0;
    for (auto* it : after) {
        if (beforeSet.contains(it)) {
            ++survived;
        }
    }

    qInfo() << "[追加稳定性] 原有图元" << beforeSet.size() << "条, 追加后仍存活" << survived
            << "条, 场景图元总数" << after.size() << "条; value" << valBefore << "->"
            << vScroll->value() << "max" << maxBefore << "->" << vScroll->maximum();

    QVERIFY2(survived == beforeSet.size(),
             qPrintable(QString("追加一条消息重建了已有消息区: 原有 %1 条图元只剩 %2 条存活")
                            .arg(beforeSet.size())
                            .arg(survived)));
    /* 应贴底，且只新增内容，不来回跳 */
    QVERIFY2(vScroll->value() >= vScroll->maximum() - 1, "收到新消息后应稳定贴在底部");
    QVERIFY2(vScroll->maximum() >= maxBefore, "追加后内容高度不应变小（会表现为跳屏）");
}

/* ==========================================================================
 * 窗口扩尾稳定性（现场根因复现）
 *
 * 现场：分页窗口开头是一条不可渲染的占位条目（idx 0 没有对应的行），
 * 所以「已渲染窗口」从 1 开始，而会话首下标是 0。
 * 来新消息时，界面先"滚到底"，要求把渲染窗口扩到最新 —— 两条窗口
 * 一个从 0 起、一个从 1 起，尾部又差着没渲染的新消息。
 * 旧逻辑两支"局部更新"都不满足，只能整段删掉重画 → 每条消息都忽闪。
 *
 * 判定标准：已有图元必须全部存活，且新消息确实显示出来。
 * ========================================================================== */
void TestChatWidget::testWindowExpandKeepsExistingLines()
{
    chatLog = std::make_unique<MockChatLog>(12, 12);
    chatLog->setUnloadedBefore(1); // 头部第 0 条不可渲染，模拟分页窗口空洞
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    auto* view = static_cast<QGraphicsView*>(chatWidget.get());
    const QList<QGraphicsItem*> before = view->scene()->items();
    QSet<QGraphicsItem*> beforeSet;
    for (auto* it : before) {
        beforeSet.insert(it);
    }
    const int linesBefore = getRenderedLineCount();

    // 先写进会话、再滚到底：与现场日志一致（滚到底发生在该条渲染之前）
    chatLog->addMessageSilently("NEW MESSAGE");
    chatWidget->scrollToBottom();
    waitForRender(spy);

    const QList<QGraphicsItem*> after = view->scene()->items();
    int survived = 0;
    for (auto* it : after) {
        if (beforeSet.contains(it)) {
            ++survived;
        }
    }
    const int linesAfter = getRenderedLineCount();

    qInfo() << "[窗口扩尾稳定性] 原有图元" << beforeSet.size() << "条, 存活" << survived
            << "条; 行数" << linesBefore << "->" << linesAfter;

    QVERIFY2(survived == beforeSet.size(), "扩尾渲染不应重建已有消息行（重建即用户看到的忽闪）");
    QVERIFY2(linesAfter > linesBefore, "新消息应被正确渲染出来");
}

/* ==========================================================================
 * 连续收消息时，屏幕里的老消息必须"原地不动"
 *
 * 用长历史（300 条）逼出滑动窗口：每收一条，窗口都会向前挪一条、头部回收一条。
 * 判定标准取屏幕下半部分的行（下半屏不会被正常回收）：
 *   - 对象必须是同一个（被重建就会换成新对象）；
 *   - 坐标必须一模一样（被重新排版就会挪位）。
 * 这两条同时成立，用户看到的才是"新消息从底部稳稳推上来"。
 * ========================================================================== */
void TestChatWidget::testRepeatedAppendKeepsVisibleLinesStill()
{
    chatLog = std::make_unique<MockChatLog>(300, 10);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                  *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->show();
    chatWidget->resize(400, 300);

    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);

    auto* view = static_cast<QGraphicsView*>(chatWidget.get());
    for (int round = 0; round < 5; ++round) {
        QRectF visible = view->mapToScene(view->viewport()->rect()).boundingRect();
        visible.setTop(visible.center().y()); // 只看下半屏，避开正常回收的顶部行

        QMap<QGraphicsItem*, QPointF> anchors;
        for (auto* it : view->scene()->items(visible)) {
            anchors.insert(it, it->scenePos());
        }
        QVERIFY2(!anchors.isEmpty(), "下半屏应有可见消息行，测试前提不成立");

        chatLog->addMessage(QString("STABLE %1").arg(round));
        waitForRender(spy);

        int lost = 0;
        int moved = 0;
        QSet<qreal> deltas;
        for (auto it = anchors.constBegin(); it != anchors.constEnd(); ++it) {
            if (it.key()->scene() != view->scene()) {
                ++lost;
                continue;
            }
            const qreal dy = it.key()->scenePos().y() - it.value().y();
            if (!qFuzzyIsNull(dy)) {
                ++moved;
                deltas.insert(std::round(dy * 10.0) / 10.0);
            }
        }

        qInfo() << "[连续收消息]" << (round + 1) << "轮: 锚点" << anchors.size()
                << "个, 丢失" << lost << "个, 位移" << moved << "个, 位移量"
                << QList<qreal>(deltas.begin(), deltas.end()) << "滚动值"
                << chatWidget->verticalScrollBar()->value() << "/"
                << chatWidget->verticalScrollBar()->maximum();

        QVERIFY2(lost == 0, "已有消息行被重建了（用户会看到忽闪）");
        QVERIFY2(deltas.size() <= 1,
                 "已有消息行发生了不等距位移（用户会看到跳屏/错位）");
        QVERIFY2(chatWidget->verticalScrollBar()->value()
                     >= chatWidget->verticalScrollBar()->maximum() - 1,
                 "收消息后应稳定贴在底部");
    }
}

void TestChatWidget::testUnchangedUpdateDoesNotRepaintViewport()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    QTest::qWait(80);
    ViewportPaintObserver observer;
    chatWidget->viewport()->installEventFilter(&observer);
    const QRectF sceneBefore = chatWidget->sceneRect();
    const int valueBefore = chatWidget->verticalScrollBar()->value();
    for (int i = 0; i < 5; ++i) {
        chatLog->notifyUpdated(chatLog->getNextIdx() - 1);
        waitForRender(spy);
    }
    QTest::qWait(50);
    QCOMPARE(observer.fullPaints, 0);
    QCOMPARE(chatWidget->sceneRect(), sceneBefore);
    QCOMPARE(chatWidget->verticalScrollBar()->value(), valueBefore);
}

void TestChatWidget::testDeliveryDoesNotPullHistoryToBottom()
{
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    const ChatLogIdx sent = chatLog->addOwnPendingMessage();
    waitForRender(spy);
    auto* bar = chatWidget->verticalScrollBar();
    QVERIFY(bar->maximum() > 200);
    bar->setValue((bar->minimum() + bar->maximum()) / 2);
    waitForRender(spy);
    const int valueBefore = bar->value();
    const QRectF sceneBefore = chatWidget->sceneRect();
    chatLog->deliverMessage(sent);
    waitForRender(spy);
    QCOMPARE(bar->value(), valueBefore);
    QCOMPARE(chatWidget->sceneRect(), sceneBefore);
}

void TestChatWidget::testThousandsOfMessagesRemainStable()
{
    chatWidget.reset();
    settings->setChatMaxWindowSize(3000);
    chatLog = std::make_unique<MockChatLog>(2000, 100);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                 *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->resize(600, 450);
    chatWidget->show();
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);
    QTRY_VERIFY(!chatWidget->hasPendingRender() && !chatWidget->workerTimerBusy());
    auto* view = static_cast<QGraphicsView*>(chatWidget.get());

    for (int round = 0; round < 5; ++round) {
        const auto before = view->scene()->items();
        QMap<QGraphicsItem*, QPointF> positions;
        for (auto* item : before) {
            // 隐藏的“正在输入”提示应随底部移动，不属于已有消息行。
            if (item->isVisible())
                positions.insert(item, item->scenePos());
        }
        chatLog->addMessage(QStringLiteral("新消息 %1").arg(round));
        waitForRender(spy);
        const auto after = view->scene()->items();
        // 先验证指针仍在场景中，再解引用，不能把已删除图元拿来当测试锚点。
        for (auto it = positions.cbegin(); it != positions.cend(); ++it) {
            QVERIFY2(after.contains(it.key()), "追加消息不能重建已有历史图元");
            QCOMPARE(it.key()->scenePos(), it.value());
        }
        const auto* bar = chatWidget->verticalScrollBar();
        QVERIFY(bar->value() >= bar->maximum() - 1);
    }
}

void TestChatWidget::testFileProgressKeepsHistoryPosition()
{
    // 创建隔离的通信核心，仅供真实文件卡片引用，不启动联网、不读用户账号。
    MockSettings coreSettings;
    MockBootstrapListGenerator nodes;
    auto [core, error] = Core::makeToxCore({}, coreSettings, nodes);
    QVERIFY(core != nullptr);
    QCOMPARE(error, Core::ToxCoreErrors::OK);
    settings->setChatMaxWindowSize(3000);
    MockChatLog log(2000, 100);
    MockChatWidget widget(log, *idHandler, core->getCoreFile(), *documentCache,
                          *smileyPack, *settings, *style, *messageBoxManager);
    widget.resize(600, 450);
    widget.show();
    QSignalSpy spy(&widget, &ChatWidget::renderFinished);
    waitForRender(spy);
    QTRY_VERIFY(!widget.hasPendingRender() && !widget.workerTimerBusy());
    log.addFileTransfer();
    waitForRender(spy);
    const ChatLogIdx fileIdx = log.getNextIdx() - 1;
    QTest::qWait(550);
    auto* bar = widget.verticalScrollBar();
    QVERIFY(bar->maximum() > 200);
    bar->setValue((bar->minimum() + bar->maximum()) / 2);
    const int valueBefore = bar->value();
    const QRectF sceneBefore = widget.sceneRect();
    for (uint64_t step = 1; step <= 5; ++step) {
        log.advanceFile(fileIdx, step * 10000);
        waitForRender(spy);
        QCOMPARE(bar->value(), valueBefore);
        QCOMPARE(widget.sceneRect(), sceneBefore);
    }
}

void TestChatWidget::testMouseDragAcrossMessages_data()
{
    QTest::addColumn<bool>("bubble");
    QTest::newRow("plain") << false;
    QTest::newRow("bubble") << true;
}

void TestChatWidget::testMouseDragAcrossMessages()
{
    QFETCH(bool, bubble);
    chatWidget->clear();
    QList<SelectionTestText*> texts;
    std::map<ChatLogIdx, ChatLine::Ptr> lines;
    for (const QString& value : {QStringLiteral("abcDEF"), QStringLiteral("middle"), QStringLiteral("GHIjkl")}) {
        const auto idx = chatLog->addMessageSilently(value);
        auto* text = new SelectionTestText(*documentCache, *settings, *style,
                                          value, QFont(), false, value);
        if (bubble)
            text->setBubbleColor(Text::BubbleColor::Incoming);
        texts.append(text);
        lines.emplace(idx, std::make_shared<SelectionTestLine>(text));
    }
    chatWidget->insertChatlines(lines);
    chatWidget->onRenderFinished();
    auto point = [&](int row, int cursor) { return chatWidget->mapFromScene(texts[row]->cursorPoint(cursor)); };
    const QPoint from = point(0, 3), to = point(2, 3);
    auto move = [&](QPoint position) {
        QMouseEvent event(QEvent::MouseMove, position, chatWidget->viewport()->mapToGlobal(position),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(chatWidget->viewport(), &event);
    };
    QTest::mousePress(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    move(to);
    QCOMPARE(chatWidget->getSelectedText(), QStringLiteral("Sender：DEF\nSender：middle\nSender：GHI"));
    // 同一次拖动回到起点行时必须去掉旧的跨行选区。
    move(point(0, 6));
    QCOMPARE(chatWidget->getSelectedText(), QStringLiteral("DEF"));
    move(to);
    QTest::mouseRelease(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    chatWidget->activateWindow();
    chatWidget->setFocus();
    QTest::keyClick(chatWidget.get(), Qt::Key_C, Qt::ControlModifier);
    const QString copiedSelection = QStringLiteral("【日期】%1\nSender：DEF\nSender：middle\nSender：GHI")
        .arg(chatLog->at(lines.begin()->first).getTimestamp().date().toString(QStringLiteral("yyyy-MM-dd")));
    QCOMPARE(QApplication::clipboard()->text(), copiedSelection);
    // 反向快速跨行拖动也使用最初按下的位置作为锚点。
    QTest::mousePress(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    move(from);
    QTest::mouseRelease(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    QCOMPARE(chatWidget->getSelectedText(), QStringLiteral("Sender：DEF\nSender：middle\nSender：GHI"));
    // 右键按下保留当前文字选区，供菜单复制使用。
    QTest::mousePress(chatWidget->viewport(), Qt::RightButton, Qt::NoModifier, from);
    QCOMPARE(chatWidget->messageTextForCopy(lines.begin()->first), copiedSelection);
    QTest::mouseRelease(chatWidget->viewport(), Qt::RightButton, Qt::NoModifier, from);
    chatWidget->setSelectingMessages(true);
    QVERIFY(chatWidget->getSelectedText().isEmpty());
    QTest::mouseClick(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, point(0, 2));
    QVERIFY(chatWidget->isSelectingMessages());
    QCOMPARE(chatWidget->selectedMessages().size(), 1);
    QCOMPARE(chatWidget->messageTextForCopy(lines.begin()->first), QStringLiteral("abcDEF"));
    QTest::mouseClick(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, point(0, 2));
    QVERIFY(chatWidget->selectedMessages().isEmpty());
    chatWidget->setSelectingMessages(false);
    // 从正文左侧空白处框选，也能选中经过的消息正文。
    const QPoint blank(0, from.y());
    QTest::mousePress(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, blank);
    move(to);
    QTest::mouseRelease(chatWidget->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QCOMPARE(chatWidget->getSelectedText(), QStringLiteral("Sender：abcDEF\nSender：middle\nSender：GHIjkl"));
}

void TestChatWidget::testBubbleMetadataDoesNotOverlapAfterScaling()
{
    const int previous = Style::getUiScale();
    for (int level : {1, 3, 6, 1}) {
        style->setUiScale(level);
        for (int width : {180, 300, 600}) {
            for (const auto& value : {QStringLiteral("你好"), QStringLiteral("测试文字换行之后不能覆盖时间").repeated(6),
                                     QStringLiteral("第一段<br/>第二段内容比较长，需要检查最后一行").repeated(3),
                                     QStringLiteral("<span style=\"font-size:100px\">大字</span>")}) {
                SelectionTestText text(*documentCache, *settings, *style, value, settings->getChatMessageFont(), false);
                text.visibilityChanged(true);
                text.setBubbleColor(Text::BubbleColor::Outgoing);
                text.setTimeText(QStringLiteral("23:59"));
                text.setDeliveryStatus(Text::DeliveryStatus::Read);
                text.setWidth(width);
                auto* document = text.formattedDocument();
                const auto* layout = document->lastBlock().layout();
                QVERIFY(layout && layout->lineCount());
                const auto line = layout->lineAt(layout->lineCount() - 1);
                const auto metadata = text.metadataBox();
                QVERIFY2(metadata.top() >= document->size().height()
                         || line.x() + line.naturalTextWidth() < metadata.left(), qPrintable(value));
                QVERIFY(metadata.right() <= text.boundingRect().width() - 16 + .5);
            }
        }
    }
    style->setUiScale(previous);
}

void TestChatWidget::testBubbleBodyUsesReadableMediumWeight()
{
    QFont font;
    font.setPixelSize(16);
    font.setWeight(QFont::Normal);
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        style->setThemeColor(theme, 0);
        style->setBubbleTextColorOverride(Qt::red, Qt::blue);
        for (auto direction : {Text::BubbleColor::Incoming, Text::BubbleColor::Outgoing}) {
            SelectionTestText text(*documentCache, *settings, *style,
                QStringLiteral("正文 <b>粗体</b> <a href=\"https://example.com\">链接</a>"), font, false);
            text.setWidth(500);
            text.setBubbleColor(direction);
            auto* document = text.formattedDocument();
            const bool outgoing=direction==Text::BubbleColor::Outgoing;
            const QColor background=style->getColor(outgoing?Style::ColorPalette::ChatBubbleOutgoing:Style::ColorPalette::ChatBubbleIncoming);
            const QColor expected=Style::readableTextColor(background,style->getColor(outgoing?Style::ColorPalette::ChatBubbleOutgoingText:Style::ColorPalette::ChatBubbleIncomingText));
            QVERIFY(Style::contrastRatio(background,expected)>=4.5);
            QCOMPARE(document->defaultFont().pixelSize(), 16);
            QCOMPARE(document->defaultFont().weight(), QFont::Medium);
            for (const auto& word : {QStringLiteral("正文"), QStringLiteral("粗体"), QStringLiteral("链接")}) {
                const auto cursor = document->find(word);
                QVERIFY(!cursor.isNull());
                QCOMPARE(cursor.charFormat().foreground().color(), expected);
            }
            QCOMPARE(document->find(QStringLiteral("正文")).charFormat().fontWeight(), int(QFont::Medium));
            QVERIFY(document->find(QStringLiteral("粗体")).charFormat().fontWeight() >= QFont::Bold);
            QVERIFY(document->find(QStringLiteral("链接")).charFormat().isAnchor());
            text.setForceColor(Qt::red);
            QCOMPARE(document->find(QStringLiteral("正文")).charFormat().foreground().color(), QColor(Qt::red));
            text.setForceColor(QColor());
            text.reloadTheme();
            QCOMPARE(document->find(QStringLiteral("正文")).charFormat().foreground().color(), expected);
            QFont larger = font;
            larger.setPixelSize(24);
            text.fontChanged(larger);
            text.setWidth(500); // 与消息区缩放后的重新排版流程一致。
            QCOMPARE(document->defaultFont().pixelSize(), 24);
            QCOMPARE(document->defaultFont().weight(), QFont::Medium);
        }
        SelectionTestText plain(*documentCache, *settings, *style, QStringLiteral("普通文字"), font, false);
        QCOMPARE(plain.formattedDocument()->defaultFont().weight(), QFont::Normal);
    }
}

void TestChatWidget::testLongBubbleUsesFullTextWidth()
{
    const int previous=Style::getUiScale();
    for(int level:{1,3,6}) {
        style->setUiScale(level);
        for(auto direction:{Text::BubbleColor::Incoming,Text::BubbleColor::Outgoing})
            for(int width:{180,300,600})
                for(const auto& body:{QStringLiteral("长文本需要用满正文宽度，不应该留出一整列空白。").repeated(5),
                                      QStringLiteral("English words wrap naturally without a permanently empty timestamp column. ").repeated(5),
                                      QStringLiteral("第一段内容<br/>第二段长内容需要显示完整").repeated(10)}) {
                    SelectionTestText text(*documentCache,*settings,*style,body,settings->getChatMessageFont(),false);
                    text.setBubbleColor(direction);text.setTimeText(QStringLiteral("23:59"));
                    text.setDeliveryStatus(Text::DeliveryStatus::Read);text.setWidth(width);
                    auto* document=text.formattedDocument();
                    QVERIFY2(qAbs(document->textWidth()-(text.boundingRect().width()-16))<1,qPrintable(QString("level=%1 width=%2 doc=%3 bubble=%4 body=%5").arg(level).arg(width).arg(document->textWidth()).arg(text.boundingRect().width()).arg(body.left(50))));
                }
    }
    style->setUiScale(previous);
}

void TestChatWidget::testLongBubbleFooterKeepsTimeSeparate()
{
    const int previous=Style::getUiScale();
    for(int level:{1,3,6}) {
        style->setUiScale(level);
        for(int width:{180,600}) {
            SelectionTestText text(*documentCache,*settings,*style,QStringLiteral("长文测试段落<br/>").repeated(30),settings->getChatMessageFont(),false);
            text.setBubbleColor(Text::BubbleColor::Outgoing);text.setTimeText(QStringLiteral("23:59"));
            text.setDeliveryStatus(Text::DeliveryStatus::Read);text.setWidth(width);text.visibilityChanged(true);
            for(int toggle=0;toggle<3;++toggle) {
                const auto footer=text.footerBox(),metadata=text.metadataBox();
                QVERIFY(!footer.isEmpty());QVERIFY(!footer.intersects(metadata));
                QVERIFY(metadata.bottom()<=text.boundingRect().height()-8+.5);
                QImage image(text.boundingRect().size().toSize(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
                QPainter painter(&image);text.paint(&painter,nullptr,nullptr);painter.end();
                QGraphicsSceneMouseEvent release(QEvent::GraphicsSceneMouseRelease);
                release.setButton(Qt::LeftButton);release.setScenePos(text.mapToScene(footer.center()+QPointF(8,4)));
                text.mouseReleaseEvent(&release);
            }
        }
    }
    style->setUiScale(previous);
}

void TestChatWidget::testBubbleReadabilityFollowsActualBackground()
{
    QCOMPARE(Style::contrastRatio(Qt::white,Qt::black),qreal(21));
    for(int theme=0;theme<Style::getThemeColorNames().size();++theme) {
        if(!Style::isThemeColorAvailable(theme))continue;
        style->setThemeColor(theme,0);
        for(const QColor& background:{QColor("#ffffff"),QColor("#111827"),QColor("#808080"),QColor("#e7c6ee"),QColor("#a7d9dd"),QColor("#14ac60")}) {
            style->setBubbleColorOverride(background,background);
            style->setBubbleTextColorOverride(Qt::white,Qt::white);
            for(auto direction:{Text::BubbleColor::Incoming,Text::BubbleColor::Outgoing}) {
                SelectionTestText text(*documentCache,*settings,*style,QStringLiteral("正文 <a href=\"https://example.com\">链接</a>"),settings->getChatMessageFont(),false);
                text.setBubbleColor(direction);text.setWidth(400);
                auto* doc=text.formattedDocument();
                for(const auto& word:{QStringLiteral("正文"),QStringLiteral("链接")})
                    QVERIFY(Style::contrastRatio(background,doc->find(word).charFormat().foreground().color())>=4.5);
                style->setBubbleColorOverride(QColor("#111827"),QColor("#111827"));
                text.reloadTheme();
                QVERIFY(Style::contrastRatio(QColor("#111827"),doc->find(QStringLiteral("正文")).charFormat().foreground().color())>=4.5);
                style->setBubbleColorOverride(background,background);
            }
            const auto card=style->replyCardBackground(background);
            QVERIFY(Style::contrastRatio(card,Style::replyCardTextColor(card))>=4.5);
            QVERIFY(Style::contrastRatio(card,Style::replyCardAuthorColor(card,Qt::gray))>=4.5);
        }
    }
    style->setBubbleColorOverride(QColor(),QColor());style->setBubbleTextColorOverride(QColor(),QColor());
}


void TestChatWidget::testCopiedMessagesKeepSpeakers(){
    auto* first=new SelectionTestText(*documentCache,*settings,*style,QStringLiteral("第一句话"),QFont());
    auto* second=new SelectionTestText(*documentCache,*settings,*style,QStringLiteral("第二句话"),QFont());
    const auto one=chatLog->addMessageSilently(QStringLiteral("第一句话"),QStringLiteral("甲"));
    const auto two=chatLog->addMessageSilently(QStringLiteral("第二句话"),QStringLiteral("乙"));
    auto rowOne=ChatMessage::createChatMessage(QStringLiteral("甲"),QStringLiteral("第一句话"),ChatMessage::NORMAL,
        false,MessageState::complete,QDateTime::currentDateTime(),*documentCache,*smileyPack,*settings,*style);
    auto rowTwo=ChatMessage::createChatMessage(QStringLiteral("乙"),QStringLiteral("第二句话"),ChatMessage::NORMAL,
        false,MessageState::complete,QDateTime::currentDateTime(),*documentCache,*smileyPack,*settings,*style);
    rowOne->replaceContent(rowOne->getContentColumn(),first);
    rowTwo->replaceContent(rowTwo->getContentColumn(),second);
    chatWidget->insertChatlines({{one,rowOne},{two,rowTwo}});
    QSignalSpy rendered(chatWidget.get(),&ChatWidget::renderFinished);waitForRender(rendered);
    QVERIFY(first->selectBetween(QStringLiteral("第一"),QStringLiteral("话")));
    QVERIFY(second->selectBetween(QStringLiteral("第二"),QStringLiteral("话")));
    const auto copied=chatWidget->getSelectedText();
    QCOMPARE(copied,QStringLiteral("甲：第一句话\n乙：第二句话"));
    QVERIFY(copied.contains(QStringLiteral("：第二句话")));
    QVERIFY(copied.indexOf(QStringLiteral("第一句话"))<copied.indexOf(QStringLiteral("第二句话")));
}

void TestChatWidget::testThemeSelectionColors()
{
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        style->setThemeColor(theme, 0);
        for (bool focused : {true, false}) {
            const auto colors = style->selectionColors(focused);
            QVERIFY(colors.background.isValid());
            QCOMPARE(colors.background.alpha(), 255);
            QVERIFY(colors.overlay.alpha() < 60);
            QVERIFY(Style::isLightColor(colors.background) != Style::isLightColor(colors.text));
        }
    }
}

void TestChatWidget::testModifierClicksSelectDisjointMessagesAndRanges()
{
    QList<ChatLine::Ptr> rows;
    QList<ChatLogIdx> indexes;
    for (int i = 0; i < 4; ++i) {
        const QString body = QStringLiteral("选择测试 %1").arg(i);
        const auto idx = chatLog->addMessageSilently(body);
        auto line = ChatMessage::createChatMessage(QStringLiteral("好友"), body,
            ChatMessage::NORMAL, false, MessageState::complete, QDateTime::currentDateTime(),
            *documentCache, *smileyPack, *settings, *style);
        chatWidget->insertChatlines({{idx, line}});
        rows.append(line); indexes.append(idx);
    }
    QSignalSpy rendered(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(rendered);
    auto click = [&](int index, Qt::KeyboardModifiers modifiers) {
        chatWidget->ensureVisible(rows[index]->sceneBoundingRect());
        QCoreApplication::processEvents();
        const auto point = chatWidget->mapFromScene(rows[index]->sceneBoundingRect().center());
        QTest::mouseClick(chatWidget->viewport(), Qt::LeftButton, modifiers, point);
    };
    click(0, Qt::ControlModifier);
    QCOMPARE(chatWidget->selectedMessages(), QList<ChatLogIdx>{indexes[0]});
    click(2, Qt::ControlModifier);
    QCOMPARE(chatWidget->selectedMessages().size(), 2);
    QVERIFY(!chatWidget->selectedMessages().contains(indexes[1]));
    click(0, Qt::ControlModifier);
    QCOMPARE(chatWidget->selectedMessages(), QList<ChatLogIdx>{indexes[2]});
    click(0, Qt::ShiftModifier);
    QCOMPARE(chatWidget->selectedMessages().size(), 3);
    QVERIFY(chatWidget->selectedMessages().contains(indexes[1]));
    chatWidget->copySelectedText();
    QVERIFY(QApplication::clipboard()->text().contains(QStringLiteral("选择测试 1")));
}

void TestChatWidget::testMessageCopyUsesPartialSelection()
{
    const QString whole = QStringLiteral("外侧第一行\n第二行\n第三行\n外侧第四行");
    const QString selected = QStringLiteral("第二行\n第三行");
    const ChatLogIdx idx = chatLog->addMessageSilently(whole);
    auto* text = new SelectionTestText(*documentCache, *settings, *style,
        QStringLiteral("<p>外侧第一行</p><p>第二行</p><p>第三行</p><p>外侧第四行</p>"),
        QFont(), false, whole);
    text->setBubbleColor(Text::BubbleColor::Incoming);
    auto line = std::make_shared<SelectionTestLine>(text);
    chatWidget->insertChatlines({{idx, line}});
    QVERIFY(text->selectBetween(QStringLiteral("第二行"), QStringLiteral("第三行")));
    QCOMPARE(chatWidget->getSelectedText(), selected);
    chatWidget->onRenderFinished();
    QCOMPARE(chatWidget->getSelectedText(), selected);

    // 单条消息中的局部选区只复制原文；跨消息选区由单独的测试覆盖日期。
    const QString menuSnapshot = chatWidget->messageTextForCopy(idx);
    QCOMPARE(menuSnapshot, selected);
    auto* clipboard = QApplication::clipboard();
    QVERIFY(clipboard != nullptr);
    const QString previous = clipboard->text();
    chatWidget->copySelectedText();
    QCOMPARE(clipboard->text(), selected);

    // 菜单已打开后即使选区消失，点击菜单仍应复制打开时保存的内容。
    chatWidget->clearSelection();
    text->selectionCleared();
    chatWidget->copyText(menuSnapshot);
    QCOMPARE(clipboard->text(), selected);
    QCOMPARE(chatWidget->messageTextForCopy(idx), whole);
    clipboard->setText(previous);
}

void TestChatWidget::testAvatarRefreshPreservesIdleHistory()
{
    chatWidget.reset();
    settings->setChatLayoutStyle(Settings::ChatLayoutStyle::Simple);
    settings->setChatDisplayStyle(Settings::ChatDisplayStyle::SenderAvatar);
    settings->setChatMaxWindowSize(3000);
    chatLog = std::make_unique<MockChatLog>(2000, 100);
    auto avatar = std::make_shared<QPixmap>(96, 96);
    avatar->fill(Qt::red);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                 *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->setAvatarProvider([avatar](const ToxPk&) { return *avatar; });
    chatWidget->resize(600, 450);
    chatWidget->show();
    QSignalSpy spy(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(spy);
    auto* bar = chatWidget->verticalScrollBar();
    bar->setValue((bar->minimum() + bar->maximum()) / 2);
    waitForRender(spy);
    chatWidget->selectAll();
    QTest::qWait(80);
    const auto selected = chatWidget->getSelectedText();
    QVERIFY(!selected.isEmpty());
    auto* view = static_cast<QGraphicsView*>(chatWidget.get());
    const auto before = view->scene()->items();
    QMap<QGraphicsItem*, QPointF> positions;
    Image* image = nullptr;
    for (auto* item : before) {
        positions.insert(item, item->scenePos());
        if (image == nullptr) image = dynamic_cast<Image*>(item);
    }
    QVERIFY(image != nullptr);
    const auto bounds = chatWidget->sceneRect();
    const auto scroll = bar->value();
    ViewportPaintObserver observer;
    chatWidget->viewport()->installEventFilter(&observer);
    for (int i = 0; i < 5; ++i) chatWidget->refreshAvatars();
    QTest::qWait(40);
    QCOMPARE(observer.paints, 0);

    spy.clear();
    avatar->fill(Qt::blue);
    chatWidget->refreshAvatars();
    QTest::qWait(40);
    // 真正换图时 Qt 可合并成整帧绘制；不能重建消息、启动排版或改变选区/滚动。
    QCOMPARE(spy.count(), 0);
    const auto after = view->scene()->items();
    QCOMPARE(after.size(), before.size());
    for (auto it = positions.cbegin(); it != positions.cend(); ++it) {
        QVERIFY(after.contains(it.key()));
        QCOMPARE(it.key()->scenePos(), it.value());
    }
    QCOMPARE(chatWidget->sceneRect(), bounds);
    QCOMPARE(bar->value(), scroll);
    QCOMPARE(chatWidget->getSelectedText(), selected);
    // 除了不闪屏，还必须确认真实头像已换成新图。
    QImage rendered(image->boundingRect().size().toSize(), QImage::Format_ARGB32_Premultiplied);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    painter.translate(-image->boundingRect().topLeft());
    image->paint(&painter, nullptr, nullptr);
    painter.end();
    const auto center = rendered.pixelColor(rendered.width() / 2, rendered.height() / 2);
    QVERIFY(center.blue() > center.red());
}

void TestChatWidget::testCollapsedAvatarSpaceStaysEmpty()
{
    settings->setChatLayoutStyle(Settings::ChatLayoutStyle::Bubble);
    QPixmap avatar(96, 96);
    avatar.fill(Qt::red);
    auto message = ChatMessage::createChatMessage(QStringLiteral("好友"), QStringLiteral("连续消息"),
        ChatMessage::NORMAL, false, MessageState::complete, QDateTime::currentDateTime(),
        *documentCache, *smileyPack, *settings, *style, false, avatar, false, {}, {}, {}, false, false, true);
    QVERIFY(!message->hasSenderAvatar());
    auto* gutter = dynamic_cast<Image*>(message->getContent(0));
    QVERIFY(gutter != nullptr);
    message->setSenderAvatar(avatar);
    QImage rendered(35, 35, QImage::Format_ARGB32_Premultiplied);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    gutter->paint(&painter, nullptr, nullptr);
    painter.end();
    QCOMPARE(rendered.pixelColor(17, 17).alpha(), 0);
}

void TestChatWidget::testHiddenGroupPresenceDoesNotLeaveGaps()
{
    chatWidget.reset();
    settings->setChatLayoutStyle(Settings::ChatLayoutStyle::Bubble);
    chatLog = std::make_unique<MockChatLog>(0);
    chatWidget = std::make_unique<MockChatWidget>(*chatLog, *idHandler, nullptr, *documentCache,
                                                 *smileyPack, *settings, *style, *messageBoxManager);
    chatWidget->setGroupChat(true);
    chatWidget->resize(500, 600);
    chatWidget->show();
    QSignalSpy rendered(chatWidget.get(), &ChatWidget::renderFinished);
    chatLog->addGroupMessage(QStringLiteral("before-hidden-presence"));
    for (int i = 0; i < 20; ++i) {
        SystemMessage notice;
        notice.messageType = SystemMessageType::userJoinedConference;
        notice.timestamp = QDateTime::currentDateTime();
        notice.args[0] = QStringLiteral("participant");
        chatLog->addSystemMessage(notice);
    }
    chatLog->addGroupMessage(QStringLiteral("after-hidden-presence"));
    waitForRender(rendered);
    Text* before = nullptr;
    Text* after = nullptr;
    for (auto* item : static_cast<QGraphicsView*>(chatWidget.get())->scene()->items()) {
        auto* text = dynamic_cast<Text*>(item);
        if (!text) continue;
        if (text->getText() == QStringLiteral("before-hidden-presence")) before = text;
        if (text->getText() == QStringLiteral("after-hidden-presence")) after = text;
    }
    QVERIFY(before);
    QVERIFY(after);
    const qreal gap = after->sceneBoundingRect().top() - before->sceneBoundingRect().bottom();
    QVERIFY2(gap >= 0 && gap < 80, qPrintable(QStringLiteral("hidden notices left gap %1").arg(gap)));
}

void TestChatWidget::testTypingAvatarDoesNotMoveHistory()
{
    const ToxPk sender(QByteArray(ToxPk::size, char(4)));
    auto avatar = std::make_shared<QPixmap>(96, 96);
    avatar->fill(Qt::red);
    auto requested = std::make_shared<ToxPk>();
    chatWidget->setAvatarProvider([avatar, requested](const ToxPk& pk) {
        *requested = pk;
        return *avatar;
    });
    QSignalSpy rendered(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(rendered);
    auto* view = static_cast<QGraphicsView*>(chatWidget.get());
    auto* bar = chatWidget->verticalScrollBar();
    bar->setValue((bar->minimum() + bar->maximum()) / 2);
    waitForRender(rendered);
    const auto bounds = chatWidget->sceneRect();
    const int scroll = bar->value();
    QMap<QGraphicsItem*, QPointF> positions;
    for (auto* item : view->scene()->items()) {
        if (item->isVisible()) positions.insert(item, item->scenePos());
    }
    chatWidget->setTypingNotificationSender(sender, QStringLiteral("小明"));
    chatWidget->setTypingNotificationVisible(true);
    QTest::qWait(45);
    const qreal intermediateHeight = chatWidget->sceneRect().height();
    QTest::qWait(200);
    QVERIFY(chatWidget->sceneRect().height() > intermediateHeight);
    QCOMPARE(*requested, sender);
    TypingIndicator* indicator = nullptr;
    auto findIndicator = [&] {
        indicator = nullptr;
        for (auto* item : view->scene()->items()) {
            if (item->isVisible()) {
                if (auto* typing = dynamic_cast<TypingIndicator*>(item)) indicator = typing;
            }
        }
    };
    findIndicator();
    QVERIFY(indicator);
    QVERIFY(indicator->toolTip().contains(QStringLiteral("小明")));
    QVERIFY(chatWidget->sceneRect().height() > bounds.height());
    QCOMPARE(bar->value(), scroll);
    const QPointF typingPosition = indicator->scenePos();
    QVERIFY(!view->viewport()->rect().contains(view->mapFromScene(indicator->sceneBoundingRect().center())));
    bar->setValue(bar->maximum());
    QTest::qWait(40);
    QCOMPARE(indicator->scenePos(), typingPosition);
    QVERIFY(view->viewport()->rect().contains(view->mapFromScene(indicator->sceneBoundingRect().center())));
    bar->setValue(scroll);
    QTest::qWait(40);
    const auto after = view->scene()->items();
    for (auto it = positions.cbegin(); it != positions.cend(); ++it) {
        QVERIFY(after.contains(it.key()));
        QCOMPARE(it.key()->scenePos(), it.value());
    }
    avatar->fill(Qt::blue);
    chatWidget->refreshAvatars();
    chatWidget->reloadTheme();
    findIndicator();
    QVERIFY(indicator);
    QImage image(indicator->boundingRect().size().toSize(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    indicator->paint(&painter, nullptr, nullptr);
    painter.end();
    bool blueAvatar = false;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < qMin(image.width(), qRound(24 * Style::uiScaleFactor())); ++x) {
            const auto color = image.pixelColor(x, y);
            if (color.alpha() > 200 && color.blue() > 200 && color.red() < 30) blueAvatar = true;
        }
    }
    QVERIFY(blueAvatar);
    // 多人更新仍只更新提示图元，不改变历史消息位置或滚动条。
    const auto stableBounds = chatWidget->sceneRect();
    const int stableScroll = bar->value();
    chatWidget->setTypingNotificationParticipants({{sender, QStringLiteral("小明")},
        {ToxPk(QByteArray(ToxPk::size, char(9))), QStringLiteral("小红")}});
    QCOMPARE(chatWidget->sceneRect(), stableBounds);
    QCOMPARE(bar->value(), stableScroll);
    chatWidget->setTypingNotificationVisible(false);
    QTRY_VERIFY(!indicator->isVisible());
}

void TestChatWidget::testSidebarTypingRestoresLatestStatus()
{
    StatusOverrideWidget row(false, *settings, *style, nullptr);
    Friend contact(0, ToxPk(QByteArray(ToxPk::size, char(5))));
    connect(&contact, &Friend::typingChanged, &row, &GenericChatroomWidget::setTypingIndicatorActive);
    row.setStatusMsg(QStringLiteral("原状态"));
    row.show();
    const int height = row.height();
    contact.setTyping(true);
    QCOMPARE(row.visibleStatus(), QStringLiteral("正在输入."));
    QTRY_VERIFY(row.visibleStatus() != QStringLiteral("正在输入."));
    const QString phase = row.visibleStatus();
    row.setTypingIndicatorActive(true); // 重复活跃通知不能重置动画。
    QCOMPARE(row.visibleStatus(), phase);
    row.setStatusMsg(QStringLiteral("输入期间的新状态"));
    QCOMPARE(row.visibleStatus(), phase);
    QCOMPARE(row.getStatusMsg(), QStringLiteral("输入期间的新状态"));
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        style->setThemeColor(theme, 0);
        row.reloadTheme();
        QVERIFY(row.visibleStatus().startsWith(QStringLiteral("正在输入")));
    }
    QCOMPARE(row.height(), height);
    row.hide();
    const QString paused = row.visibleStatus();
    QTest::qWait(500);
    QCOMPARE(row.visibleStatus(), paused);
    row.show();
    QTRY_VERIFY(row.visibleStatus() != paused);
    contact.setTyping(false);
    QCOMPARE(row.visibleStatus(), QStringLiteral("输入期间的新状态"));
    QTest::qWait(450);
    QCOMPARE(row.visibleStatus(), QStringLiteral("输入期间的新状态"));
    row.compactChange(true);
    const int compactHeight = row.height();
    contact.setTyping(true);
    contact.setStatus(Status::Status::Offline);
    QCOMPARE(row.visibleStatus(), QStringLiteral("输入期间的新状态"));
    QCOMPARE(row.height(), compactHeight);
}

void TestChatWidget::testMessageFontSizeUpdatesHistoryAndDraft()
{
    style->setUiScale(1);
    settings->setChatMessageFontSize(12);
    QSignalSpy rendered(chatWidget.get(), &ChatWidget::renderFinished);
    waitForRender(rendered);
    auto* view = static_cast<QGraphicsView*>(chatWidget.get());
    Text* sample = nullptr;
    for (auto* item : view->scene()->items())
        if (auto* text = dynamic_cast<Text*>(item); text && text->getText().startsWith("Message")) {
            sample = text;
            break;
        }
    QVERIFY(sample);
    const auto before = sample->boundingRect().height();
    ChatTextEdit editor;
    editor.setPlainText(QStringLiteral("未发送的草稿内容"));
    QTextCursor selection(editor.document());
    selection.setPosition(2);
    selection.setPosition(5, QTextCursor::KeepAnchor);
    editor.setTextCursor(selection);
    for (int theme = 0; theme < 7; ++theme) {
        style->setThemeColor(theme, 0);
        for (int level : {1, 6}) {
            style->setUiScale(level);
            settings->setChatMessageFontSize(22);
            waitForRender(rendered);
            const auto font = settings->getChatMessageFont();
            QCOMPARE(font.pixelSize(), qRound(22 * Style::uiScaleFactor()));
            QCOMPARE(chatWidget->property("qtoxMessageFont").value<QFont>(), font);
            QVERIFY(sample->boundingRect().height() > before);
            editor.setMessageFont(font);
            QCOMPARE(editor.toPlainText(), QStringLiteral("未发送的草稿内容"));
            QCOMPARE(editor.textCursor().selectionStart(), 2);
            QCOMPARE(editor.textCursor().selectionEnd(), 5);
            QCOMPARE(editor.document()->defaultFont(), font);
            QCOMPARE(editor.textCursor().charFormat().font().pixelSize(), font.pixelSize());
        }
    }
    settings->setChatMessageFontSize(12);
    style->setUiScale(1);
    waitForRender(rendered);
    QVERIFY(sample->boundingRect().height() < before * 1.5);
    chatLog->addMessage(QStringLiteral("新消息字号验证"));
    waitForRender(rendered);
    QVERIFY(chatWidget->showsMessage(QStringLiteral("新消息字号验证")));
}

QTEST_MAIN(TestChatWidget)
#include "chatwidget_test.moc"
