/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "chat.h"

#include "src/core/chatid.h"
#include "src/core/conferenceid.h"
#include "src/core/icoreconferencequery.h"
#include "src/core/icoreidhandler.h"
#include "src/core/toxpk.h"

#include <QMap>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QHash>

class FriendList;

class Conference : public Chat
{
    Q_OBJECT
public:
    Conference(int conferenceId_, ConferenceId persistentConferenceId, QString name,
               QString selfName_, ICoreConferenceQuery& conferenceQuery_,
               ICoreIdHandler& idHandler_, FriendList& friendList);
    uint32_t getId() const override;

    /**
     * @brief 更新本对象对应的 tox 群编号
     *
     * 【修复·群消息单向可达】toxcore 的群编号是进程内的临时值，掉线重连重新入群后会变。
     * 本对象原先只在构造时记住一次编号，之后永不更新，而**发消息用的正是这个编号**
     * （见 ConferenceMessageDispatcher::sendMessage）。于是重连后界面显示的还是旧群，
     * 消息却发进了旧编号对应的群，对方自然收不到。
     *
     * 接收方向之所以看不出问题，是因为它有两条兜底路径（按 id2Key 查、按编号遍历查），
     * 而发送方向只有 getId() 一条 —— 这正是"能收不能发"这种单向故障的成因。
     */
    void updateConferenceNumber(uint32_t num) { toxConferenceNum = num; }
    const ConferenceId& getPersistentId() const override;
    int getPeersCount() const;
    // 【自定义】查询 toxcore 层的真实群成员数（含自己在内），
    // 不依赖 peerDisplayNames 缓存，避免名单不完整时误判"群只有自己"而禁止发消息
    int getRealPeersCount() const;
    void regeneratePeerList();
    // 【自定义·退出原因透传】确认真退出（主动退群/被踢）的成员立即移出名单：
    // 从全集/在线/离线/可枚举四份表里一并清掉，随后的名单重建不会把它加回来
    void removePeer(const ToxPk& pk);
    // 已知成员全集 = 当前在线成员 + 掉线但仍算成员的离线成员（供成员表、@弹窗等统一遍历）
    const QMap<ToxPk, QString>& getPeerList() const;
    bool peerHasNickname(ToxPk pk);
    // 离线成员 = 全集减去在线成员（与 getOnlinePeersCount 互补，人数始终对得上）
    const QMap<ToxPk, QString>& getOfflinePeerList() const;
    // 【自定义】在线/离线人数与单成员在线状态：均以 toxcore 连接状态为准（权威来源）
    int getOnlinePeersCount() const;
    int getOfflinePeersCount() const;
    bool isPeerOnline(const ToxPk& pk) const;

    void setEventFlag(bool f) override;
    bool getEventFlag() const override;

    // 未读消息计数（侧栏群条目上的数字气泡，与好友条目一致）
    int getUnreadMessages() const;
    void addUnreadMessage();
    void resetUnreadMessages();

    void setMentionedFlag(bool f);
    bool getMentionedFlag() const;

    void updateUsername(ToxPk pk, QString newName);
    // 【自定义】成员离线（从在线列表流失时调用），或成员重新上线时移出离线表
    void markPeerOffline(const ToxPk& pk, const QString& name);
    void markPeerOnline(const ToxPk& pk);
    void setName(const QString& newTitle) override;
    void setAlias(const QString& alias); // <-- 本地别名，仅自己可见，不传播网络
    void setTitle(const QString& author, const QString& newTitle);
    QString getName() const;
    QString getDisplayedName() const override; // <-- 优先返回本地别名，无别名时返回群组标题
    QString getDisplayedName(const ToxPk& contact) const override;
    QString resolveToxPk(const ToxPk& id) const;
    void setSelfName(const QString& name);
    QString getSelfName() const;

