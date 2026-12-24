#include "src/model/voicemessagerecall.h"
#include "src/persistence/messageattachmentcleanup.h"
#include <QTemporaryDir>
#include <QDir>
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/model/chathistory.h"

#include "src/conferencelist.h"
#include "src/core/icoreidhandler.h"
#include "src/friendlist.h"
#include "src/model/friend.h"
#include "src/model/conference.h"
#include "src/persistence/db/rawdatabase.h"
#include "src/persistence/db/upgrades/dbupgrader.h"
#include "src/persistence/history.h"
#include "src/persistence/settings.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QObject>
#include <QTemporaryFile>
#include <QtTest/QtTest>

class MockMessageDispatcher : public IMessageDispatcher
{
    Q_OBJECT
public:
    ~MockMessageDispatcher() override;
    std::pair<DispatchedMessageId, DispatchedMessageId> sendMessage(bool isAction,
                                                                    const QString& content,
                                                                    const QString& replyToId = {},
                                                                    const QString& replyContent = {},
                                                                    const QString& replySenderName = {}) override;
};

MockMessageDispatcher::~MockMessageDispatcher() = default;
std::pair<DispatchedMessageId, DispatchedMessageId>
MockMessageDispatcher::sendMessage(bool isAction, const QString& content, const QString& replyToId,
                                   const QString& replyContent, const QString& replySenderName)
{
    Q_UNUSED(isAction);
    Q_UNUSED(content);
    Q_UNUSED(replyToId);
    Q_UNUSED(replyContent);
    Q_UNUSED(replySenderName);
    return {DispatchedMessageId(0), DispatchedMessageId(0)};
}

class MockMessageBoxManager : public IMessageBoxManager
{
public:
    ~MockMessageBoxManager() override;
    void showInfo(const QString& title, const QString& msg) override
    {
        Q_UNUSED(title);
        Q_UNUSED(msg);
    }
    void showWarning(const QString& title, const QString& msg) override
    {
        Q_UNUSED(title);
        Q_UNUSED(msg);
    }
    void showError(const QString& title, const QString& msg) override
    {
        Q_UNUSED(title);
        Q_UNUSED(msg);
    }
    bool askQuestion(const QString& title, const QString& msg, bool defaultAns = false,
                     bool warning = true, bool yesno = true) override
    {
        Q_UNUSED(title);
        Q_UNUSED(msg);
        Q_UNUSED(warning);
        Q_UNUSED(yesno);
        return defaultAns;
    }
    bool askQuestion(const QString& title, const QString& msg, const QString& button1,
                     const QString& button2, bool defaultAns = false, bool warning = true) override
    {
        Q_UNUSED(title);
        Q_UNUSED(msg);
        Q_UNUSED(button1);
        Q_UNUSED(button2);
        Q_UNUSED(warning);
        return defaultAns;
    }
    void confirmExecutableOpen(const QFileInfo& file) override
    {
        Q_UNUSED(file);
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
        return self;
    }
    QString getUsername() const override
    {
        return "Self";
    }
    ToxPk self;
};

MockCoreIdHandler::~MockCoreIdHandler() = default;

class TestChatHistory : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void testHistoryLoading();
    void testHistorySearch();
    void testPhysicalRemovalKeepsPagedIndexes();
    void testVoiceRemovalChecksSenderAndCleansManagedFile();
    void testConferenceIdentityAfterRejoinAndRestart();

    /* 回归测试：清空消息后，对方再发消息不应让已清空的历史复活。
     *
     * 原缺陷：clearAllMessages 只删除"已加载到内存且有 idx→rowId 映射"的记录，
     * 分页窗口之外的历史留在数据库里；对方新消息触发历史同步时被重新拉回，
     * 表现为"清空完，对方一发消息，刚才清的瞬间全回来了"。 */
    void testClearAllMessagesNoResurrection();

private:
    std::unique_ptr<QTemporaryFile> dbFile;
    std::shared_ptr<RawDatabase> db;
    std::unique_ptr<MockMessageBoxManager> messageBoxManager;
    std::unique_ptr<Settings> settings;
    std::shared_ptr<History> history;
    std::unique_ptr<MockCoreIdHandler> idHandler;
    std::unique_ptr<MockMessageDispatcher> messageDispatcher;
    std::unique_ptr<FriendList> friendList;
    std::unique_ptr<ConferenceList> conferenceList;
    std::unique_ptr<Friend> f;
};

