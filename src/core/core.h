/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2013 by Maxim Biro <nurupo.contributions@gmail.com>
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once
#include "src/model/conferenceinvite.h"
#include "src/core/group/groupmemberprofile.h"
#include "src/net/friendcontrolprotocol.h"

#include "conferenceid.h"
#include "icoreconferencemessagesender.h"
#include "icoreconferencequery.h"
#include "icorefriendmessagesender.h"
#include "icoreidhandler.h"

// NGC 群聊：以下方法使用 tox_group_* API 替代旧 tox_conference_* API
// 信号名暂保持 conference* 不变以减少连锁修改
#include "receiptnum.h"
#include "toxfile.h"
#include "toxid.h"
#include "toxpk.h"

#include "src/model/status.h"
#include "src/core/group/grouprejoinguard.h"
#include "src/core/group/groupprivacy.h"
#include "src/core/group/groupvoicepackets.h"

#include <QAbstractSocket>
#include <QHash>
#include <QHostInfo>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <deque>
#include <memory>
#include <tox/tox.h>
#include <tuple>

class CoreAV;
class CoreFile;
class IAudioControl;
class ICoreSettings;
class Profile;
class Core;
class IBootstrapListGenerator;
struct DhtServer;

using ToxCorePtr = std::unique_ptr<Core>;

namespace Group {
class HealthMonitor;
}