    // === 管理员系统 ===
    /** @brief 设置/取消某成员的管理员身份 */
    void setAdmin(const ToxPk& pk, bool isAdmin);
    /** @brief 判断某成员是否是管理员 */
    bool isAdmin(const ToxPk& pk) const;
    /** @brief 获取管理员列表 */
    QSet<ToxPk> getAdminList() const;
    /** @brief 获取管理员数量上限 */
    static constexpr int MAX_ADMINS = 20;
    /** @brief 判断当前用户是否有邀请权限（管理员才有权） */
    bool canInvite(const ToxPk& pk) const;
    /** @brief 由网络回调更新管理员列表 */
    void applyAdminUpdate(const ToxPk& target, bool isAdmin);
    /** @brief 获取自己的公钥（通过 idHandler） */
    ToxPk getSelfPk() const;
    ToxPk getSelfGroupPk() const;

    bool isTyping() const;
    void setTyping(bool active);

signals:
    void typingChanged(bool active);
    void titleChangedByUser(const QString& title);
    void aliasChanged(const ConferenceId& conferenceId, const QString& alias); // <-- 本地别名变更信号，用于持久化保存
    void titleChanged(const QString& author, const QString& title);
    void userJoined(const ToxPk& user, const QString& name);
    void userLeft(const ToxPk& user, const QString& name);
    // 【自定义】成员掉线/重新上线（保留在离线名单，UI 灰显）
    void peerOffline(const ToxPk& pk, const QString& name);
    void peerOnline(const ToxPk& pk, const QString& name);
    void numPeersChanged(int numPeers);
    void peerNameChanged(const ToxPk& peer, const QString& oldName, const QString& newName);
    // === 管理员信号 ===
    /** @brief 管理员列表有变动时发出，需同步 UI */
    void adminListChanged();
    /** @brief 未读事件标志变化（用于侧栏"群组"标签角标刷新） */
    void eventFlagChanged(bool hasNewMessages);
    /** @brief 群未读数变化（用于侧栏群条目气泡刷新） */
    void unreadMessagesChanged(int count);

private:
    ICoreConferenceQuery& conferenceQuery;
    ICoreIdHandler& idHandler;
    QString selfName;
    QString title;   // <-- 群组真正标题（来自网络，所有人共享）
    QString m_alias; // <-- 本地别名，仅自己看到，覆盖 title
    // 当前协议成员表，已退出的成员不再额外保留。
    QMap<ToxPk, QString> peerDisplayNames;
    // 【防卡死】成员表重建重入保护（见 regeneratePeerList）
    bool peerListRebuildInProgress = false;
    // 上一次 toxcore 可枚举成员表快照：用于判定真实进表(join)/出表(leave)并广播信号
    QMap<ToxPk, QString> livePeers;
    // 离线成员 = peerDisplayNames − onlinePeers（每次重建名单时派生，人数统计权威）
    QMap<ToxPk, QString> offlinePeerNames;
    // 在线成员公钥集合（每次重建名单时由 toxcore 连接状态刷新，权威）
    QSet<ToxPk> onlinePeers;
    // 【自定义】在线状态去抖：NGC 无独立心跳，成员连接状态在群安静时会偶发误报离线
    //（同一成员反复"在线→离线→在线"，导致人数乱跳）。这里记录每个成员连续被判离线的
    // 次数，只有连续多次都为离线才真正转为离线；一旦判在线立即清零。以时间换稳定。
    QHash<ToxPk, int> offlineMissStreak;
    bool hasNewMessages;
    bool userWasMentioned;
    int unreadMessages = 0;
    int toxConferenceNum;
    const ConferenceId conferenceId;
    FriendList& friendList;
    // === 管理员系统 ===
    QSet<ToxPk> adminPks;          // 管理员公钥集合
    QStringList toAdminPkStrings() const;  // 辅助：QSet<ToxPk> → QStringList 供持久化
    bool remoteTyping = false; // 临时输入状态，不写入群配置。
};