void TestChatHistory::init()
{
    dbFile = std::make_unique<QTemporaryFile>();
    QVERIFY(dbFile->open());
    dbFile->close();
    db = RawDatabase::open(dbFile->fileName(), "", {});
    QVERIFY(DbUpgrader::createCurrentSchema(*db));

    messageBoxManager = std::make_unique<MockMessageBoxManager>();
    settings = std::make_unique<Settings>(*messageBoxManager);
    settings->setEnableLogging(true);
    history = std::make_shared<History>(db, *settings, *messageBoxManager);
    idHandler = std::make_unique<MockCoreIdHandler>();
    messageDispatcher = std::make_unique<MockMessageDispatcher>();
    friendList = std::make_unique<FriendList>();
    conferenceList = std::make_unique<ConferenceList>();
    f = std::make_unique<Friend>(
        0, ToxPk(QString("FE34BC6D87B66E958C57BBF205F9B79B62BE0AB8A4EFC1F1BB9EC4D0D8FB0663")));
}

void TestChatHistory::cleanup()
{
    f.reset();
    conferenceList.reset();
    friendList.reset();
    messageDispatcher.reset();
    idHandler.reset();
    history.reset();
    settings.reset();
    messageBoxManager.reset();
    db.reset();
    dbFile.reset();
}

void TestChatHistory::testHistoryLoading()
{
    // Add some messages to history
    const ToxPk friendPk(
        QString("FE34BC6D87B66E958C57BBF205F9B79B62BE0AB8A4EFC1F1BB9EC4D0D8FB0663"));
    history->addNewMessage(f->getPersistentId(), "msg1", friendPk, QDateTime::currentDateTime(),
                           true, "Friend");
    history->addNewMessage(f->getPersistentId(), "msg2", friendPk, QDateTime::currentDateTime(),
                           true, "Friend");

    db->sync();

    const ChatHistory chatHistory(*f, history.get(), *idHandler, *settings, *messageDispatcher,
                                  *friendList, *conferenceList);

    QCOMPARE(chatHistory.getNextIdx(), ChatLogIdx(2));
    QCOMPARE(chatHistory.at(ChatLogIdx(0)).getContentAsMessage().message.content, QString("msg1"));
    QCOMPARE(chatHistory.at(ChatLogIdx(1)).getContentAsMessage().message.content, QString("msg2"));
}

void TestChatHistory::testPhysicalRemovalKeepsPagedIndexes()
{
    for(int i=0;i<160;++i)
        history->addNewMessage(f->getPersistentId(),QString("row%1").arg(i),f->getPublicKey(),
            QDateTime::currentDateTime().addSecs(i),true,"Friend");
    db->sync();
    ChatHistory log(*f,history.get(),*idHandler,*settings,*messageDispatcher,*friendList,*conferenceList);
    log.removeMessage(ChatLogIdx(70));
    log.removeMessage(ChatLogIdx(159));
    QCOMPARE(log.at(ChatLogIdx(70)).getContentType(),ChatLogItem::ContentType::unloaded);
    log.evictBefore(ChatLogIdx(120));
    QCOMPARE(log.at(ChatLogIdx(60)).getContentAsMessage().message.content,QString("row60"));
    QCOMPARE(log.at(ChatLogIdx(71)).getContentAsMessage().message.content,QString("row71"));
    QCOMPARE(log.at(ChatLogIdx(158)).getContentAsMessage().message.content,QString("row158"));
    QCOMPARE(history->getNumMessagesForChat(f->getPersistentId()),size_t(158));
    ChatHistory reopened(*f,history.get(),*idHandler,*settings,*messageDispatcher,*friendList,*conferenceList);
    QCOMPARE(reopened.getNextIdx().get(),size_t(158));
    QCOMPARE(reopened.at(ChatLogIdx(70)).getContentAsMessage().message.content,QString("row71"));
}

void TestChatHistory::testVoiceRemovalChecksSenderAndCleansManagedFile()
{
    QTemporaryDir temp;
    settings->getPaths().setPortablePath(temp.path());
    ToxFile voice;
    voice.fileName="voice_unique.opus";voice.resumeFileId=QByteArray(32,'v');
    const auto voiceDir=QDir(settings->getPaths().getSettingsDirPath()).filePath("voice");
    QVERIFY(QDir().mkpath(voiceDir));
    voice.filePath=QDir(voiceDir).filePath(voice.fileName);
    QFile audio(voice.filePath);QVERIFY(audio.open(QIODevice::WriteOnly));audio.write("audio");audio.close();
    history->addNewFileMessage(f->getPersistentId(),voice.resumeFileId,voice.fileName,voice.filePath,
        5,f->getPublicKey(),QDateTime::currentDateTime(),"Friend");
    db->sync();
    uint8_t wrong[ToxPk::size]={42};
    history->removeVoiceMessage(f->getPersistentId(),ToxPk(wrong),VoiceMessageRecall::id(voice));
    QCOMPARE(history->getNumMessagesForChat(f->getPersistentId()),size_t(1));
    QVERIFY(QFile::exists(voice.filePath));
    history->removeVoiceMessage(f->getPersistentId(),f->getPublicKey(),VoiceMessageRecall::id(voice));
    QCOMPARE(history->getNumMessagesForChat(f->getPersistentId()),size_t(0));
    QVERIFY(!QFile::exists(voice.filePath));
    QVERIFY(!history->isAttachmentReferenced(voice.filePath));
}