class Core : public QObject,
             public ICoreFriendMessageSender,
             public ICoreIdHandler,
             public ICoreConferenceMessageSender,
             public ICoreConferenceQuery
{
    Q_OBJECT
    friend class Group::HealthMonitor;
public:
    enum class ToxCoreErrors
    {
        OK,
        BAD_PROXY,
        INVALID_SAVE,
        FAILED_TO_START,
        ERROR_ALLOC,
    };

    static std::pair<ToxCorePtr, Core::ToxCoreErrors>
    makeToxCore(const QByteArray& savedata, const ICoreSettings& settings,
                IBootstrapListGenerator& bootstrapNodes);
    const CoreAV* getAv() const;       /* 获取音频/视频引擎 */
    CoreAV* getAv();
    void setAv(CoreAV* coreAv);

    CoreFile* getCoreFile() const;     /* 获取文件传输管理器 */
    Tox* getTox() const;              /* 获取底层 Tox 实例 */
    QRecursiveMutex& getCoreLoopLock() const;

    ~Core() override;

    static const QString TOX_EXT;
    static uint64_t getMaxMessageSize();
    QString getPeerName(const ToxPk& id) const;
    QVector<uint32_t> getFriendList() const;
    ConferenceId getConferencePersistentId(uint32_t groupNumber) const override;
    uint32_t getConferenceNumberPeers(int groupId) const override;
    // 【自定义】NGC 隐私状态查询：TOX_GROUP_PRIVACY_STATE_PUBLIC 时才可凭 chat_id 重入式自愈
    bool isConferencePublic(uint32_t groupId) const;
    QString getConferencePeerName(int groupId, int peerId) const override;
    ToxPk getConferencePeerPk(int groupId, int peerId) const override;
    ToxPk getConferenceSelfPublicKey(uint32_t groupId) const override;
    QStringList getConferencePeerNames(int groupId) const override;
    QVector<QPair<ToxPk,QString>> getConferencePeerPkAndNames(int groupId) const override;
    // 【自定义】原子查询：pk + name + 是否在线（NGC 以 tox_group_peer_get_connection_status 判定）
    QVector<std::tuple<ToxPk, QString, bool>> getConferencePeerPkNameAndOnline(int groupId) const override;
    ToxPk getFriendPublicKey(uint32_t friendNumber) const;
    QString getFriendUsername(uint32_t friendNumber) const;

    bool isFriendOnline(uint32_t friendId) const;
    bool hasFriendWithPublicKey(const ToxPk& publicKey) const;
    /**
     * @brief 接受群邀请并入群
     * @param inviteInfo 邀请数据（来自 group_invite 回调）
     * @param password 群密码；加密群必须提供，否则协议层直接拒绝
     * @return 群编号；失败返回 UINT32_MAX
     */
    uint32_t joinConference(const ConferenceInvite& inviteInfo, const QString& password = {});
    void quitConference(int groupId) const;

    QString getUsername() const override;
    Status::Status getStatus() const;
    QString getStatusMessage() const;
    ToxId getSelfId() const override;
    ToxPk getSelfPublicKey() const override;

    QByteArray getSelfDhtId() const;
    int getSelfUdpPort() const;

public slots:
    void start();

    /**
     * @brief 按当前设置重建底层 Tox 实例，让代理等连接设置立即生效
     * @note 只能在 Core 线程执行（一般是队列连接调用）。
     *       重建会保留好友、群聊和密钥，结束后自动重新引导网络并重入群聊。
     */
    void reloadToxInstance();

    QByteArray getToxSaveData();

    void acceptFriendRequest(const ToxPk& friendPk);
    void requestFriendship(const ToxId& friendId, const QString& message);
    void conferenceInviteFriend(uint32_t friendId, int groupId);
    int createConference(Group::Privacy privacy = Group::Privacy::Public,
                       const QString& password = {}, uint16_t peerLimit = 0,
                       const QString& name = {});

    void removeFriend(uint32_t friendId);
    void removeConference(int groupId);

    void setStatus(Status::Status status);
    void setUsername(const QString& username);
    void setStatusMessage(const QString& message);

    bool sendMessage(uint32_t friendId, const QString& message, ReceiptNum& receipt) override;
    void sendFriendReply(uint32_t friendId, const QString& replyToId,
                         const QString& replyContent) override;
    bool sendMessageWithType(uint32_t friendId, const QString& message, Tox_Message_Type type,
                             ReceiptNum& receipt);
    /* 好友上线后补发离线期间缓存的自定义帧（回复帧必须在正文重发之前调用） */
    void flushQueuedCustomFrames(uint32_t friendId) override;
    void sendFriendRecall(uint32_t friendId, const QString& messageId);  /* 发送好友消息撤回 */
    void sendFriendEdit(uint32_t friendId, const QString& messageId,    /* 发送好友消息编辑 */
                        const QString& newContent);
    void sendFriendReply(uint32_t friendId, const QString& messageId,     /* 发送好友引用回复 */
                         const QString& replyToId, const QString& replyContent,
                         const QString& message);
    void sendFriendReaction(uint32_t friendId, const QString& messageId,  /* 发送好友消息反应 */
                            const QString& reaction);
    void sendFriendReadReceipt(uint32_t friendId, const QString& messageId); /* 发送好友已读回执 */
    void sendFriendPin(uint32_t friendId, const QString& messageId,          /* 发送好友置顶消息 */
                       const QString& preview);
    void sendFriendUnpin(uint32_t friendId, const QString& messageId);       /* 发送好友取消置顶 */
    static int maxFriendEditBytes();
    static bool canSendFriendEdit(const QString& newContent);
    std::pair<QString, QString> takePendingReply(uint32_t friendId);        /* 取出并清除挂起的回复元数据 */
    /* 群聊引用回复：保存待配对到正文本体的引用元数据（按 群编号+成员编号） */
    void storePendingConferenceReply(uint32_t conferenceNumber, uint32_t peerNumber,
                                     const QString& replyToId, const QString& replyContent);
    std::pair<QString, QString> takePendingConferenceReply(uint32_t conferenceNumber,
                                                           uint32_t peerNumber);
    /* 发送好友自定义帧：在线直发；离线缓存，好友上线后自动补发（用于撤回/编辑等） */
    void sendFriendCustomFrame(uint32_t friendId, const QByteArray& frame);
    uint32_t sendConferenceMessage(int groupId, const QString& message) override;
    uint32_t sendConferenceAction(int groupId, const QString& message) override;
    void changeConferenceTitle(uint32_t groupId, const QString& title);
    bool sendAction(uint32_t friendId, const QString& action, ReceiptNum& receipt) override;
    void sendTyping(uint32_t friendId, bool typing);
    bool sendConferenceTyping(uint32_t groupId, bool typing);
    bool sendGroupVoicePacket(uint32_t groupId, const QByteArray& packet, bool lossless);
    bool sendRemoteControlPacket(uint32_t friendId, const QByteArray& packet);
    bool sendSharedFilePacket(uint32_t friendId, const QByteArray& packet);

    void setNospam(uint32_t nospam);

    qint64 getLastIterationTime() const { return lastIterationTime.load(); }

signals:
    void connected();
    void disconnected();
    void connectionTypeChanged(int type); /* 0=断开, 1=UDP, 2=TCP中继 */

    /**
     * @brief 底层实例重建结束
     * @param success 是否重建成功
     * @param message 结果说明（成功时为提示语，失败时为失败原因）
     */
    void toxReloaded(bool success, const QString& message);
    /**
     * @brief 代理设置已生效，通知上层用新代理去拉取节点列表
     * @param proxyType 代理类型（0=无 1=SOCKS5 2=HTTP）
     * @param proxyAddr 代理地址
     * @param proxyPort 代理端口
     */
    void proxyApplied(int proxyType, const QString& proxyAddr, quint16 proxyPort);

    void friendRequestReceived(const ToxPk& friendPk, const QString& message);
    void friendAvatarChanged(const ToxPk& friendPk, const QByteArray& pic);
    void friendAvatarRemoved(const ToxPk& friendPk);

    void requestSent(const ToxPk& friendPk, const QString& message);
    void failedToAddFriend(const ToxPk& friendPk, const QString& errorInfo = QString());

    void usernameSet(const QString& username);
    void statusMessageSet(const QString& message);
    void statusSet(Status::Status status);
    void idSet(const ToxId& id);

    void failedToSetUsername(const QString& username);
    void failedToSetStatusMessage(const QString& message);
    void failedToSetStatus(Status::Status status);
    void failedToSetTyping(bool typing);

    void saveRequest();

    /**
     * @deprecated 优先使用 ToxPk 的信号
     */

    void fileAvatarOfferReceived(uint32_t friendId, uint32_t fileId, const QByteArray& avatarHash,
                                 uint64_t filesize);

    void friendMessageReceived(uint32_t friendId, const QString& message, bool isAction);
    void friendMessageRecalled(uint32_t friendId, const QString& messageId);  /* 好友消息被撤回 */
    void friendMessageEdited(uint32_t friendId, const QString& messageId,    /* 好友消息被编辑 */
                             const QString& newContent);
    void friendMessageReply(uint32_t friendId, const QString& messageId,        /* 好友引用回复 */
                            const QString& replyToId, const QString& replyContent);
    void friendMessageReacted(uint32_t friendId, const QString& messageId,     /* 好友消息反应 */
                              const QString& reaction);
    void friendMessageRead(uint32_t friendId, const QString& messageId);       /* 好友已读回执 */
    void friendMessagePinned(uint32_t friendId, const QString& messageId,    /* 好友置顶消息 */
                             const QString& preview);
    void friendMessageUnpinned(uint32_t friendId, const QString& messageId);   /* 好友取消置顶 */
    void friendRemoteControlPacket(uint32_t friendId, const QByteArray& packet);
    void friendSharedFilePacket(uint32_t friendId, const QByteArray& packet);
    void friendAdded(uint32_t friendId, const ToxPk& friendPk);

    void friendStatusChanged(uint32_t friendId, Status::Status status);
    void friendStatusMessageChanged(uint32_t friendId, const QString& message);
    void friendUsernameChanged(uint32_t friendId, const QString& username);
    void friendTypingChanged(uint32_t friendId, bool isTyping);

    void friendRemoved(uint32_t friendId);
    void friendLastSeenChanged(uint32_t friendId, const QDateTime& dateTime);

    void emptyConferenceCreated(uint32_t conferencenumber, ConferenceId conferenceId,
                                const QString& title = QString());
    void conferenceInviteReceived(const ConferenceInvite& inviteInfo);
    void conferenceMessageReceived(uint32_t conferencenumber, uint32_t peernumber,
                                   const QString& message, bool isAction,
                                   const QString& messageId, const ToxPk& peerPk);
    void conferenceMessageRecalled(uint32_t conferenceId, uint32_t peerId, const QString& messageId);
    void conferenceMessageReacted(uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                                  const QString& reaction);
    void conferenceNamelistChanged(uint32_t conferencenumber, uint32_t peernumber, uint8_t change);
    void conferencePeerlistChanged(uint32_t conferencenumber);
    // 【自定义·退出原因透传】成员确认"真退出"（主动退群/被踢）时发出，携带退出者公钥与名字；
    // 会话层收到后把该成员立即移出名单。掉线类退出（超时/断开/同步错误）不发，仍按离线灰显保留
    void conferencePeerRemoved(uint32_t conferencenumber, const ToxPk& peerPk, const QString& name);
    /// 【新增】收到群内私聊（peerNumber 为发送者的群内编号）
    /// 【新增】群掉线后自动重连成功，通知会话重取离线历史
    void conferenceReconnectRequested(uint32_t conferencenumber);
    void conferenceGroupPrivateMessage(uint32_t conferencenumber, uint32_t peerNumber,
                                       const QString& content, bool isAction);
    void conferencePeerNameChanged(uint32_t conferencenumber, const ToxPk& peerPk,
                                   const QString& newName);
    void conferenceTitleChanged(uint32_t conferencenumber, const QString& author, const QString& title);
    void conferenceSentFailed(uint32_t conferenceId);
    // 【修复】入群失败走独立信号。
    // 此前 onGroupJoinFail 复用 conferenceSentFailed（"消息发送失败"），
    // 而那条路径会去取 conferenceForms[conferenceId]->...，
    // 但入群失败时群对象根本没被创建 —— release 下直接解引用空指针。
    // 加入失败的 groupId 是 toxcore 的临时编号，会话侧只用于提示，不能当 ConferenceId 用。
    void conferenceJoinFailed(uint32_t groupNumber, QString reason);
    void conferenceRemovedByModerator(ConferenceId id);
    void conferenceJoined(uint32_t conferencenumber, ConferenceId conferenceId, QString conferenceName);
    void conferenceJoinStarted(uint32_t groupNumber, ConferenceId id, QString title);
    void conferenceMemberAvatarReceived(ToxPk member, QByteArray avatar);
    void conferencePeerTyping(uint32_t groupId, ToxPk peer, bool active);
    void conferenceVoicePacket(uint32_t groupId, ToxPk peer, Group::VoicePacket packet);
    void conferenceMemberIdentityChanged(ToxPk member);
    void actionSentResult(uint32_t friendId, const QString& action, int success);

    void receiptReceived(uint32_t friendId, ReceiptNum receipt);

    // 【自定义】好友连接方式透出：0=未连接 1=TCP中继 2=UDP直连（对应 Tox_Connection 枚举值）。
    // onConnectionStatusChanged 把 TCP/UDP 都压成了 Online，侧栏信号格要区分直连与中继，
    // 故单独发一条信号把原始连接方式传给上层（ChatManager 转存到 Friend 模型）。
    void friendConnectionTypeChanged(uint32_t friendId, int connectionType);

    void failedToRemoveFriend(uint32_t friendId);

private:
    Core(QThread* coreThread_, IBootstrapListGenerator& bootstrapListGenerator_,
         const ICoreSettings& settings_);

    static void onFriendRequest(Tox* tox, const uint8_t* cFriendPk, const uint8_t* cMessage,
                                size_t cMessageSize, void* core);
    static void onFriendMessage(Tox* tox, uint32_t friendId, Tox_Message_Type type,
                                const uint8_t* cMessage, size_t cMessageSize, void* core);
    static void onFriendNameChange(Tox* tox, uint32_t friendId, const uint8_t* cName,
                                   size_t cNameSize, void* core);
    static void onFriendTypingChange(Tox* tox, uint32_t friendId, bool isTyping, void* core);
    static void onStatusMessageChanged(Tox* tox, uint32_t friendId, const uint8_t* cMessage,
                                       size_t cMessageSize, void* core);
    static void onUserStatusChanged(Tox* tox, uint32_t friendId, Tox_User_Status userstatus,
                                    void* core);
    static void onConnectionStatusChanged(Tox* tox, uint32_t friendId, Tox_Connection status,
                                          void* vCore);
    static void onGroupInvite(Tox* tox, uint32_t friendId, const uint8_t* inviteData,
                               size_t inviteDataLength, const uint8_t* groupName,
                               size_t groupNameLength, void* vCore);
    static void onGroupMessage(Tox* tox, uint32_t groupId, uint32_t peerId,
                               Tox_Message_Type type, const uint8_t* cMessage, size_t length,
                               uint32_t messageId, void* vCore);
    static void onGroupPeerJoin(Tox* tox, uint32_t groupId, uint32_t peerId, void* vCore);
    static void onGroupPeerExit(Tox* tox, uint32_t groupId, uint32_t peerId,
                                Tox_Group_Exit_Type exitType, const uint8_t* name,
                                size_t nameLength, const uint8_t* partMessage,
                                size_t partLength, void* vCore);
    static void onGroupPeerNameChange(Tox* tox, uint32_t groupId, uint32_t peerId,
                                      const uint8_t* name, size_t length, void* vCore);
    static void onGroupTopicChange(Tox* tox, uint32_t groupId, uint32_t peerId,
                                   const uint8_t* cTitle, size_t length, void* vCore);
    static void onGroupPasswordChange(Tox* tox, uint32_t groupId,
                                      const uint8_t* password, size_t length, void* vCore);
    static void onGroupPrivateMessage(Tox* tox, uint32_t groupId, uint32_t peerNumber,
                                      Tox_Message_Type messageType, const uint8_t* message,
                                      size_t messageLength, uint32_t messageId, void* vCore);
    static void onGroupCustomPacket(Tox* tox, uint32_t groupId, uint32_t peerId,
                                    const uint8_t* data, size_t length, void* vCore);
    static void onGroupSelfJoin(Tox* tox, uint32_t groupId, void* vCore);
    static void onGroupJoinFail(Tox* tox, uint32_t groupId, Tox_Group_Join_Fail failType,
                                void* vCore);
    static void onGroupModeration(Tox* tox, uint32_t groupId, uint32_t sourcePeerId,
                                  uint32_t targetPeerId, Tox_Group_Mod_Event modEvent,
                                  void* vCore);

    static void onReadReceiptCallback(Tox* tox, uint32_t friendId, uint32_t receipt, void* core);

    uint32_t sendConferenceMessageWithType(int groupId, const QString& message, Tox_Message_Type type);
    bool checkConnection();
    void resumeBrokenFiles(uint32_t friendId);

    void makeTox(QByteArray savedata, ICoreSettings* s);
    void loadFriends();
    void loadGroups();
    // 换底层实例后重新登记已存在的群（只做健康监控登记，不发信号，避免界面出现重复群）
    void reregisterExistingGroups();
    void bootstrapDht();

    // 【自定义】NGC 群应用层持久化：toxcore 重启还原不可靠，
    // 本地记录群 chat_id+群名，启动时对未还原群按 chat_id 重新加入。
    void persistGroupRecord(uint32_t groupNumber);
    // 对本地记录、但当前未在 tox 群列表里的群，按 chat_id 重新加入。
    // 返回本次实际发起重入的群数，供调用方判断是否还需再试。
    int rejoinRecordedGroups();
    // 网络就绪后执行一次群重入，并安排周期重试，避免启动早期（DHT 未就绪）
    // 调用 tox_group_join 落空导致群永久消失。
    void scheduleGroupRejoin();
    // 周期重试：对仍未回到群列表的本地记录群再次发起重入，直到全部回归或达上限。
    void retryGroupRejoin();
    // 【自定义】主动触发群成员列表刷新（onGroupSelfJoin 后延迟调用，避免成员名单不完整）

    void checkLastOnline(uint32_t friendId);

    QString getFriendRequestErrorMessage(const ToxId& friendId, const QString& message) const;
    static void registerCallbacks(Tox* tox);

public:
    // NGC 群聊辅助方法（供群信息页等只读调用）
    bool isGroupFounder(uint32_t groupId) const;
    bool isGroupModerator(uint32_t groupId) const;
    Tox_Group_Role getGroupSelfRole(uint32_t groupId) const;
    Tox_Group_Role getGroupPeerRole(uint32_t groupId, uint32_t peerNumber) const;
    uint32_t getConferencePeerNumber(uint32_t groupId, const ToxPk& pk) const;

    // ===== 群连接健康检查 =====
    /// 让指定群纳入掉线自动重连的监控范围
    void watchGroupConnection(uint32_t groupId);
    /// 群退群/解散后移出监控
    void unwatchGroupConnection(uint32_t groupId);

    // 主动广播一次群成员表刷新信号（踢人/改角色后本地界面需要立刻同步）
    void emitPeerlistRefresh(uint32_t groupId);

    // 【自定义】群连接健康检查：定时问协议层"群还连着吗"，断了自动重连
    Group::HealthMonitor* groupHealthMonitor = nullptr;

    // 【自定义】启动期群重入监控：网络就绪后按 chat_id 重入未还原的本地记录群。
    // 因 toxcore 对"从未连上的群"会在保存时整段丢弃（gc_save_pack_group 在
    // numpeers==0 时直接返回），重入必须在网络可用时进行并反复重试，
    // 否则群每次重启都会从存档里消失，只能靠他人重新邀请。
    QTimer* groupRejoinTimer = nullptr;
    // 网络首次就绪后是否已做过一次全量重入（早于就绪的 rejoin 必失败，故延后）
    bool groupRejoinNetworkReady = false;
    // 周期重试次数上限，防止无效群永久占用定时器
    int groupRejoinRetryCount = 0;
    // 群重入守卫：每群每会话限次，失败即收手，避免反复 join 导致群编号漂移
    Group::RejoinGuard groupRejoinGuard;

    // ===== NGC 群组原生管理封装 =====
    // 只做"调用 toxcore 原生接口 + 错误码转文字"，不含任何策略判断。
    // 策略与流程（能不能踢、踢完怎么刷新界面）一律在 src/core/group/ 组件里。
    bool kickGroupPeer(uint32_t groupId, uint32_t peerNumber, QString* errorMessage = nullptr);
    bool setGroupPeerRole(uint32_t groupId, uint32_t peerNumber, Tox_Group_Role role,
                          QString* errorMessage = nullptr);
    bool setGroupPassword(uint32_t groupId, const QString& password,
                          QString* errorMessage = nullptr);
    bool setGroupPeerLimit(uint32_t groupId, uint16_t peerLimit, QString* errorMessage = nullptr);
    bool setGroupTopicLockEnabled(uint32_t groupId, bool enabled,
                                  QString* errorMessage = nullptr);
    bool reconnectGroup(uint32_t groupId, QString* errorMessage = nullptr);
    /// 查询群当前是否仍连着（用于断线健康检查）
    bool isGroupConnected(uint32_t groupId) const;

    // ===== 成员表收敛等待所需（供 Group::PeerSync 调用） =====
    /// 群是否已连上（成员表有意义的前提）
    bool isGroupPeerConnectedForSync(uint32_t groupId);
    /// 把掉线期间暂存的消息冲出去
    void flushPendingGroupMessagesForSync(uint32_t groupId);
    /// 群内私聊：发给群内指定成员，仅对方可见
    bool sendGroupPrivateMessage(uint32_t groupId, uint32_t peerNumber, const QString& content,
                                 bool isAction, QString* errorMessage = nullptr);
    uint16_t getGroupPeerLimit(uint32_t groupId) const;
    bool getGroupTopicLockEnabled(uint32_t groupId) const;

private slots:
    void process();
    void onStarted();

private:
    struct ToxDeleter
    {
        void operator()(Tox* tox_)
        {
            tox_kill(tox_);
        }
    };
/* Using the now commented out statements in checkConnection(), I watched how
 * many ticks disconnects-after-initial-connect lasted. Out of roughly 15 trials,
 * 5 disconnected; 4 were DCd for less than 20 ticks, while the 5th was ~50 ticks.
 * So I set the tolerance here at 25, and initial DCs should be very rare now.
 * This should be able to go to 50 or 100 without affecting legitimate disconnects'
 * downtime, but lets be conservative for now. Edit: now ~~40~~ 30.
 */
#define CORE_DISCONNECT_TOLERANCE 30

    using ToxPtr = std::unique_ptr<Tox, ToxDeleter>;
    ToxPtr tox;

    std::unique_ptr<CoreFile> file;
    CoreAV* av = nullptr;
    QTimer* toxTimer = nullptr;
    // recursive, since we might call our own functions
    mutable QRecursiveMutex coreLoopLock;

    std::unique_ptr<QThread> coreThread;
    const IBootstrapListGenerator& bootstrapListGenerator;
    const ICoreSettings& settings;
    bool isConnected = false;
    int tolerance = CORE_DISCONNECT_TOLERANCE;
    std::atomic<qint64> lastIterationTime{0};
    qint64 lastFriendDiscoveryBootstrapMs = 0;
    int friendDiscoveryBootstrapCount = 0;
    bool hasAnyOnlineFriend() const;

    /* 【性能修复】bootstrap 主机名异步解析缓存：
     * tox_bootstrap 传主机名时 toxcore 内部做同步 DNS(getaddrinfo)，一次失败可达数秒，
     * 期间 Core 线程持 coreLoopLock，UI 取锁调用被一起拖死（实测 GUI 冻结 9.7s）。
     * 这里把主机名解析改成异步（QHostInfo），解析完成拿到 IP 后再真正 tox_bootstrap。
     * host -> 解析出的 IP（空串表示解析失败，短期内不再试）
     */
    QHash<QString, QString> resolvedBootstrapHosts;
    /* 正在解析中的 host，避免同一周期重复发起 lookup */
    QSet<QString> resolvingBootstrapHosts;
    /* host 上次解析失败的时间戳（防止解析失败后无限重试刷 DNS） */
    QHash<QString, qint64> failedBootstrapHosts;
    /* 本轮待异步解析的 host 队列 + 游标（在途解析完成时继续铺开） */
    QStringList bootstrapPendingHosts;
    int bootstrapPendingHostIndex = 0;
    int bootstrapLookupsInFlight = 0;
    /* 在并发上限内发起新的域名解析，返回本次发起数量 */
    int pumpBootstrapLookups();
    /* 【性能修复】hostname 异步解析完成后的引导回填：把解析结果转成 IP 再真实引导
     * 解析成功：缓存 IP 并对同 host 的所有节点调用 bootstrapServerWithIp；失败则仅记录时间戳。
     */
    void onBootstrapHostResolved(const QString& host, const QHostInfo& info);
    /* 用指定 IP 调用 tox_bootstrap/tox_add_tcp_relay（不解析域名，绝不阻塞） */
    void bootstrapServerWithIp(const DhtServer& dhtServer, const QByteArray& ipAddress);

    mutable QMutex pendingRepliesMutex;
    std::map<uint32_t, std::deque<std::pair<QString, QString>>> pendingReplies; /* 挂起的回复元数据(FIFO) */
    std::map<uint32_t, std::vector<QByteArray>> pendingCustomFrames; /* 离线/排队时缓存的好友无损控制帧 */
    bool sendFriendLosslessFrame(uint32_t friendId, const QByteArray& frame, bool* shouldRequeue = nullptr);
    void drainQueuedCustomFrames(uint32_t friendId);
    void flushPendingCustomFramesOnline();
    void dispatchFriendControlFrame(uint32_t friendId, const FriendControlProtocol::DecodedFrame& frame,
                                    int sourceType);
    void pushPendingReply(uint32_t friendId, const QString& replyToId, const QString& replyContent);
    /* 群聊挂起的引用元数据，键：群编号<<32 | 成员编号 */
    std::map<uint64_t, std::pair<QString, QString>> pendingConferenceReplies;

    // 【消息缓存修复】群组未连接时缓存消息，连接后自动发送
    struct PendingGroupMessage {
        int groupId;
        QString message;
        Tox_Message_Type type;
        // 群编号可能被复用，缓存发送只能按持久群身份重新绑定。
        ConferenceId chatId;
    };
    std::vector<PendingGroupMessage> pendingGroupMessages;
    void flushPendingGroupMessages(uint32_t groupId);
    bool isGroupPeerConnected(int groupId);

    /* 【自定义·退出原因透传】群成员"编号→公钥"快照，最近一次成员表枚举时建立、入群回调时补记。
     * 退出回调发生时该成员已被 toxcore 移出名单、编号已失效（直接查会查到错位的别人），
     * 只有靠这份快照才能认出退出者是谁；查不到就按"无法识别"兜底（保留为离线成员）。
     * mutable：枚举查询是 const 方法，在其内刷新这份缓存（读写都在 coreLoopLock 保护下）。 */
    mutable QHash<uint32_t, QHash<uint32_t, ToxPk>> groupPeerPkByPeerId;
    /* 在 coreLoopLock 保护下按快照查退出者公钥，查不到返回空公钥 */
    ToxPk lookupGroupPeerPk(uint32_t groupId, uint32_t peerId) const;
    struct PendingGroupJoin {
        qint64 startedAt;
        qint64 attemptStartedAt;
        uint32_t friendId;
        QByteArray cookie;
        QString password;
        int attempts;
    };
    QHash<uint32_t, PendingGroupJoin> pendingGroupJoins;
    // 通信库退群是延迟释放，旧槽不能被误认作已连接的群。
    QSet<uint32_t> retiringGroupJoins;
    void failGroupJoin(uint32_t groupId, const QString& reason);
    // 真正退群的会话公钥不允许被滞后的名单重新加入；新入群回调解除。
    void forgetGroupPeer(uint32_t groupId, const ToxPk& peer, const QString& name = {});
    QHash<uint32_t, QSet<ToxPk>> departedGroupPeers;
    QHash<uint32_t, QHash<ToxPk, ToxPk>> groupProfileClaims;
    QHash<uint32_t, QHash<ToxPk, ToxPk>> groupProfileBindings;
    QHash<ToxPk, ToxPk> verifiedGroupIdentities;
    Group::MemberProfilePackets memberAvatarPackets;
    QHash<ToxPk, QByteArray> memberAvatarHashes;
    QByteArray localMemberAvatar;
    QHash<uint32_t, qint64> lastMemberProfileSent;
    QHash<uint32_t, qint64> lastMemberProfileHelloAt;
    QHash<uint32_t, qint64> lastMemberProfileRequested;
    QSet<uint32_t> memberProfileRequestsPending;
    QSet<uint32_t> memberProfileRepliesPending;
    qint64 lastMemberProfileSweep = 0;
    quint64 memberAvatarGeneration = 0;
    void acceptGroupProfileBinding(uint32_t friendId, const QByteArray& body);
    static void onFriendLosslessPacket(Tox* tox, uint32_t friendId, const uint8_t* data,
                                       size_t length, void* core);
    void verifyGroupProfileBinding(uint32_t groupId, const ToxPk& peer);
    void publishGroupMemberProfile(uint32_t groupId);
    QByteArray groupMemberHello() const;
    void sendGroupProfilePacket(uint32_t groupId, const ConferenceId& id, const QByteArray& packet,
                                quint64 generation, int retries = 4);
    void sendGroupProfileBinding(uint32_t friendId, uint32_t groupId);
    void checkPendingGroupJoins();

    // 【邀请补发】NGC 群邀请发布后在本地保留待重发记录，
    // 直到好友真正入群或达到重试上限；好友上线/链路抖动后自动补发
    struct PendingGroupInvite {
        uint32_t friendId;
        int groupId;
        int attempts;
        /// 首次入队时间，用来给长期送不出去的邀请兜底收手，避免无限堆积
        ///
        /// 【不要加默认值】曾因给了 `= 0` 默认值，使新增字段时的漏初始化
        /// 编译照过、运行期恒为 0，导致"邀请超期"判据永远成立、补发机制整体失效。
        /// 去掉默认值后，任何漏初始化都会直接编译报错。
        qint64 queuedAtMs;
    };
    std::vector<PendingGroupInvite> pendingGroupInvites;
    void flushPendingGroupInvites();
public:
    ToxPk resolveGroupMemberIdentity(const ToxPk& peer) const override;
    void setGroupMemberAvatar(const QByteArray& avatar);
    void requestGroupMemberProfiles(uint32_t groupId);

private:
    friend class TestCore;
};