void TestChatHistory::testHistorySearch()
{
    const ToxPk friendPk(
        QString("FE34BC6D87B66E958C57BBF205F9B79B62BE0AB8A4EFC1F1BB9EC4D0D8FB0663"));
    history->addNewMessage(f->getPersistentId(), "needle", friendPk,
                           QDateTime::currentDateTime().addDays(-1), true, "Friend");
    history->addNewMessage(f->getPersistentId(), "haystack", friendPk, QDateTime::currentDateTime(),
                           true, "Friend");
    db->sync();

    const ChatHistory chatHistory(*f, history.get(), *idHandler, *settings, *messageDispatcher,
                                  *friendList, *conferenceList);

    const SearchPos startPos{chatHistory.getNextIdx(), 0};
    const SearchResult result = chatHistory.searchBackward(startPos, "needle", ParameterSearch());

    QVERIFY(result.found);
    QCOMPARE(chatHistory.at(result.pos.logIdx).getContentAsMessage().message.content,
             QString("needle"));
}

/* 回归测试：清空消息后不应复活
 *
 * 复现的真实路径（第一版测试写错了，只动内存所以没抓到 bug）：
 *   清空 -> 对方发来新消息 -> 触发历史回填 -> 数据库里的旧记录被灌回界面
 * 旧实现只删"已加载且有 idx→rowId 映射"的记录，
 * 而这些从未载入内存的整段历史根本没有对应 RowId，删不到 —— 正是这个 bug。
 *
 * 故让历史条数超过初始窗口，并在收到新消息后显式走回填入口，模拟同步时机。
 */
void TestChatHistory::testClearAllMessagesNoResurrection()
{
    const ToxPk friendPk(
        QString("FE34BC6D87B66E958C57BBF205F9B79B62BE0AB8A4EFC1F1BB9EC4D0D8FB0663"));

    /* 预置 150 条历史：必须**超过初始窗口 100 条**（defaultNumMessagesToLoad）。
     * 只有这样才会存在"初始窗口之外、从没进过内存"的记录 ——
     * 旧实现只删"已加载且有行号映射"的那些，窗口外的记录根本没有行号，删不到。
     * 对方新消息触发历史同步时它们被拉回界面，正是这个 bug。
     * 早先只放 8 条，全落在窗口内，测试无论修复与否都通过，等于没测。 */
    for (int i = 0; i < 150; ++i) {
        history->addNewMessage(f->getPersistentId(), QString("old%1").arg(i), friendPk,
                               QDateTime::currentDateTime().addSecs(i - 8), true, "Friend");
    }
    db->sync();

    /* 用独立作用域包住：ChatHistory 必须在 cleanup() 释放 history/settings/friend
     * 之前析构。之前把它声明成栈上对象却让它活到函数返回之后，
     * 析构时访问已释放的依赖，在清空数据库后必然崩 —— 那是测试写法问题，
     * 不是产品缺陷，这里一并纠正。 */
    {
        ChatHistory chatHistory(*f, history.get(), *idHandler, *settings, *messageDispatcher,
                                *friendList, *conferenceList);
        QVERIFY(chatHistory.getNextIdx().get() > 0);

        // 用户执行"清空消息"
        chatHistory.clearAllMessages();

        // 清空后索引归零：索引体系即"数据库累计条数"，库已清空故为 0
        QCOMPARE(chatHistory.getNextIdx(), ChatLogIdx(0));

        // 对方发来一条新消息，必须能正常显示（不能被清空逻辑误伤）
        SystemMessage incoming;
        incoming.messageType = SystemMessageType::cleared;
        incoming.args = {QStringLiteral("newFromPeer"), QString(), QString(), QString()};
        incoming.timestamp = QDateTime::currentDateTime();
        chatHistory.addSystemMessage(incoming);

        // 模拟历史同步：再次走回填入口，旧实现在这里把数据库残留灌回来
        chatHistory.loadOlderMessages(50);

        // 关键断言：只剩新消息一条，旧消息一条都不能复活
        QCOMPARE(chatHistory.getNextIdx(), ChatLogIdx(1));
        QCOMPARE(chatHistory.at(ChatLogIdx(0)).getContentAsMessage().message.content,
                 QString("newFromPeer"));

        /* 清空后的新消息必须仍能写入历史库。
         * 早期实现用了一个永不复位的"已清空"标记，会让本会话永远不再记录历史，
         * 那是另一种功能损坏。此处显式验证新行为正确。
         * 注意断言必须在 ChatHistory 存活期间做：它析构时会触发历史回写，
         * 放到作用域外量到的不是清空后的状态。 */
        QCOMPARE(history->getNumMessagesForChat(f->getPersistentId()), 1);
    }

}

void TestChatHistory::testConferenceIdentityAfterRejoinAndRestart()
{
    class Query final : public ICoreConferenceQuery {
    public:
        ToxPk ownKey;
        ConferenceId getConferencePersistentId(uint32_t) const override { return {}; }
        uint32_t getConferenceNumberPeers(int) const override { return 0; }
        QString getConferencePeerName(int, int) const override { return {}; }
        ToxPk getConferencePeerPk(int, int) const override { return {}; }
        ToxPk getConferenceSelfPublicKey(uint32_t) const override { return ownKey; }
        QStringList getConferencePeerNames(int) const override { return {}; }
        QVector<QPair<ToxPk, QString>> getConferencePeerPkAndNames(int) const override { return {}; }
        QVector<std::tuple<ToxPk, QString, bool>>
        getConferencePeerPkNameAndOnline(int) const override { return {}; }
    } query;
    const auto account = ToxPk(QByteArray(32, 'a'));
    const auto originalKey = ToxPk(QByteArray(32, 'b'));
    const auto other = ToxPk(QByteArray(32, 'c'));
    const auto groupId = ConferenceId(QByteArray(32, 'g'));
    idHandler->self = account;
    query.ownKey = originalKey;
    Conference group(0, groupId, "Group", "Self", query, *idHandler, *friendList);
    const auto time = QDateTime::fromSecsSinceEpoch(1700000000);
    history->addNewMessage(groupId, "same words", originalKey, time, true, "Self");
    history->addNewMessage(groupId, "same words", other, time, true, "Other");
    history->sync();
    {
        ChatHistory log(group, history.get(), *idHandler, *settings, *messageDispatcher,
                         *friendList, *conferenceList);
        QCOMPARE(log.at(ChatLogIdx(0)).getSender(), account);
        QCOMPARE(log.at(ChatLogIdx(1)).getSender(), other);
        QCOMPARE(log.resolveMessageSender(originalKey), account);
        for (int cycle = 0; cycle < 5; ++cycle) {
            query.ownKey = ToxPk(QByteArray(32, char('h' + cycle)));
            QCOMPARE(log.resolveMessageSender(query.ownKey), account);
            QCOMPARE(log.resolveMessageSender(originalKey), account);
            QCOMPARE(log.resolveMessageSender(other), other);
        }
    }
    history.reset();
    history = std::make_shared<History>(db, *settings, *messageBoxManager);
    {
        ChatHistory log(group, history.get(), *idHandler, *settings, *messageDispatcher,
                         *friendList, *conferenceList);
        QCOMPARE(log.at(ChatLogIdx(0)).getSender(), account);
        QCOMPARE(log.at(ChatLogIdx(1)).getSender(), other);
        QCOMPARE(log.at(ChatLogIdx(0)).getTimestamp(), time);
        QCOMPARE(log.resolveMessageSender(originalKey), account);
    }
    // 相同文字不能跨成员或跨时间判重，其他账号与其他群不能借用本账号身份。
    QVERIFY(history->hasConferenceMessage(groupId, other, "same words", time.toSecsSinceEpoch()));
    QVERIFY(!history->hasConferenceMessage(groupId, account, "same words", time.toSecsSinceEpoch()));
    QVERIFY(!history->hasConferenceMessage(groupId, other, "same words", time.toSecsSinceEpoch() + 1));
    QCOMPARE(history->resolveConferenceMessageSender(groupId, originalKey, other, {}), originalKey);
    QCOMPARE(history->resolveConferenceMessageSender(ConferenceId(QByteArray(32, 'z')),
                                                     originalKey, account, {}), originalKey);
}

QTEST_MAIN(TestChatHistory)
#include "chathistory_test.moc"
