/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2013 by Maxim Biro <nurupo.contributions@gmail.com>
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include <QRandomGenerator>
#include "core.h"
#include "src/persistence/errorlogpath.h"
#include "src/persistence/diagnostictimer.h"
#include "group/grouptyping.h"
#include "group/groupvoicepackets.h"
#include "toxruntime.h"
#include "src/core/group/grouphealthmonitor.h"
#include "src/core/group/grouppeerenumerator.h"
#include "src/core/group/grouppeersync.h"

#include "coreav.h"
#include "corefile.h"

#include "src/core/dhtserver.h"
#include "src/core/icoresettings.h"
#include "src/core/toxoptions.h"
#include "src/core/toxstring.h"
#include "src/model/conferenceinvite.h"
#include "src/model/ibootstraplistgenerator.h"
#include "src/model/status.h"
#include "src/net/friendcontrolprotocol.h"
#include "src/net/remotecontrolprotocol.h"
#include "src/net/sharedfileprotocol.h"
#include "src/persistence/groupinfomanager.h"
#include "util/toxcoreerrorparser.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QHostInfo>
#include <QRegularExpression>
#include <QString>
#include <QStringBuilder>
#include <QTimer>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <memory>
#include <random>
#include <tox/tox.h>

const QString Core::TOX_EXT = ".tox";

#define ASSERT_CORE_THREAD assert(QThread::currentThread() == coreThread.get())

namespace {

QList<DhtServer> shuffleBootstrapNodes(QList<DhtServer> bootstrapNodes)
{
    std::mt19937 rng(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    std::shuffle(bootstrapNodes.begin(), bootstrapNodes.end(), rng);
    return bootstrapNodes;
}

/* 取节点实际用于连接的地址：优先 IPv4，IPv6 仅在开启且无 IPv4 时使用 */
QString bootstrapHostFor(const DhtServer& server, bool ipv6Enabled)
{
    if (!server.ipv4.isEmpty()) {
        return server.ipv4;
    }
    if (!server.ipv6.isEmpty() && ipv6Enabled) {
        return server.ipv6;
    }
    return {};
}

/* 单轮引导同时进行的 DNS 查询上限：太高会瞬间向系统解析器打出几十个并发查询，
   太低则 46 个节点铺得太慢。8 个既能快速铺开，又不会把系统 DNS 打满。 */
constexpr int BOOTSTRAP_MAX_INFLIGHT_LOOKUPS = 8;

/* 解析失败后同一 host 的静默期（15 秒，兼顾断网恢复与避免无效刷 DNS） */
constexpr qint64 BOOTSTRAP_DNS_RETRY_MS = 15'000;
/* 已连上部分节点/群中继但单聊好友仍全部离线时，启动初期补引导的间隔与上限 */
constexpr qint64 FRIEND_DISCOVERY_BOOTSTRAP_INTERVAL_MS = 20'000;
constexpr int MAX_FRIEND_DISCOVERY_BOOTSTRAPS = 6;

// 修改版 toxcore 为控制帧保留独立类型；普通文本会被旧客户端显示为乱码。
constexpr auto FRIEND_CONTROL_MESSAGE_TYPE = static_cast<Tox_Message_Type>(2);

} // namespace

Core::Core(QThread* coreThread_, IBootstrapListGenerator& bootstrapListGenerator_,
           const ICoreSettings& settings_)
    : tox(nullptr)
    , toxTimer{new QTimer{this}}
    , coreThread(coreThread_)
    , bootstrapListGenerator(bootstrapListGenerator_)
    , settings(settings_)
{
    assert(toxTimer);
    // need to migrate Settings and History if this changes
    assert(ToxPk::size == tox_public_key_size());
    // NGC 群聊使用 TOX_GROUP_CHAT_ID_SIZE (32 bytes)
    assert(ConferenceId::size == TOX_GROUP_CHAT_ID_SIZE);
    assert(ToxId::size == tox_address_size());
    toxTimer->setSingleShot(true);
    connect(toxTimer, &QTimer::timeout, this, &Core::process);
    connect(coreThread_, &QThread::finished, toxTimer, &QTimer::stop);
}

Core::~Core()
{
    /*
     * First stop the thread to stop the timer and avoid Core emitting callbacks
     * into an already destructed CoreAV.
     */
    // 在所属线程释放健康检查定时器，避免退出时跨线程销毁仍在运行的定时器。
    const auto releaseMonitor = [this] {
        delete groupHealthMonitor;
        groupHealthMonitor = nullptr;
    };
    if (coreThread->isRunning() && QThread::currentThread() != thread())
        QMetaObject::invokeMethod(this, releaseMonitor, Qt::BlockingQueuedConnection);
    else
        releaseMonitor();
    coreThread->exit(0);
    coreThread->wait();

    tox.reset();
}

/**
 * @brief Registers all toxcore callbacks
 * @param tox Tox instance to register the callbacks on
 */
void Core::registerCallbacks(Tox* tox)
{
    ToxRuntime::logLibrary();
    tox_callback_friend_request(tox, onFriendRequest);
    tox_callback_friend_message(tox, onFriendMessage);
    tox_callback_friend_lossless_packet(tox, onFriendLosslessPacket);
    tox_callback_friend_name(tox, onFriendNameChange);
    tox_callback_friend_typing(tox, onFriendTypingChange);
    tox_callback_friend_status_message(tox, onStatusMessageChanged);
    tox_callback_friend_status(tox, onUserStatusChanged);
    tox_callback_friend_connection_status(tox, onConnectionStatusChanged);
    tox_callback_friend_read_receipt(tox, onReadReceiptCallback);
    // NGC 群聊回调
    tox_callback_group_invite(tox, onGroupInvite);
    tox_callback_group_message(tox, onGroupMessage);
    tox_callback_group_peer_join(tox, onGroupPeerJoin);
    tox_callback_group_peer_exit(tox, onGroupPeerExit);
    tox_callback_group_peer_name(tox, onGroupPeerNameChange);
    tox_callback_group_topic(tox, onGroupTopicChange);
    tox_callback_group_password(tox, onGroupPasswordChange);
    tox_callback_group_custom_packet(tox, onGroupCustomPacket);
    tox_callback_group_custom_private_packet(tox, onGroupCustomPacket);
    tox_callback_group_self_join(tox, onGroupSelfJoin);
    tox_callback_group_join_fail(tox, onGroupJoinFail);
    tox_callback_group_moderation(tox, onGroupModeration);
    // 【新增】群内私聊接收（仅群内指定成员可见）
    tox_callback_group_private_message(tox, onGroupPrivateMessage);
}

/**
 * @brief Factory method for the Core object
 * @param savedata empty if new profile or saved data else
 * @param settings Settings specific to Core
 * @return nullptr or a Core object ready to start
 */
std::pair<ToxCorePtr, Core::ToxCoreErrors> Core::makeToxCore(const QByteArray& savedata,
                                                             const ICoreSettings& settings,
                                                             IBootstrapListGenerator& bootstrapNodes)
{
    auto* thread = new QThread();
    thread->setObjectName("qTox Core");

    QtoxDiagnosticTimer initTimer(QStringLiteral("通信实例"));
    auto toxOptions = ToxOptions::makeToxOptions(savedata, settings);
    initTimer.stage(QStringLiteral("准备连接参数"));
    if (toxOptions == nullptr) {
        qCritical() << "Could not allocate ToxOptions data structure";
        return {nullptr, ToxCoreErrors::ERROR_ALLOC};
    }

    ToxCorePtr core(new Core(thread, bootstrapNodes, settings));

    Tox_Err_New tox_err;
    core->tox = ToxPtr(tox_new(toxOptions->get(), &tox_err));
    initTimer.stage(QStringLiteral("恢复协议状态"));

    switch (tox_err) {
    case TOX_ERR_NEW_OK:
        break;

    case TOX_ERR_NEW_LOAD_BAD_FORMAT:
        qCritical() << "Failed to parse Tox save data";
        return {nullptr, ToxCoreErrors::INVALID_SAVE};

    case TOX_ERR_NEW_PORT_ALLOC:
        if (toxOptions->getIPv6Enabled()) {
            toxOptions->setIPv6Enabled(false);
            core->tox = ToxPtr(tox_new(toxOptions->get(), &tox_err));
            if (tox_err == TOX_ERR_NEW_OK) {
                qWarning() << "Core failed to start with IPv6, falling back to IPv4. LAN discovery "
                              "may not work properly.";
                break;
            }
        }

        qCritical() << "Can't to bind the port";
        return {nullptr, ToxCoreErrors::FAILED_TO_START};

    case TOX_ERR_NEW_PROXY_BAD_HOST:
    case TOX_ERR_NEW_PROXY_BAD_PORT:
    case TOX_ERR_NEW_PROXY_BAD_TYPE:
        qCritical() << "Bad proxy, error code:" << tox_err;
        return {nullptr, ToxCoreErrors::BAD_PROXY};

    case TOX_ERR_NEW_PROXY_NOT_FOUND:
        qCritical() << "Proxy not found";
        return {nullptr, ToxCoreErrors::BAD_PROXY};

    case TOX_ERR_NEW_LOAD_ENCRYPTED:
        qCritical() << "Attempted to load encrypted Tox save data";
        return {nullptr, ToxCoreErrors::INVALID_SAVE};

    case TOX_ERR_NEW_MALLOC:
        qCritical() << "Memory allocation failed";
        return {nullptr, ToxCoreErrors::ERROR_ALLOC};

    case TOX_ERR_NEW_NULL:
        qCritical() << "A parameter was null";
        return {nullptr, ToxCoreErrors::FAILED_TO_START};

    default:
        qCritical() << "Toxcore failed to start, unknown error code:" << tox_err;
        return {nullptr, ToxCoreErrors::FAILED_TO_START};
    }

    // tox should be valid by now
    assert(core->tox != nullptr);

    // create CoreFile
    core->file = CoreFile::makeCoreFile(core.get(), core->tox.get(), core->coreLoopLock);
    initTimer.stage(QStringLiteral("恢复待传输文件"));
    if (!core->file) {
        qCritical() << "CoreFile failed to start";
        return {nullptr, ToxCoreErrors::FAILED_TO_START};
    }

    registerCallbacks(core->tox.get());
    initTimer.stage(QStringLiteral("注册通信回调"));

    // connect the thread with the Core
    connect(thread, &QThread::started, core.get(), &Core::onStarted);
    core->moveToThread(thread);

    // when leaving this function 'core' should be ready for it's start() action or
    // a nullptr
    return {std::move(core), ToxCoreErrors::OK};
}

void Core::onStarted()
{
    ASSERT_CORE_THREAD;

    // One time initialization stuff
    const QString name = getUsername();
    if (!name.isEmpty()) {
        emit usernameSet(name);
    }

    const QString msg = getStatusMessage();
    if (!msg.isEmpty()) {
        emit statusMessageSet(msg);
    }

    const ToxId id = getSelfId();
    // Id comes from toxcore, must be valid
    assert(id.isValid());
    emit idSet(id);

    loadFriends();
    loadGroups();

    qDebug() << "[NetDiag] Core::onStarted 完成，开始 process() 引导网络连接";
    process(); // starts its own timer

    // 【关键修复】群重入延后到网络就绪后执行并周期重试
    scheduleGroupRejoin();
}

/**
 * @brief 按当前设置重建底层 Tox 实例，让代理等连接设置立即生效
 * @note 只能在 Core 线程执行。重建流程：
 *   1. 停掉迭代定时器，避免重建过程中 tox_iterate 碰到正在替换的实例
 *   2. 取当前存档（好友/群/密钥都要保留）
 *   3. 用新设置创建新实例（旧实例还在，新实例 UDP 端口随机分配，不会冲突；
 *      先建后换的好处是失败时什么都没被破坏，可以直接恢复）
 *   4. 摘掉音视频引擎并销毁旧实例，再把音视频引擎挂到新实例上
 *   5. 重新引导网络、重入群聊、恢复迭代
 */
void Core::reloadToxInstance()
{
    ASSERT_CORE_THREAD;

    qDebug() << "[ProxyApply] 开始重建底层 Tox 实例";

    // 1. 暂停迭代
    if (toxTimer != nullptr) {
        toxTimer->stop();
    }

    // 2. 取存档
    const QByteArray saveData = getToxSaveData();

    // 3. 用新设置创建新实例
    auto toxOptions = ToxOptions::makeToxOptions(saveData, settings);
    if (!toxOptions) {
        qCritical() << "[ProxyApply] 无法构建 Tox 参数";
        emit toxReloaded(false, tr("无法构建连接参数"));
        process(); // 恢复迭代
        return;
    }

    Tox_Err_New newErr = TOX_ERR_NEW_OK;
    Tox* newTox = tox_new(toxOptions->get(), &newErr);
    if (newErr != TOX_ERR_NEW_OK) {
        QString reason;
        switch (newErr) {
        case TOX_ERR_NEW_PROXY_BAD_HOST:
        case TOX_ERR_NEW_PROXY_BAD_PORT:
        case TOX_ERR_NEW_PROXY_BAD_TYPE:
            reason = tr("代理设置无效");
            break;
        case TOX_ERR_NEW_PROXY_NOT_FOUND:
            reason = tr("无法连接到代理服务器");
            break;
        case TOX_ERR_NEW_PORT_ALLOC:
            reason = tr("无法分配网络端口");
            break;
        case TOX_ERR_NEW_LOAD_BAD_FORMAT:
            reason = tr("本地数据损坏，无法读取");
            break;
        default:
            reason = tr("未知错误（%1）").arg(static_cast<int>(newErr));
            break;
        }
        qCritical() << "[ProxyApply] 新建 Tox 实例失败，错误码:" << static_cast<int>(newErr);
        emit toxReloaded(false, reason);
        process(); // 恢复迭代，旧实例继续工作
        return;
    }

    // 4. 摘掉音视频引擎（必须先于旧实例销毁）
    if (av != nullptr) {
        av->detachTox();
    }

    // 5. 换实例
    {
        const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
        Tox* oldTox = tox.release();
        tox.reset(newTox);
        registerCallbacks(tox.get());
        file->setTox(tox.get());
        // 换实例后群成员编号会重新分配，旧编号→公钥的快照必须作废，否则会张冠李戴
        groupPeerPkByPeerId.clear();
        // 旧实例已无任何引用，安全销毁
        tox_kill(oldTox);
    }

    // 6. 音视频引擎挂到新实例上
    if (av != nullptr) {
        if (!av->attachTox(tox.get())) {
            qWarning() << "[ProxyApply] 音视频引擎重建失败，通话功能暂不可用";
        }
    }

    // 7. 通知上层用新代理去拉节点列表（节点列表更新器在界面线程，必须由它自己改代理）
    emit proxyApplied(static_cast<int>(settings.getProxyType()), settings.getProxyAddr(),
                      settings.getProxyPort());

    // 8. 重新引导网络
    bootstrapDht();
    tolerance = CORE_DISCONNECT_TOLERANCE;
    lastFriendDiscoveryBootstrapMs = QDateTime::currentMSecsSinceEpoch();
    friendDiscoveryBootstrapCount = 0;

    // 8.1 重新登记已存在的群（界面上的群模型不动，只补健康监控）
    reregisterExistingGroups();

    // 9. 群重入：旧定时器要先清掉（scheduleGroupRejoin 内部断言定时器为空）
    if (groupRejoinTimer != nullptr) {
        groupRejoinTimer->stop();
        groupRejoinTimer->deleteLater();
        groupRejoinTimer = nullptr;
    }
    groupRejoinNetworkReady = false;
    groupRejoinRetryCount = 0;
    scheduleGroupRejoin();

    // 10. 恢复迭代
    process();

    qDebug() << "[ProxyApply] 底层 Tox 实例重建完成";
    emit toxReloaded(true, tr("新的连接设置已生效"));
}

/**
 * @brief Starts toxcore and it's event loop, can be called from any thread
 */
void Core::start()
{
    coreThread->start();
}

const CoreAV* Core::getAv() const
{
    return av;
}

CoreAV* Core::getAv()
{
    return av;
}

void Core::setAv(CoreAV* coreAv)
{
    av = coreAv;
}

CoreFile* Core::getCoreFile() const
{
    return file.get();
}

Tox* Core::getTox() const
{
    return tox.get();
}

QRecursiveMutex& Core::getCoreLoopLock() const
{
    return coreLoopLock;
}

/**
 * @brief Processes toxcore events and ensure we stay connected, called by its own timer
 */
void Core::process()
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    ASSERT_CORE_THREAD;

    tox_iterate(tox.get(), this);
    checkPendingGroupJoins();

    // 【消息缓存修复】周期性尝试发送缓存的群消息（每 3 秒检查一次）
    if (!pendingGroupMessages.empty()) {
        static qint64 lastFlushAttempt = 0;
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastFlushAttempt > 3000) {
            lastFlushAttempt = now;
            // 遍历所有有缓存消息的群组
            QSet<int> pendingGroupIds;
            for (const auto& msg : pendingGroupMessages) {
                pendingGroupIds.insert(msg.groupId);
            }
            for (int gid : pendingGroupIds) {
                if (isGroupPeerConnected(gid)) {
                    qDebug() << "[GrpSend] periodic flush for grp=" << gid;
                    flushPendingGroupMessages(gid);
                }
            }
        }
    }

    // 【邀请补发】定期重试未送达的群邀请（内部 4 秒节流；队列空时直接跳过）
    if (!pendingGroupInvites.empty()) {
        flushPendingGroupInvites();
    }

    if (!pendingCustomFrames.empty()) {
        flushPendingCustomFramesOnline();
    }

#ifdef DEBUG
    // we want to see the debug messages immediately
    fflush(stdout);
#endif

    // TODO(sudden6): recheck if this is still necessary
    if (checkConnection()) {
        tolerance = CORE_DISCONNECT_TOLERANCE;
        // 若已连上群中继或单个节点但单聊好友仍全部离线，在启动初期温和补一次引导，
        // 避免仅连上单条弱中继后就停止补充 DHT/TCP 中继节点，导致单聊久久不上线。
        if (friendDiscoveryBootstrapCount < MAX_FRIEND_DISCOVERY_BOOTSTRAPS
            && tox_self_get_friend_list_size(tox.get()) > 0 && !hasAnyOnlineFriend()) {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if (nowMs - lastFriendDiscoveryBootstrapMs >= FRIEND_DISCOVERY_BOOTSTRAP_INTERVAL_MS) {
                lastFriendDiscoveryBootstrapMs = nowMs;
                ++friendDiscoveryBootstrapCount;
                qDebug() << "[NetDiag] 已连通但单聊好友仍全部离线，补充引导第"
                         << friendDiscoveryBootstrapCount << "次";
                bootstrapDht();
            }
        }
    } else if ((--tolerance) == 0) {
        bootstrapDht();
        tolerance = 3 * CORE_DISCONNECT_TOLERANCE;
    }

    lastIterationTime = QDateTime::currentMSecsSinceEpoch();

    const unsigned sleeptime =
        qMin(tox_iteration_interval(tox.get()), getCoreFile()->corefileIterationInterval());
    toxTimer->start(sleeptime);
}

bool Core::hasAnyOnlineFriend() const
{
    ASSERT_CORE_THREAD;
    const size_t friendCount = tox_self_get_friend_list_size(tox.get());
    if (friendCount == 0) {
        return false;
    }
    std::vector<uint32_t> friendIds(friendCount);
    tox_self_get_friend_list(tox.get(), friendIds.data());
    for (const uint32_t friendId : friendIds) {
        if (tox_friend_get_connection_status(tox.get(), friendId, nullptr) != TOX_CONNECTION_NONE) {
            return true;
        }
    }
    return false;
}

bool Core::checkConnection()
{
    ASSERT_CORE_THREAD;
    auto selfConnection = tox_self_get_connection_status(tox.get());
    const char* connectionName = "unknown";
    bool toxConnected = false;
    switch (selfConnection) {
    case TOX_CONNECTION_NONE:
        toxConnected = false;
        break;
    case TOX_CONNECTION_TCP:
        toxConnected = true;
        connectionName = "a TCP relay";
        break;
    case TOX_CONNECTION_UDP:
        toxConnected = true;
        connectionName = "the UDP DHT";
        break;
    default:
        qWarning() << "tox_self_get_connection_status returned unknown enum!";
        break;
    }

    if (toxConnected && !isConnected) {
        qDebug() << "Connected to" << connectionName;
        emit connected();
    } else if (!toxConnected && isConnected) {
        qDebug() << "Disconnected from the DHT";
        emit disconnected();
    } else if (!toxConnected && !isConnected) {
        // 【自定义诊断】持续断线时周期性输出诊断信息，帮助排查 Debian 灰色指示灯问题
        // （性能）原每隔 ~2s 一条，太刷屏且加剧磁盘 I/O；改 ~每 24s 一条
        static int disconnectLogCounter = 0;
        if (++disconnectLogCounter % 360 == 1) {
            const auto friendCount = tox_self_get_friend_list_size(tox.get());
            // 【日志精简】离线时长属于网络诊断，默认不写盘（需要时设 QTOX_DIAG_LOG=1）。
            qDebug() << "[NetDiag] 仍未连接，已持续约" << (disconnectLogCounter * 5) << "秒"
                     << " 好友数=" << friendCount;
        }
    }

    isConnected = toxConnected;

    // 发送当前连接类型（0=断开, 1=UDP, 2=TCP中继）
    int connType = 0;
    if (toxConnected) {
        connType = (selfConnection == TOX_CONNECTION_UDP) ? 1 : 2;
    }
    emit connectionTypeChanged(connType);

    return toxConnected;
}

/**
 * @brief Connects us to the Tox network
 */
void Core::bootstrapDht()
{
    ASSERT_CORE_THREAD;


    const auto shuffledBootstrapNodes =
        shuffleBootstrapNodes(bootstrapListGenerator.getBootstrapNodes());
    if (shuffledBootstrapNodes.empty()) {
        qWarning() << "No bootstrap node list";
        return;
    }

    qDebug() << "[NetDiag] bootstrapDht: 开始引导，节点数=" << shuffledBootstrapNodes.size();

    // 【性能修复】绝不再把主机名交给 tox_bootstrap/tox_add_tcp_relay：
    // toxcore 收到域名会在当前线程同步做 getaddrinfo，单个节点 DNS 失败即可阻塞数秒
    // （实测一轮 46 节点 = 9.7s）。而 bootstrapDht 运行期间 Core 线程持有 coreLoopLock，
    // UI 侧任何取锁调用（好友列表、头像、消息收发）都被一起拖住，
    // 表现为进入主界面时 GUI 事件循环整段冻结（实测阻塞 9717ms，与本函数耗时一一对应）。
    // 现在：字面量 IP / 已缓存 IP 立即引导；主机名交给 QHostInfo 异步解析，
    // 解析完成后由 onBootstrapHostResolved 用 IP 回填引导，全程不阻塞 Core 线程。
    QElapsedTimer netTimer;
    netTimer.start();

    const bool ipv6Enabled = settings.getEnableIPv6();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    bootstrapPendingHosts.clear();
    bootstrapPendingHostIndex = 0;

    int directCount = 0;

    for (const auto& dhtServer : shuffledBootstrapNodes) {
        const QString nodeHost = bootstrapHostFor(dhtServer, ipv6Enabled);
        if (nodeHost.isEmpty()) {
            continue;
        }

        QHostAddress probeAddr;
        if (probeAddr.setAddress(nodeHost)) {
            ++directCount;
            bootstrapServerWithIp(dhtServer, nodeHost.toLatin1());
            continue;
        }

        const auto cached = resolvedBootstrapHosts.constFind(nodeHost);
        if (cached != resolvedBootstrapHosts.constEnd()) {
            ++directCount;
            bootstrapServerWithIp(dhtServer, cached->toLatin1());
            continue;
        }

        if (resolvingBootstrapHosts.contains(nodeHost)) {
            // 正在解析，结果回来时统一回填
            continue;
        }

        const auto failedAt = failedBootstrapHosts.constFind(nodeHost);
        if (failedAt != failedBootstrapHosts.constEnd() && nowMs - failedAt.value() < BOOTSTRAP_DNS_RETRY_MS) {
            // 刚解析失败过，暂不重试
            continue;
        }

        if (!bootstrapPendingHosts.contains(nodeHost)) {
            bootstrapPendingHosts.append(nodeHost);
        }
    }

    const int lookupStarted = pumpBootstrapLookups();

    qDebug().nospace() << "[Net] bootstrapDht 本轮同步引导=" << directCount << " 异步解析=" << lookupStarted
                       << " 待解析=" << (bootstrapPendingHosts.size() - bootstrapPendingHostIndex)
                       << " 在途=" << bootstrapLookupsInFlight << " 耗时=" << netTimer.elapsed() << "ms";
}

/**
 * @brief 在并发上限内尽可能发起新的 DNS 解析，解析完成回调里会继续调用本函数
 * @return 本次新发起的解析数量
 */
int Core::pumpBootstrapLookups()
{
    ASSERT_CORE_THREAD;

    int started = 0;
    while (bootstrapLookupsInFlight < BOOTSTRAP_MAX_INFLIGHT_LOOKUPS
           && bootstrapPendingHostIndex < bootstrapPendingHosts.size()) {
        const QString host = bootstrapPendingHosts.at(bootstrapPendingHostIndex++);
        if (resolvingBootstrapHosts.contains(host) || resolvedBootstrapHosts.contains(host)) {
            continue;
        }

        resolvingBootstrapHosts.insert(host);
        ++bootstrapLookupsInFlight;
        ++started;

        // 回调在 Core 线程（this 作为 context）执行，可安全访问 tox
        QHostInfo::lookupHost(host, this, [this, host](const QHostInfo& info) {
            onBootstrapHostResolved(host, info);
        });
    }

    return started;
}

/**
 * @brief 引导节点域名异步解析完成：缓存 IP 并用 IP 真正引导
 */
void Core::onBootstrapHostResolved(const QString& host, const QHostInfo& info)
{
    ASSERT_CORE_THREAD;

    resolvingBootstrapHosts.remove(host);
    bootstrapLookupsInFlight = qMax(0, bootstrapLookupsInFlight - 1);

    QString ip;
    if (info.error() == QHostInfo::NoError) {
        const auto addresses = info.addresses();
        for (const auto& address : addresses) {
            if (address.protocol() == QAbstractSocket::IPv4Protocol) {
                ip = address.toString();
                break;
            }
        }
        if (ip.isEmpty() && settings.getEnableIPv6()) {
            for (const auto& address : addresses) {
                if (address.protocol() == QAbstractSocket::IPv6Protocol) {
                    ip = address.toString();
                    break;
                }
            }
        }
    }

    if (ip.isEmpty()) {
        failedBootstrapHosts.insert(host, QDateTime::currentMSecsSinceEpoch());
        qWarning().nospace() << "[Net] bootstrap DNS 解析失败 host=" << host << " error=" << info.errorString();
    } else {
        resolvedBootstrapHosts.insert(host, ip);
        qDebug().nospace() << "[Net] bootstrap DNS 解析完成 host=" << host << " ip=" << ip;

        // 同一 host 可能对应多个节点（不同端口/协议），解析成功后一并回填
        const auto nodes = bootstrapListGenerator.getBootstrapNodes();
        for (const auto& dhtServer : nodes) {
            if (bootstrapHostFor(dhtServer, settings.getEnableIPv6()) == host) {
                bootstrapServerWithIp(dhtServer, ip.toLatin1());
            }
        }
    }

    // 腾出并发额度，继续铺开剩下的 host
    pumpBootstrapLookups();
}

/**
 * @brief 用已解析好的 IP 引导单个节点（不解析域名，绝不阻塞）
 */
void Core::bootstrapServerWithIp(const DhtServer& dhtServer, const QByteArray& ipAddress)
{
    ASSERT_CORE_THREAD;

    const ToxPk pk{dhtServer.publicKey};
    qDebug() << "Connecting to bootstrap node" << pk.toString() << "via" << ipAddress.constData();
    const uint8_t* pkPtr = pk.getData();

    Tox_Err_Bootstrap error = TOX_ERR_BOOTSTRAP_OK;
    if (dhtServer.statusUdp) {
        tox_bootstrap(tox.get(), ipAddress.constData(), dhtServer.udpPort, pkPtr, &error);
        PARSE_ERR(error);
    }
    if (dhtServer.statusTcp && !dhtServer.tcpPorts.empty()) {
        const auto tcpPort = dhtServer.tcpPorts[QRandomGenerator::global()->bounded(static_cast<qint32>(dhtServer.tcpPorts.size()))];
        tox_add_tcp_relay(tox.get(), ipAddress.constData(), tcpPort, pkPtr, &error);
        PARSE_ERR(error);
    }
}

void Core::onFriendRequest(Tox* tox, const uint8_t* cFriendPk, const uint8_t* cMessage,
                           size_t cMessageSize, void* core)
{
    std::ignore = tox;
    const ToxPk friendPk(cFriendPk);
    const QString requestMessage = ToxString(cMessage, cMessageSize).getQString();
    qtoxDiagnosticEvent("好友请求", "收到请求", QStringLiteral("关联=%1 附言字节数=%2")
        .arg(qtoxDiagnosticToken(friendPk.getByteArray())).arg(qulonglong(cMessageSize)));
    emit static_cast<Core*>(core)->friendRequestReceived(friendPk, requestMessage);
}

void Core::onFriendMessage(Tox* tox, uint32_t friendId, Tox_Message_Type type,
                           const uint8_t* cMessage, size_t cMessageSize, void* core)
{
    std::ignore = tox;
    Core* self = static_cast<Core*>(core);

    // 兼容旧版客户端控制通道（type=2 与经官方库降级的 type=0 严格格式）；发送侧已全面切到 0xAC 无损包。
    if (type == FRIEND_CONTROL_MESSAGE_TYPE || type == TOX_MESSAGE_TYPE_NORMAL) {
        const QByteArray raw(reinterpret_cast<const char*>(cMessage), static_cast<int>(cMessageSize));
        if (const auto decoded = FriendControlProtocol::decodeLegacyMessageFrame(raw)) {
            self->dispatchFriendControlFrame(friendId, *decoded, int(type));
            return;
        }
    }

    // 损坏或未来版本的控制帧也不能落入正文，更不能触发新的已读回执。
    if (type == FRIEND_CONTROL_MESSAGE_TYPE) {
        ToxRuntime::traceControl("丢弃非法控制帧", friendId, int(type), cMessageSize, -1);
        return;
    }

    // 普通消息
    const bool isAction = (type == TOX_MESSAGE_TYPE_ACTION);
    const QString msg = ToxString(cMessage, cMessageSize).getQString();
    qtoxDiagnosticEvent("单聊", "交付收到的消息", QStringLiteral("好友=%1 字符数=%2 动作消息=%3")
        .arg(friendId).arg(msg.size()).arg(isAction), 2000);
    emit self->friendMessageReceived(friendId, msg, isAction);
}

void Core::onFriendNameChange(Tox* tox, uint32_t friendId, const uint8_t* cName, size_t cNameSize,
                              void* core)
{
    std::ignore = tox;
    const QString newName = ToxString(cName, cNameSize).getQString();
    // no saveRequest, this callback is called on every connection, not just on name change
    emit static_cast<Core*>(core)->friendUsernameChanged(friendId, newName);
}

void Core::onFriendTypingChange(Tox* tox, uint32_t friendId, bool isTyping, void* core)
{
    std::ignore = tox;
    emit static_cast<Core*>(core)->friendTypingChanged(friendId, isTyping);
}

void Core::onStatusMessageChanged(Tox* tox, uint32_t friendId, const uint8_t* cMessage,
                                  size_t cMessageSize, void* core)
{
    std::ignore = tox;
    const QString message = ToxString(cMessage, cMessageSize).getQString();
    // no saveRequest, this callback is called on every connection, not just on name change
    emit static_cast<Core*>(core)->friendStatusMessageChanged(friendId, message);
}

void Core::onUserStatusChanged(Tox* tox, uint32_t friendId, Tox_User_Status userstatus, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    Status::Status status;
    switch (userstatus) {
    case TOX_USER_STATUS_AWAY:
        status = Status::Status::Away;
        break;

    case TOX_USER_STATUS_BUSY:
        status = Status::Status::Busy;
        break;

    default:
        status = Status::Status::Online;
        break;
    }

    // no saveRequest, this callback is called on every connection, not just on name change
    emit core->friendStatusChanged(friendId, status);

    // 好友上线：在核心线程恢复断点续传，不阻塞主线程
    if (status != Status::Status::Offline) {
        CoreFile* coreFile = core->getCoreFile();
        if (coreFile) {
            coreFile->resumeBrokenFiles(friendId);
        }
    }
}

void Core::onConnectionStatusChanged(Tox* tox, uint32_t friendId, Tox_Connection status, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    Status::Status friendStatus = Status::Status::Offline;
    switch (status) {
    case TOX_CONNECTION_NONE:
        friendStatus = Status::Status::Offline;
        qDebug() << "Disconnected from friend" << friendId;
        break;
    case TOX_CONNECTION_TCP:
        friendStatus = Status::Status::Online;
        qDebug() << "Connected to friend" << friendId << "through a TCP relay";
        break;
    case TOX_CONNECTION_UDP:
        friendStatus = Status::Status::Online;
        qDebug() << "Connected to friend" << friendId << "directly with UDP";
        break;
    default:
        qWarning() << "tox_callback_friend_connection_status returned unknown enum!";
        break;
    }

    // 【自定义修改】Online/Offline 都立即 emit：状态灯(好友列表/聊天窗口)在连接建立时立刻变绿，
    // 不再只依赖 onUserStatusChanged（该回调可能延迟或丢失，导致"对方上线很久灯才绿"）。
    // 后续 onUserStatusChanged 会再将其刷新为 Away/Busy/Online 的精确实时状态。
    emit core->friendStatusChanged(friendId, friendStatus);
    // 【自定义】透出原始连接方式（Tox_Connection：0=无 1=TCP中继 2=UDP直连），
    // 供侧栏信号格判断"直连=4格绿 / 中继=2格黄"（状态信号里已把两者都压成 Online，区分不了）
    emit core->friendConnectionTypeChanged(friendId, static_cast<int>(status));
    if (friendStatus == Status::Status::Offline) {
        core->checkLastOnline(friendId);
    }
}

void Core::onGroupInvite(Tox* tox, uint32_t friendId, const uint8_t* inviteData,
                         size_t inviteDataLength, const uint8_t* groupName,
                         size_t groupNameLength, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    const QByteArray data(reinterpret_cast<const char*>(inviteData), inviteDataLength);
    for (const auto& pending : core->pendingGroupJoins) {
        if (!pending.cookie.isEmpty() && pending.cookie.left(TOX_GROUP_CHAT_ID_SIZE)
            == data.left(TOX_GROUP_CHAT_ID_SIZE)) {
            return; // 同一次等待中的补发不重复打扰用户；重启后可再次接收邀请。
        }
    }
    const ConferenceInvite inviteInfo(friendId, TOX_CONFERENCE_TYPE_TEXT, data);
    qtoxDiagnosticEvent("群邀请", "收到邀请", QStringLiteral("好友=%1 邀请字节数=%2")
        .arg(friendId).arg(qulonglong(inviteDataLength)));
    const QString gName = groupNameLength > 0
        ? ToxString(groupName, groupNameLength).getQString()
        : QString();
    qDebug() << "NGC group invite by" << friendId << "group:" << gName
             << "pk:" << core->getFriendPublicKey(friendId).toString().left(16);
    emit core->conferenceInviteReceived(inviteInfo);
}

void Core::onGroupMessage(Tox* tox, uint32_t groupId, uint32_t peerId, Tox_Message_Type type,
                           const uint8_t* cMessage, size_t length, uint32_t messageId, void* vCore)
{
    QtoxDiagnosticScope diagnostic("核心接收群消息", groupId, vCore);
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    const bool isAction = type == TOX_MESSAGE_TYPE_ACTION;
    qtoxDiagnosticTrace("[GroupDiagnostic]", "接收元数据 群=%u 成员=%u 消息编号=%u 字节数=%zu 类型=%d",
                        groupId, peerId, messageId, length, int(type));
    if (core == nullptr || (cMessage == nullptr && length != 0)) {
        qCritical() << "[GroupLifecycle] invalid group message callback" << groupId << peerId;
        return;
    }
    diagnostic.stage("解析消息");
    const QString message = ToxString(cMessage, length).getQString();
    // 【调试日志】群消息接收回调触发
    qDebug().nospace() << "[GrpRecv] self=" << core->getSelfPublicKey().toString().left(8)
                       << " grp=" << groupId
                       << " peer=" << peerId
                       << " type=" << (isAction ? "action" : "text")
                       << " msgId=" << messageId
                       << " len=" << length
                       << " isCtrl=" << message.startsWith(QChar(0x1F));

    // 过滤控制指令（\x1F = Unit Separator，不可打印字符）
    if (message.startsWith(QChar(0x1F))) {
        if (message.startsWith(QStringLiteral("\x1FRECALL\x1F"))) {
            const QString recalledMsgId = message.mid(8);
            emit core->conferenceMessageRecalled(groupId, peerId, recalledMsgId);
            return;
        }
        if (message.startsWith(QStringLiteral("\x1FREPLY\x1F"))) {
            const QString payload = message.mid(8);
            const int sep1 = payload.indexOf(QChar(0x1F));
            if (sep1 > 0) {
                const QString replyToId = payload.left(sep1);
                const QString rest = payload.mid(sep1 + 1);
                const int sep2 = rest.indexOf(QChar(0x1F));
                if (sep2 > 0) {
                    const QString actualMsg = rest.mid(sep2 + 1);
                    // 【消息ID同步修复】reply 路径也使用 hex 格式
                    const QString msgId = QStringLiteral("%1").arg(messageId, 8, 16, QLatin1Char('0')).toUpper();
                    const ToxPk peerPk = core->getConferencePeerPk(groupId, peerId);
                    qtoxDiagnosticEvent("群聊", "交付收到的消息", QStringLiteral("群=%1 成员=%2 消息编号=%3 字符数=%4")
                        .arg(groupId).arg(peerId).arg(msgId).arg(actualMsg.size()), 2000);
                    emit core->conferenceMessageReceived(groupId, peerId, actualMsg, isAction, msgId, peerPk);
                    return;
                }
            }
            return;
        }
        if (message.startsWith(QStringLiteral("\x1FREACT\x1F"))) {
            const QString payload = message.mid(8);
            const int sep = payload.indexOf(QChar(0x1F));
            if (sep > 0) {
                const QString reactMsgId = payload.left(sep);
                const QString reaction = payload.mid(sep + 1);
                emit core->conferenceMessageReacted(groupId, peerId, reactMsgId, reaction);
            }
            return;
        }
        return;  // 未知控制指令，忽略
    }

    // 【消息ID同步修复】接收端使用与发送端一致的 hex 格式 messageId，
    // 确保编辑/撤回时两端 ID 匹配。发送端格式: hex(sentMsgId, 8位) 如 "0000000A"
    const QString msgId = QStringLiteral("%1").arg(messageId, 8, 16, QLatin1Char('0')).toUpper();
    ToxPk peerPk = core->getConferencePeerPk(groupId, peerId);
    // 【群组修复】退群再入群后 peerId 可能临时错位，尝试全量刷新快照再找一次
    if (peerPk.isEmpty() && core && core->tox) {
        auto& snap = core->groupPeerPkByPeerId[groupId];
        snap.clear();
        Group::PeerEnumerator::forEach(core->tox.get(), groupId,
                                       [&snap, &peerPk, peerId](const Group::PeerEnumerator::Peer& peer) {
            if (!peer.hasPublicKey) {
                return;
            }
            snap.insert(peer.peerId, peer.publicKey);
            if (peer.peerId == static_cast<uint32_t>(peerId)) {
                peerPk = peer.publicKey;
            }
        });
        if (peerPk.isEmpty()) {
            peerPk = core->getConferencePeerPk(groupId, peerId);
        }
    }
    diagnostic.stage("作者已解析，准备分发");
    if (peerPk.isEmpty()) {
        qWarning() << "[GroupLifecycle] missing group message author" << groupId << peerId;
        return; // 不允许空身份进入历史和通知链。
    }
    qtoxDiagnosticEvent("群聊", "交付收到的消息", QStringLiteral("群=%1 成员=%2 消息编号=%3 字符数=%4")
        .arg(groupId).arg(peerId).arg(msgId).arg(message.size()), 2000);
    emit core->conferenceMessageReceived(groupId, peerId, message, isAction, msgId, peerPk);
    // 【自定义】群消息触发保存，确保群状态(成员/聊天)随会话持续写入 savedata，避免退出异常时群丢失
    diagnostic.stage("消息已分发，保存群状态");
    emit core->saveRequest();
}

void Core::onGroupPeerJoin(Tox* tox, uint32_t groupId, uint32_t peerId, void* vCore)
{
    std::ignore = tox;
    auto* const core = static_cast<Core*>(vCore);
    qDebug().nospace() << "[NGC-LOG] 成员加入 群" << groupId << " peer" << peerId;
    qDebug().nospace() << "[NGC-LOG][成员加入] 群" << groupId << " 成员" << peerId
                       << " 入群成功";
    // 【NGC-LOG】成员进入即打点（供排错：谁在何时进了群）
    qDebug().nospace() << "[NGC-LOG][成员进入] 群" << groupId << " 成员" << peerId;
    // 【自定义】成员加入后立即缓存其名字（在线时 toxcore 会同步名字）
    if (core->tox) {
        // 【群组修复】退群再入群时强制刷新 peerId->PK 映射，覆盖旧映射
        ToxPk peerPk = core->getConferencePeerPk(groupId, peerId);
        if (peerPk.isEmpty()) {
            // 再试一次直接查询
            std::vector<uint8_t> pkBuf(TOX_GROUP_PEER_PUBLIC_KEY_SIZE);
            Tox_Err_Group_Peer_Query perr = TOX_ERR_GROUP_PEER_QUERY_OK;
            if (tox_group_peer_get_public_key(core->tox.get(), groupId, peerId, pkBuf.data(), &perr)
                && perr == TOX_ERR_GROUP_PEER_QUERY_OK) {
                peerPk = ToxPk{pkBuf.data()};
            }
        }
        if (!peerPk.isEmpty()) {
            // 【退出原因透传】入群时补记"编号→公钥"快照：该编号从此时起有效，
            // 将来退出回调时成员已被移出名单（编号失效），只能靠这份快照认出退出者
            core->departedGroupPeers[groupId].remove(peerPk);
            core->groupPeerPkByPeerId[groupId][peerId] = peerPk;
            qDebug().nospace() << "[GrpLog][JOIN_SNAP] grp=" << groupId << " peerId=" << peerId
                               << " pk=" << peerPk.toString().left(16);
            const QString peerName = core->getConferencePeerName(groupId, peerId);
            GroupInfoManager::getInstance().confirmMemberJoined(core->getSelfPublicKey().toString(),
                core->getConferencePersistentId(groupId), peerPk.toString(), peerName);
            if (!peerName.isEmpty()) {
                GroupInfoManager::getInstance().setMemberName(peerPk.toString(), peerName);
            }
        } else {
            qWarning().nospace() << "[GrpLog][JOIN_SNAP_EMPTY] grp=" << groupId << " peerId=" << peerId;
        }
    }
    // 【自定义修复】新成员入群时，toxcore 不会自动发送当前 topic 给新加入者。
    // 如果本机是群主（Founder），立即重新广播当前 topic，确保新成员拿到正确的群名。
    if (core->tox) {
        Tox_Err_Group_Self_Query selfErr = TOX_ERR_GROUP_SELF_QUERY_OK;
        const Tox_Group_Role selfRole = tox_group_self_get_role(core->tox.get(), groupId, &selfErr);
        if (selfErr == TOX_ERR_GROUP_SELF_QUERY_OK && selfRole == TOX_GROUP_ROLE_FOUNDER) {
            Tox_Err_Group_State_Query topicErr = TOX_ERR_GROUP_STATE_QUERY_OK;
            const size_t topicSize = tox_group_get_topic_size(core->tox.get(), groupId, &topicErr);
            if (topicErr == TOX_ERR_GROUP_STATE_QUERY_OK && topicSize > 0) {
                std::vector<uint8_t> topicBuf(topicSize);
                tox_group_get_topic(core->tox.get(), groupId, topicBuf.data(), &topicErr);
                if (topicErr == TOX_ERR_GROUP_STATE_QUERY_OK) {
                    // 重新设置 topic 以触发广播给新成员
                    Tox_Err_Group_Topic_Set setErr = TOX_ERR_GROUP_TOPIC_SET_OK;
                    tox_group_set_topic(core->tox.get(), groupId,
                                        topicBuf.data(), topicSize, &setErr);
                    qDebug().nospace() << "[NGC-LOG][topic广播] 群" << groupId
                                       << " 新成员入群，群主重发 topic err=" << setErr;
                }
            }
        }
    }
    for (const int delay : {750, 3000}) {
        QTimer::singleShot(delay, core, [core, groupId] { core->publishGroupMemberProfile(groupId); });
    }
    // NGC 用 peerJoin/peerExit 替代旧的 peerListChanged
    // 发送 namelistChanged 信号保持兼容（change=0 表示添加）
    emit core->conferenceNamelistChanged(groupId, peerId, 0);
    emit core->conferencePeerlistChanged(groupId);
    // 【消息缓存修复】有成员加入说明连接已建立，尝试发送缓存消息
    if (!core->pendingGroupMessages.empty()) {
        qDebug() << "[GrpSend] peerJoin grp=" << groupId << " flushing pending messages";
        core->flushPendingGroupMessages(groupId);
    }
    // 【自定义】成员加入后立即保存，防止群成员状态未落盘
    emit core->saveRequest();
}

void Core::onGroupPeerExit(Tox* tox, uint32_t groupId, uint32_t peerId,
                           Tox_Group_Exit_Type exitType, const uint8_t* name,
                           size_t nameLength, const uint8_t* partMessage,
                           size_t partLength, void* vCore)
{
    QtoxDiagnosticScope diagnostic("成员退出回调", groupId, vCore);
    std::ignore = tox;
    auto* const core = static_cast<Core*>(vCore);
    QString partMsg;
    if (partMessage && partLength > 0) {
        partMsg = ToxString(partMessage, partLength).getQString();
    }
    // 退出类型中文名（本地对照，不依赖 toxcore 的字符串接口，避免额外链接依赖）
    static const char* exitNames[] = {"退出", "连接超时", "连接断开", "本机断开", "被踢出", "同步错误"};
    const int exitIdx = static_cast<int>(exitType);
    const char* exitName = (exitIdx >= 0 && exitIdx < 6) ? exitNames[exitIdx] : "未知";
    const QString leaveName =
        name != nullptr && nameLength > 0 ? ToxString(name, nameLength).getQString() : QString();
    qDebug().nospace() << "[NGC-LOG] 成员退出 群" << groupId << " peer" << peerId
                       << " 类型" << exitIdx << "(" << exitName << ") name=" << leaveName;

    /* 【自定义·退出原因透传】只有"真退出"（主动退群/被踢）才让会话层立即把该成员移出名单。
     * 回调发生时该成员已被 toxcore 移出名单、编号失效（直接查会查到错位的别人），
     * 靠最近一次枚举/入群时建立的"编号→公钥"快照识别退出者；
     * 快照缺失时不按昵称猜测身份，记录诊断并刷新当前在线状态。
     * 超时/断开/本机断开/同步错误都只是连接问题，成员资格还在，一律不发移除信号。 */
    const bool confirmedLeft = exitType == TOX_GROUP_EXIT_TYPE_QUIT
                            || exitType == TOX_GROUP_EXIT_TYPE_KICK;
    if (confirmedLeft) {
        const ToxPk leftPk = core->lookupGroupPeerPk(groupId, peerId);
        if (!leftPk.isEmpty()) {
            QString shownName = leaveName;
            if (shownName.isEmpty()) {
                shownName =
                    GroupInfoManager::getInstance().getMemberName(leftPk.toString());
            }
            qDebug().nospace() << "[GrpLog] PEER_QUIT_IDENTIFIED grp=" << groupId
                               << " pk=" << leftPk.toString().left(16)
                               << " name=" << shownName << " type=" << exitName;
            diagnostic.stage("确认退出并清理成员身份");
            core->forgetGroupPeer(groupId, leftPk, shownName);
        } else {
            qWarning().nospace() << "[GrpLog] PEER_QUIT_UNRESOLVED grp=" << groupId
                               << " peer=" << peerId
                               << " 快照缺失，重建协议名单";
        }
    }

    // change=1 表示删除
    core->groupPeerPkByPeerId[groupId].remove(peerId);
    emit core->conferenceNamelistChanged(groupId, peerId, 1);
    // 触发成员表重建：重建的成员表查询会顺带刷新"编号→公钥"快照（反映删除后的编号）
    diagnostic.stage("刷新退出后的名单");
    emit core->conferencePeerlistChanged(groupId);
    // 【自定义】成员退出后保存，保持群状态最新
    emit core->saveRequest();
}

void Core::onGroupPeerNameChange(Tox* tox, uint32_t groupId, uint32_t peerId,
                                 const uint8_t* name, size_t length, void* vCore)
{
    std::ignore = tox;
    const auto newName = ToxString(name, length).getQString();
    qDebug().nospace() << "NGC group " << groupId << ", peer " << peerId << ", name " << newName;
    auto* core = static_cast<Core*>(vCore);
    auto peerPk = core->getConferencePeerPk(groupId, peerId);
    if (peerPk.isEmpty()) return;
    // 改名原位更新持久名单，避免重连后又读到旧昵称。
    GroupInfoManager::getInstance().rememberMemberRoster(core->getSelfPublicKey().toString(),
        core->getConferencePersistentId(groupId), {{peerPk.toString(), newName}});
    // 【自定义】名字变更时同步到本地成员名缓存，供离线时显示
    if (!newName.isEmpty()) {
        GroupInfoManager::getInstance().setMemberName(peerPk.toString(), newName);
    }
    emit core->conferencePeerNameChanged(groupId, peerPk, newName);
}

void Core::onGroupTopicChange(Tox* tox, uint32_t groupId, uint32_t peerId,
                              const uint8_t* cTitle, size_t length, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    const QString title = ToxString(cTitle, length).getQString();
    qDebug().nospace() << "NGC group " << groupId << " title changed by " << peerId
                       << " to " << title;
    auto peerPk = core->getConferencePeerPk(groupId, peerId);
    // 【群名同步修复】收到远端改名广播时，直接将新 title 写入 GroupInfoManager，
    // 不再调 persistGroupRecord（它会读旧记录并覆盖回来，导致群名回退）。
    {
        const ConferenceId pid = core->getConferencePersistentId(groupId);
        if (!pid.isEmpty() && !title.isEmpty()) {
            GroupInfoManager::getInstance().recordConference(pid, title);
            qDebug().nospace() << "[NGC-LOG][改名接收] grp=" << groupId
                               << " id=" << pid.toString().left(12)
                               << " newTitle=" << title;
        }
    }
    QString author;
    // 尝试获取作者名
    if (core->getConferenceNumberPeers(groupId) > 0) {
        for (uint32_t i = 0; i < core->getConferenceNumberPeers(groupId); ++i) {
            if (core->getConferencePeerPk(groupId, i) == peerPk) {
                author = core->getConferencePeerName(groupId, i);
                break;
            }
        }
    }
    emit core->conferenceTitleChanged(groupId, author, title);
}

/* 收到群内私聊：只转发给会话层，由它决定往哪个界面投递 */
void Core::onGroupPrivateMessage(Tox* tox, uint32_t groupId, uint32_t peerNumber,
                                 Tox_Message_Type messageType, const uint8_t* message,
                                 size_t messageLength, uint32_t messageId, void* vCore)
{
    std::ignore = tox;
    std::ignore = messageId;
    if (message == nullptr || messageLength == 0) {
        return;
    }
    Core* core = static_cast<Core*>(vCore);
    if (core == nullptr) {
        return;
    }

    const QString content = ToxString(message, messageLength).getQString();
    if (content.isEmpty()) {
        return;
    }

    qDebug().nospace() << "[GrpLog] 收到群内私聊 grp=" << groupId
                       << " peer=" << peerNumber
                       << " isAction=" << (messageType == TOX_MESSAGE_TYPE_ACTION)
                       << " len=" << content.size();

    core->emit conferenceGroupPrivateMessage(groupId, peerNumber, content,
                                             messageType == TOX_MESSAGE_TYPE_ACTION);
}

void Core::onGroupPasswordChange(Tox*, uint32_t groupId, const uint8_t*, size_t length, void* vCore)
{
    auto* core = static_cast<Core*>(vCore);
    if (!core) return;
    // 密码内容只由加密群协议处理，诊断不记录密码正文。
    qInfo() << "[GroupPassword] 收到群密码变更 群=" << groupId << "启用密码=" << (length > 0);
    emit core->saveRequest();
}

void Core::onGroupCustomPacket(Tox* tox, uint32_t groupId, uint32_t peerId,
                               const uint8_t* data, size_t length, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    if (length > 0 && data) {
        const QByteArray packet(reinterpret_cast<const char*>(data), qsizetype(length));
        const ToxPk peer = core->getConferencePeerPk(groupId, peerId);
        if (core->departedGroupPeers.value(groupId).contains(peer)) return;
        if (static_cast<unsigned char>(packet[0]) == Group::VoicePacket::Opcode) {
            const auto voice = Group::VoicePacket::decode(packet);
            if (voice && !peer.isEmpty())
                emit core->conferenceVoicePacket(groupId, peer, *voice);
            return;
        }
        if (static_cast<unsigned char>(packet[0]) == Group::TypingPackets::Opcode) {
            if (const auto active = Group::TypingPackets::decode(packet); active && !peer.isEmpty())
                emit core->conferencePeerTyping(groupId, peer, *active);
            return; // 包括畸形/未知版本输入状态包，永不进入文件或聊天消息分支。
        }
        if (packet[0] == Group::MemberProfilePackets::Request) {
            if (packet.size() != 33 || peer.isEmpty()) return;
            uint8_t ownKey[TOX_GROUP_PEER_PUBLIC_KEY_SIZE];
            Tox_Err_Group_Self_Query error;
            if (tox_group_self_get_public_key(tox, groupId, ownKey, &error)
                && packet.mid(1) == QByteArray(reinterpret_cast<const char*>(ownKey), sizeof(ownKey)))
            {
                const auto delay = 1001 - (QDateTime::currentMSecsSinceEpoch() - core->lastMemberProfileSent.value(groupId, 0));
                if (delay <= 0) core->publishGroupMemberProfile(groupId);
                else if (!core->memberProfileRepliesPending.contains(groupId)) {
                    core->memberProfileRepliesPending.insert(groupId);
                    const auto id = core->getConferencePersistentId(groupId);
                    QTimer::singleShot(int(delay), core, [core, groupId, id] {
                        core->memberProfileRepliesPending.remove(groupId);
                        if (core->getConferencePersistentId(groupId) == id) core->publishGroupMemberProfile(groupId);
                    });
                }
            }
            return;
        }
        if (packet[0] == Group::MemberProfilePackets::Hello) {
            if ((packet.size() != 33 && packet.size() != 65) || peer.isEmpty()) return;
            const ToxPk claimed(packet.mid(1, 32));
            core->groupProfileClaims[groupId].insert(peer, claimed);
            core->verifyGroupProfileBinding(groupId, peer);
            Tox_Err_Friend_By_Public_Key error;
            const auto friendId = tox_friend_by_public_key(tox, claimed.getData(), &error);
            if (error == TOX_ERR_FRIEND_BY_PUBLIC_KEY_OK)
                core->sendGroupProfileBinding(friendId, groupId);
            // 成员稍后才连上或分片丢失时，按摘要请求重发，不靠固定次数碰运气。
            if (packet.size() == 65 && core->memberAvatarHashes.value(peer) != packet.mid(33, 32)) {
                QByteArray request(1, Group::MemberProfilePackets::Request);
                request += peer.getByteArray();
                core->sendGroupProfilePacket(groupId, core->getConferencePersistentId(groupId),
                    request, core->memberAvatarGeneration);
            }
            return;
        }
        if (packet[0] == Group::MemberProfilePackets::Avatar) {
            if (peer.isEmpty()) return;
            const QString sender = QString::number(groupId) + ':' + peer.toString();
            if (auto avatar = core->memberAvatarPackets.receive(sender, packet)) {
                const auto hash = packet.mid(1, 32);
                if (!core->memberAvatarHashes.contains(peer) || core->memberAvatarHashes.value(peer) != hash) {
                    if (core->memberAvatarHashes.size() >= 4096)
                        core->memberAvatarHashes.erase(core->memberAvatarHashes.begin());
                    core->memberAvatarHashes.insert(peer, hash);
                    emit core->conferenceMemberAvatarReceived(peer, *avatar);
                }
            }
            return;
        }
    }
    // 转发给 CoreFile 处理自定义协议（文件传输、撤回、回复等）
    if (core->file) {
        core->file->onConferenceCustomData(groupId, peerId, data, length);
    }
}

void Core::onGroupSelfJoin(Tox* tox, uint32_t groupId, void* vCore)
{
    QtoxDiagnosticScope diagnostic("本机入群回调", groupId, vCore);
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    if (core->retiringGroupJoins.contains(groupId)) {
        qtoxDiagnosticTrace("[GroupDiagnostic]", "忽略待释放旧群回调 群=%u", groupId);
        return;
    }
    const auto pending = core->pendingGroupJoins.take(groupId);
    qtoxDiagnosticEvent("群邀请", "入群连接完成", QStringLiteral("群=%1 尝试次数=%2 耗时毫秒=%3")
        .arg(groupId).arg(pending.attempts)
        .arg(pending.startedAt > 0 ? QDateTime::currentMSecsSinceEpoch() - pending.startedAt : 0));
    qInfo().nospace() << "[GroupJoin] connected grp=" << groupId
                      << " attempts=" << pending.attempts
                      << " elapsedMs=" << (pending.startedAt > 0
                          ? QDateTime::currentMSecsSinceEpoch() - pending.startedAt : 0);
    core->departedGroupPeers.remove(groupId);
    core->publishGroupMemberProfile(groupId);
    core->requestGroupMemberProfiles(groupId);
    // 【群组修复】自己重新入群（退群再进）时，强制重建 peerId<->PK 全量快照，防止旧 peerId 映射导致单向消息不可见
    if (core && core->tox) {
        // 用枚举组件重建全量快照：成员编号可能稀疏，必须容错空洞
        auto& snap = core->groupPeerPkByPeerId[groupId];
        snap.clear();
        Group::PeerEnumerator::forEach(core->tox.get(), groupId,
                                       [&snap, core, groupId](const Group::PeerEnumerator::Peer& peer) {
            if (!peer.hasPublicKey) {
                return;
            }
            snap.insert(peer.peerId, peer.publicKey);
            if (peer.nameSize > 0) {
                const QString pname = core->getConferencePeerName(groupId, peer.peerId);
                if (!pname.isEmpty()) {
                    GroupInfoManager::getInstance().setMemberName(peer.publicKey.toString(), pname);
                }
            }
        });
        qWarning().nospace() << "[GrpLog][SELFJOIN_SNAP_REBUILD] grp=" << groupId
                             << " count=" << snap.size();
    }
    // 【自定义】自己成功入群后记录本地群账（覆盖重入/新入群两种情况）
    core->persistGroupRecord(groupId);
    // 纳入掉线自动重连监控：运行期掉线时能自己拉回来
    core->watchGroupConnection(groupId);
    const ConferenceId persistentId = core->getConferencePersistentId(groupId);
    // 群已真正回来：清掉重入守卫里的失败记录，下次再丢时可以重新尝试
    core->groupRejoinGuard.markLoaded(persistentId.toString());
    // 【群名同步修复】join 时按优先级取群名：topic > name，避免永远显示"新建群聊"
    Tox_Err_Group_State_Query err = TOX_ERR_GROUP_STATE_QUERY_OK;
    QString name;
    // 优先读 topic（NGC 群的可变显示名）
    const size_t topicSize = tox_group_get_topic_size(tox, groupId, &err);
    if (err == TOX_ERR_GROUP_STATE_QUERY_OK && topicSize > 0) {
        std::vector<uint8_t> topicBuf(topicSize);
        tox_group_get_topic(tox, groupId, topicBuf.data(), &err);
        if (err == TOX_ERR_GROUP_STATE_QUERY_OK) {
            name = ToxString(topicBuf.data(), topicSize).getQString();
        }
    }
    // topic 为空时回退到建群固定名
    if (name.isEmpty()) {
        const size_t nameSize = tox_group_get_name_size(tox, groupId, &err);
        if (err == TOX_ERR_GROUP_STATE_QUERY_OK && nameSize > 0) {
            std::vector<uint8_t> nameBuf(nameSize);
            tox_group_get_name(tox, groupId, nameBuf.data(), &err);
            if (err == TOX_ERR_GROUP_STATE_QUERY_OK) {
                name = ToxString(nameBuf.data(), nameSize).getQString();
            }
        }
    }
    emit core->conferenceJoined(groupId, persistentId, name);
    // 【自定义】自己成功入群后立即保存，确保新加入的群写入 savedata，重启后不丢
    emit core->saveRequest();
    /* 【修复·成员表滞后重放】NGC 入群后会滞后重放 peer 列表，且早期
     * group_peer_join 不会为"群里原本就有的成员"补发，于是刚入群拿到的
     * 成员表是不全的（表现为"重启后群成员不显示/名单不全"）。
     *
     * 原实现靠两个写死的延迟（800ms / 3000ms）各刷一次，是权宜之计：
     * 网快时白刷一次，网慢时两次都不够，弱网下仍会失败。
     * 现改为收敛式轮询 —— 每轮刷新一次，连续两轮成员数不变即认为已收敛并收手，
     * 网速快慢都能自适应，详见 grouppeersync.h。
     *
     * 注：本版 toxcore 没有 NGC 的 peer 列表变化回调
     * （tox_callback_conference_peer_list_changed 属老 conference 协议），
     * 没有可靠事件可挂，只能轮询。 */
    auto* peerSync = new Group::PeerSync(*core, groupId);
    QObject::connect(peerSync, &Group::PeerSync::peerListSettled, core,
                     [](uint32_t) { /* 收敛后无需额外动作，消息冲刷已在组件内完成 */ });
    peerSync->start();
}

void Core::onGroupJoinFail(Tox* tox, uint32_t groupId, Tox_Group_Join_Fail failType, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    if (core->retiringGroupJoins.contains(groupId)) {
        qtoxDiagnosticTrace("[GroupDiagnostic]", "忽略待释放旧群回调 群=%u", groupId);
        return;
    }

    /* 【关键修复】这里原来发的是 conferenceSentFailed（"消息发送失败"），
     * 会话侧收到后直接取 conferenceForms[conferenceId]->addSystemInfoMessage(...)。
     * 但入群失败的这一刻群对象压根还没被创建 —— createConference 挂在
     * onGroupSelfJoin 上，失败了就不会触发 —— 于是断言失败、release 下解引用空指针。
     * 这正是"点了同意却什么都没发生"的直接原因。
     * 入群失败改走独立信号，由界面负责提示。 */
    QString reason;
    switch (failType) {
    case TOX_GROUP_JOIN_FAIL_PEER_LIMIT:
        reason = tr("群人数已满，无法加入");
        break;
    case TOX_GROUP_JOIN_FAIL_INVALID_PASSWORD:
        reason = tr("群密码错误或未提供");
        break;
    case TOX_GROUP_JOIN_FAIL_UNKNOWN:
    default:
        reason = tr("加入群聊失败：邀请可能已失效（邀请你的人可能已退群或解散了群）");
        break;
    }
    qWarning().nospace() << "[GrpLog] 加入群聊失败 grp=" << groupId << " 原因:" << reason;
    core->failGroupJoin(groupId, reason);
}

void Core::onGroupModeration(Tox* tox, uint32_t groupId, uint32_t sourcePeerId,
                             uint32_t targetPeerId, Tox_Group_Mod_Event modEvent, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    qDebug("NGC group %u moderation: source %u target %u event %d", groupId, sourcePeerId, targetPeerId, modEvent);
    if (modEvent == TOX_GROUP_MOD_EVENT_KICK) {
        Tox_Err_Group_Self_Query error;
        const auto selfId = tox_group_self_get_peer_id(tox, groupId, &error);
        if (error == TOX_ERR_GROUP_SELF_QUERY_OK && selfId == targetPeerId) {
            const auto id = core->getConferencePersistentId(groupId);
            core->unwatchGroupConnection(groupId);
            core->retiringGroupJoins.insert(groupId);
            GroupInfoManager::getInstance().clearMemberRoster(core->getSelfPublicKey().toString(), id);
            GroupInfoManager::getInstance().removeConferenceRecord(id);
            qtoxDiagnosticEvent("群成员", "本机被移出群聊", QStringLiteral("群=%1").arg(groupId), 0);
            emit core->conferenceRemovedByModerator(id);
            // 回调仍在通信库的迭代栈中，释放群必须等本轮回调返回。
            QTimer::singleShot(0, core, [core, groupId, id] {
                if (core->getConferencePersistentId(groupId) == id) core->removeConference(groupId);
            });
            return;
        }
        ToxPk peer = core->getConferencePeerPk(groupId, targetPeerId);
        if (peer.isEmpty()) peer = core->lookupGroupPeerPk(groupId, targetPeerId);
        core->forgetGroupPeer(groupId, peer);
    }
    emit core->conferencePeerlistChanged(groupId);
}


void Core::onReadReceiptCallback(Tox* tox, uint32_t friendId, uint32_t receipt, void* core)
{
    qtoxDiagnosticEvent("单聊", "收到发送回执", QStringLiteral("好友=%1 回执=%2")
        .arg(friendId).arg(receipt), 2000);
    std::ignore = tox;
    emit static_cast<Core*>(core)->receiptReceived(friendId, ReceiptNum{receipt});
}

void Core::acceptFriendRequest(const ToxPk& friendPk)
{
    qtoxDiagnosticEvent("好友请求", "接受请求开始", QStringLiteral("关联=%1")
        .arg(qtoxDiagnosticToken(friendPk.getByteArray())));
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
    Tox_Err_Friend_Add error;
    const uint32_t friendId = tox_friend_add_norequest(tox.get(), friendPk.getData(), &error);
    qtoxDiagnosticEvent("好友请求", "接受请求返回", QStringLiteral("好友=%1 错误码=%2")
        .arg(friendId).arg(int(error)), 0, error != TOX_ERR_FRIEND_ADD_OK);
    if (PARSE_ERR(error)) {
        emit saveRequest();
        emit friendAdded(friendId, friendPk);
    } else {
        emit failedToAddFriend(friendPk);
    }
}

/**
 * @brief Checks that sending friendship request is correct and returns error message accordingly
 * @param friendId Id of a friend which request is destined to
 * @param message Friendship request message
 * @return Returns empty string if sending request is correct, according error message otherwise
 */
QString Core::getFriendRequestErrorMessage(const ToxId& friendId, const QString& message) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    if (!friendId.isValid()) {
        return tr("无效的 Tox ID", "发送好友请求时出错");
    }

    if (message.isEmpty()) {
        return tr("您需要在好友请求中附带一条消息",
                  "发送好友请求时出错");
    }

    if (message.length() > static_cast<int>(tox_max_friend_request_length())) {
        return tr("您的消息太长了！", "发送好友请求时出错");
    }

    if (hasFriendWithPublicKey(friendId.getPublicKey())) {
        return tr("对方已是您的好友", "发送好友请求时出错");
    }

    return QString{};
}

void Core::requestFriendship(const ToxId& friendId, const QString& message)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const ToxPk friendPk = friendId.getPublicKey();
    const QString errorMessage = getFriendRequestErrorMessage(friendId, message);
    qtoxDiagnosticEvent("好友请求", "发送请求校验", QStringLiteral("关联=%1 附言字符数=%2 校验通过=%3")
        .arg(qtoxDiagnosticToken(friendPk.getByteArray())).arg(message.size())
        .arg(errorMessage.isNull()), 0, !errorMessage.isNull());
    if (!errorMessage.isNull()) {
        emit failedToAddFriend(friendPk, errorMessage);
        emit saveRequest();
        return;
    }

    const ToxString cMessage(message);
    Tox_Err_Friend_Add error;
    const uint32_t friendNumber =
        tox_friend_add(tox.get(), friendId.getBytes(), cMessage.data(), cMessage.size(), &error);
    qtoxDiagnosticEvent("好友请求", "发送请求返回", QStringLiteral("好友=%1 错误码=%2")
        .arg(friendNumber).arg(int(error)), 0, error != TOX_ERR_FRIEND_ADD_OK);
    if (PARSE_ERR(error)) {
        qDebug() << "Requested friendship from" << friendNumber;
        emit saveRequest();
        emit friendAdded(friendNumber, friendPk);
        emit requestSent(friendPk, message);
    } else {
        qDebug() << "Failed to send friend request";
        emit failedToAddFriend(friendPk);
    }
}

bool Core::sendMessageWithType(uint32_t friendId, const QString& message, Tox_Message_Type type,
                               ReceiptNum& receipt)
{
    // 修改版 toxcore 同时支持 CUSTOM(2)，禁止把未知类型降级成聊天正文。
    if (type != TOX_MESSAGE_TYPE_NORMAL && type != TOX_MESSAGE_TYPE_ACTION
        && type != FRIEND_CONTROL_MESSAGE_TYPE) {
        qCritical() << "Core::sendMessageWithType: invalid message type" << static_cast<int>(type)
                    << "for friend" << friendId;
        return false;
    }

    // 在进入可能 abort 的第三方接口前核验实际运行库，不能仅相信编译期枚举。
    if (type == FRIEND_CONTROL_MESSAGE_TYPE && !ToxRuntime::supportsCustomMessages()) {
        ToxRuntime::logLibrary();
        ToxRuntime::traceControl("阻止不兼容库发送", friendId, int(type), message.size(), -1);
        return false;
    }

    const int size = message.toUtf8().size();
    auto maxSize = static_cast<int>(getMaxMessageSize());
    if (size > maxSize) {
        assert(false);
        qCritical() << "Core::sendMessageWithType called with message of size:" << size
                    << "when max is:" << maxSize << ". Ignoring.";
        return false;
    }

    const ToxString cMessage(message);
    Tox_Err_Friend_Send_Message error = TOX_ERR_FRIEND_SEND_MESSAGE_OK;
    if (type == FRIEND_CONTROL_MESSAGE_TYPE)
        ToxRuntime::traceControl("进入核心发送", friendId, int(type), size, 0);
    receipt = ReceiptNum{tox_friend_send_message(tox.get(), friendId, type, cMessage.data(),
                                                 cMessage.size(), &error)};
    if (type == FRIEND_CONTROL_MESSAGE_TYPE)
        ToxRuntime::traceControl("核心发送返回", friendId, int(type), size, int(error));
    if (type != FRIEND_CONTROL_MESSAGE_TYPE)
        qtoxDiagnosticEvent("单聊", "发送消息返回", QStringLiteral("好友=%1 类型=%2 字节数=%3 错误码=%4")
            .arg(friendId).arg(int(type)).arg(size).arg(int(error)), 2000,
            error != TOX_ERR_FRIEND_SEND_MESSAGE_OK);
    if (error != TOX_ERR_FRIEND_SEND_MESSAGE_OK)
        qWarning() << "[MessageSend] 发送失败 好友编号=" << friendId << "类型=" << int(type)
                   << "长度=" << size << "错误=" << int(error);
    return PARSE_ERR(error);
}

bool Core::sendMessage(uint32_t friendId, const QString& message, ReceiptNum& receipt)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    return sendMessageWithType(friendId, message, TOX_MESSAGE_TYPE_NORMAL, receipt);
}

void Core::sendFriendReply(uint32_t friendId, const QString& replyToId,
                           const QString& replyContent)
{
    sendFriendReply(friendId, {}, replyToId, replyContent, {});
}

bool Core::sendAction(uint32_t friendId, const QString& action, ReceiptNum& receipt)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    return sendMessageWithType(friendId, action, TOX_MESSAGE_TYPE_ACTION, receipt);
}

void Core::sendTyping(uint32_t friendId, bool typing)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Set_Typing error;
    tox_self_set_typing(tox.get(), friendId, typing, &error);
    if (!PARSE_ERR(error)) {
        emit failedToSetTyping(typing);
    }
}

uint32_t Core::sendConferenceMessageWithType(int groupId, const QString& message, Tox_Message_Type type)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
    if (type != TOX_MESSAGE_TYPE_NORMAL && type != TOX_MESSAGE_TYPE_ACTION) {
        qCritical() << "Core::sendConferenceMessageWithType: invalid message type"
                    << static_cast<int>(type) << "- forcing to NORMAL";
        type = TOX_MESSAGE_TYPE_NORMAL;
    }

    const int size = message.toUtf8().size();
    auto maxSize = static_cast<int>(getMaxMessageSize());
    if (size > maxSize) {
        qCritical() << "Core::sendConferenceMessageWithType called with message of size:" << size
                    << "when max is:" << maxSize << ". Ignoring.";
        return 0;
    }

    /* 【修复·离线成员收不到消息】
     *
     * NGC 群消息是**广播**给当前在线成员的，toxcore **不为离线成员缓存**。
     * 原判断是"只要有一个 peer 在线就直接发送"，于是
     *   自己在线 + 对方离线 → 判定为可发送 → 包进了在线成员的队列 →
     *   对方上线后什么也收不到。
     *
     * 也就是说：群里的"在线"指的是**至少有一个在线成员**，
     * 而消息实际需要送达的是**每一个成员**。这两个集合根本不是一回事，
     * 用前者代替后者判断，必然丢掉离线成员那一份。
     *
     * 正确的离线补发机制是（与单聊一致）：
     *   1) 消息正常发给在线成员（否则在线的人也要等）；
     *   2) 离线成员上线时，由其主动向在线成员**拉取离线消息**。
     * 这里负责第 1 步，并把"没有任何成员在线"的消息缓存在本地，
     * 等自己重新连上群时冲刷（这种情况下连在线成员也没收到）。
     */
    const auto chatId = getConferencePersistentId(groupId);
    auto queuePendingMessage = [&]() -> bool {
        constexpr size_t kMaxPendingGroupMessages = 200;
        if (chatId.isEmpty() || pendingGroupMessages.size() >= kMaxPendingGroupMessages) {
            emit conferenceSentFailed(groupId);
            return false;
        }
        pendingGroupMessages.push_back({groupId, message, type, chatId});
        return true;
    };

    const bool anyPeerOnline = isGroupPeerConnected(groupId);
    if (!anyPeerOnline) {
        qtoxDiagnosticEvent("群聊", "消息等待群连接", QStringLiteral("群=%1 字节数=%2 待发送=%3")
            .arg(groupId).arg(size).arg(pendingGroupMessages.size()), 2000);
        // 全员离线：没有任何人能收到，缓存下来等自己重新连上群再发
        qDebug().nospace() << "[GrpSend] grp=" << groupId
                           << " QUEUED (no peer online) len=" << size;
        queuePendingMessage();
        return 0;
    }

    // 若同群仍有待重发的旧消息，先尝试冲刷以保证消息顺序；仍未清空则继续排入队尾
    if (!chatId.isEmpty() && std::any_of(pendingGroupMessages.cbegin(), pendingGroupMessages.cend(),
                                         [&chatId](const PendingGroupMessage& m) { return m.chatId == chatId; })) {
        flushPendingGroupMessages(groupId);
        if (std::any_of(pendingGroupMessages.cbegin(), pendingGroupMessages.cend(),
                        [&chatId](const PendingGroupMessage& m) { return m.chatId == chatId; })) {
            qDebug().nospace() << "[GrpSend] grp=" << groupId
                               << " QUEUED (behind pending messages) len=" << size;
            queuePendingMessage();
            return 0;
        }
    }

    // 有人在线：照常发送。离线成员那一份由其上线时主动拉取（见 history/query 通道）。

    const ToxString cMsg(message);
    Tox_Err_Group_Send_Message error;
    // 【诊断】tox_group_send_message 的返回值是 message_id（0 表示失败），
    // 此前被完全忽略，导致"打包成功但无人送达"这种情况无法与"真正成功"区分。
    const uint32_t msgId =
        tox_group_send_message(static_cast<const Tox*>(tox.get()), groupId, type, cMsg.data(),
                               cMsg.size(), &error);
    const bool ok = PARSE_ERR(error);
    qtoxDiagnosticEvent("群聊", "发送消息返回", QStringLiteral("群=%1 消息编号=%2 类型=%3 字节数=%4 错误码=%5")
        .arg(groupId).arg(msgId).arg(int(type)).arg(size).arg(int(error)), 2000, !ok);
    // 【调试日志】群消息发送结果
    qDebug().nospace() << "[GrpSend] grp=" << groupId
                       << " type=" << (type == TOX_MESSAGE_TYPE_ACTION ? "action" : "text")
                       << " len=" << size
                       << " ok=" << ok
                       << " msgId=" << msgId << "(0=被toxcore拒绝)";
    // 【诊断】把该群每个成员的真实连接状态一并打出来。
    // 没有连上的成员是收不到消息的 —— 这样就能一眼区分
    // "自己没发出去" 和 "发出去了但对方不在线/不在这个群"。
    {
        QString peers;
        Group::PeerEnumerator::forEach(tox.get(), groupId, [&peers, this, groupId](const Group::PeerEnumerator::Peer& peer) {
            const uint32_t pid = peer.peerId;
            Tox_Err_Group_Peer_Query connErr = TOX_ERR_GROUP_PEER_QUERY_OK;
            const Tox_Connection conn =
                tox_group_peer_get_connection_status(tox.get(), groupId, pid, &connErr);
            const char* state = connErr != TOX_ERR_GROUP_PEER_QUERY_OK
                                    ? "?"
                                    : (conn == TOX_CONNECTION_NONE      ? "离线"
                                       : conn == TOX_CONNECTION_TCP    ? "TCP"
                                       : conn == TOX_CONNECTION_UDP    ? "UDP"
                                                                       : "其他");
            const QString pkText = peer.hasPublicKey ? peer.publicKey.toString().left(8)
                                                     : QStringLiteral("????????");
            peers += QStringLiteral(" [%1]%2").arg(pkText, QLatin1String(state));
        });
        qDebug().nospace() << "[GrpSend] grp=" << groupId << " 成员连接:" << peers;
    }
    if (!ok) {
        qWarning().nospace() << "[GrpSend] grp=" << groupId
                             << " send failed err=" << int(error) << ", queueing for retry";
        queuePendingMessage();
        return 0;
    }
    return 0;
}

uint32_t Core::sendConferenceMessage(int groupId, const QString& message)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    return sendConferenceMessageWithType(groupId, message, TOX_MESSAGE_TYPE_NORMAL);
}

uint32_t Core::sendConferenceAction(int groupId, const QString& message)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    return sendConferenceMessageWithType(groupId, message, TOX_MESSAGE_TYPE_ACTION);
}

// 【消息缓存修复】检查群组是否有至少一个已连接的对等节点
bool Core::isGroupPeerConnected(int groupId)
{
    // 注意：调用方需持有 coreLoopLock
    if (!isGroupConnected(groupId)) return false;

    /* 【修复·离线缓存永远不生效】
     *
     * 自身在成员表里位于 0 号位，而"自己的连接状态"按本机与群的连通情况给出，
     * 永远不会是 NONE。原实现把它也算作"有成员在线"，于是这个判断恒为真：
     * 群里其他人全都不在时，消息仍然直接丢给通信层（没有投递目标，等于丢弃），
     * 本地缓存那一支永远走不到 —— "没人在线时先存着"形同虚设。
     * 这里显式跳过自己，只看其他成员。
     */
    const ToxPk selfPk = getSelfPublicKey();
    bool connected = false;
    Group::PeerEnumerator::forEach(tox.get(), static_cast<uint32_t>(groupId), [&](const Group::PeerEnumerator::Peer& peer) {
        if (connected) {
            return;
        }
        if (peer.hasPublicKey && peer.publicKey == selfPk) {
            return;
        }
        Tox_Err_Group_Peer_Query connErr = TOX_ERR_GROUP_PEER_QUERY_OK;
        const Tox_Connection conn = tox_group_peer_get_connection_status(
            tox.get(), static_cast<uint32_t>(groupId), peer.peerId, &connErr);
        if (connErr == TOX_ERR_GROUP_PEER_QUERY_OK && conn != TOX_CONNECTION_NONE) {
            Tox_Err_Group_Peer_Query activeError;
            const auto active = tox_group_peer_get_last_active_ms(tox.get(), groupId, peer.peerId, &activeError);
            connected = activeError == TOX_ERR_GROUP_PEER_QUERY_OK && active <= 90000;
        }
    });
    return connected;
}

// 【消息缓存修复】群组连接就绪后，把缓存的消息全部发出
void Core::flushPendingGroupMessages(uint32_t groupId)
{
    // 注意：调用方需持有 coreLoopLock
    const auto chatId = getConferencePersistentId(groupId);
    if (chatId.isEmpty()) return;
    auto it = pendingGroupMessages.begin();
    while (it != pendingGroupMessages.end()) {
        if (it->chatId == chatId) {
            it->groupId = groupId;
            const ToxString cMsg(it->message);
            Tox_Err_Group_Send_Message error;
            tox_group_send_message(static_cast<const Tox*>(tox.get()), it->groupId,
                                   it->type, cMsg.data(), cMsg.size(), &error);
            const bool ok = PARSE_ERR(error);
            qDebug().nospace() << "[GrpSend] grp=" << it->groupId
                               << " FLUSHED ok=" << ok
                               << " len=" << it->message.toUtf8().size()
                               << " preview=" << it->message.left(30);
            if (!ok) {
                qWarning() << "[GrpSend] FLUSH failed, keeping in queue grp=" << it->groupId;
                // 保持同群消息发送顺序，首条失败即停止继续发送后续消息
                break;
            } else {
                it = pendingGroupMessages.erase(it);
            }
        } else {
            ++it;
        }
    }
}

// 【邀请补发】定期重发未确认送达的 NGC 群邀请：
// 好友在线就重试；好友已入群/GROUP_NOT_FOUND/FRIEND_NOT_FOUND 则移除；超限则放弃
void Core::flushPendingGroupInvites()
{
    // 注意：调用方需持有 coreLoopLock
    // 【重试预算】配合 4 秒节流，原来的 10 次只有 40 秒，网络稍差就直接放弃了。
    // 放宽到 2 分钟，并加一条总存活时长兜底，防止长期送不出去的邀请无限堆积。
    constexpr int kMaxInviteAttempts = 30;
    /* 已确认送达（发送成功且对方在线）后，最多再补发几次就收手。
     * 原先没有这个概念，只会一路重发到 30 次上限，
     * 对方侧就看到十几条一模一样的邀请。 */
    constexpr int kInviteAttemptsAfterDelivered = 3;
    /* 首次重试仍保持 4 秒，够快；确认送达后自动进入上面的收手逻辑，
     * 不会再按这个节奏一直发下去。 */
    constexpr qint64 kRetryIntervalMs = 4000;
    constexpr qint64 kInviteMaxLifetimeMs = 10 * 60 * 1000;

    static qint64 lastInviteFlushAttempt = 0;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - lastInviteFlushAttempt < kRetryIntervalMs) {
        return;
    }
    lastInviteFlushAttempt = now;

    auto it = pendingGroupInvites.begin();
    while (it != pendingGroupInvites.end()) {
        const uint32_t friendId = it->friendId;
        const int groupId = it->groupId;

        // 1) 好友已在该群：无需再邀请，移除
        bool alreadyMember = false;
        const ToxPk friendPk = getFriendPublicKey(friendId);
        Group::PeerEnumerator::forEach(tox.get(), static_cast<uint32_t>(groupId),
                                       [this, &alreadyMember, &friendPk](const Group::PeerEnumerator::Peer& peer) {
            if (peer.hasPublicKey && resolveGroupMemberIdentity(peer.publicKey) == friendPk) {
                alreadyMember = true;
            }
        });
        if (alreadyMember) {
            qtoxDiagnosticEvent("群邀请", "好友已入群停止补发", QStringLiteral("好友=%1 群=%2")
                .arg(friendId).arg(groupId));
            qDebug().nospace() << "[Invite] friend joined, drop pending friend=" << friendId
                               << " grp=" << groupId;
            it = pendingGroupInvites.erase(it);
            continue;
        }

        // 2) 好友不在线：保持排队，等其上线后下一轮补发
        if (!isFriendOnline(friendId)) {
            ++it;
            continue;
        }

        // 3) 在线：重试发送
        Tox_Err_Group_Invite_Friend error;
        const bool ok = tox_group_invite_friend(tox.get(), groupId, friendId, &error);
        ++it->attempts;
        qtoxDiagnosticEvent("群邀请", "补发邀请返回", QStringLiteral("好友=%1 群=%2 次数=%3 成功=%4 错误码=%5")
            .arg(friendId).arg(groupId).arg(it->attempts).arg(ok).arg(int(error)), 2000, !ok);
        qDebug().nospace() << "[Invite] resend friend=" << friendId
                           << " grp=" << groupId
                           << " attempt=" << it->attempts
                           << " ok=" << ok
                           << " err=" << static_cast<int>(error);

        const bool hopeless = (error == TOX_ERR_GROUP_INVITE_FRIEND_GROUP_NOT_FOUND
                               || error == TOX_ERR_GROUP_INVITE_FRIEND_FRIEND_NOT_FOUND);
        const bool expired = (now - it->queuedAtMs) > kInviteMaxLifetimeMs;

        /* 【修复·邀请重复十几条】
         * 原先的策略是"每 4 秒重发一次，直到对方出现在成员表里为止"，
         * 最多 30 次。问题在于唯一的正常终止条件是 alreadyMember，
         * 而成员表要等 peer join 回调/轮询才更新 —— 对方已进群之后、
         * 成员表刷新之前存在一个窗口（离线时更久，可能几十秒），
         * 这段时间里每 4 秒就重发一次，于是对方那边收到一串重复邀请。
         *
         * 关键是要区分两种情况：
         *   - 对方**还没收到过**邀请 → 需要重发（补发有意义）
         *   - 对方**已经收到过**、只是还没点进群 → 再发就是骚扰
         * 前者靠 attempts 判断，后者靠已成功发过且对方在线来判断：
         * 一旦"发送成功 + 对方在线"，说明包已经送达对方，
         * 就不该继续每 4 秒重发，改为拉长间隔兜底几次。
         */
        const bool online = isFriendOnline(friendId);
        const bool delivered = ok && online;
        if (delivered && it->attempts >= kInviteAttemptsAfterDelivered) {
            // 已确认送达、对方迟迟不进群：给足时间后放弃，不再重复打扰
            qWarning().nospace() << "[Invite] 对方已收到邀请但仍未进群，停止重发 friend="
                                 << friendId << " grp=" << groupId
                                 << " 已重发=" << it->attempts << " 次";
            it = pendingGroupInvites.erase(it);
            continue;
        }

        /* 【关键修复】这里绝不能因为 ok 就删记录。
         * tox_group_invite_friend 返回 true 只代表"邀请包已推进发送队列"，
         * 并不代表对方收到 —— 好友离线、链路抖动、群里尚未同步到对方时，
         * 这个包都会被静默丢掉。
         * 原实现 `if (ok || ...) erase` 实际等于只发一次就放弃，
         * 与代码注释"重发直到好友入群"完全矛盾，
         * 这就是"邀请发出去了但对方收不到"的直接原因。
         * 现在唯一的正常终止条件是：好友真的出现在成员表里（上面的 alreadyMember 分支）。 */
        if (hopeless || expired || it->attempts >= kMaxInviteAttempts) {
            qtoxDiagnosticEvent("群邀请", "停止补发", QStringLiteral("好友=%1 群=%2 不可恢复=%3 已过期=%4 次数=%5")
                .arg(friendId).arg(groupId).arg(hopeless).arg(expired).arg(it->attempts), 0, true);
            if (!hopeless && !expired) {
                qWarning().nospace() << "[Invite] 重试耗尽仍未送达 friend=" << friendId
                                      << " grp=" << groupId << " 尝试次数=" << it->attempts;
            } else if (expired) {
                qWarning().nospace() << "[Invite] 超过存活时限仍未送达 friend=" << friendId
                                      << " grp=" << groupId;
            }
            it = pendingGroupInvites.erase(it);
        } else {
            ++it;
        }
    }
}

bool Core::sendFriendLosslessFrame(uint32_t friendId, const QByteArray& frame,
                                   bool* shouldRequeue)
{
    if (shouldRequeue != nullptr) {
        *shouldRequeue = false;
    }
    if (!tox || frame.isEmpty()) {
        return false;
    }
    const int maxSize = static_cast<int>(tox_max_custom_packet_size());
    if (frame.size() > maxSize) {
        qWarning() << "[FriendControl] 无损控制帧超出长度上限:" << frame.size() << ">" << maxSize;
        return false;
    }
    Tox_Err_Friend_Custom_Packet error = TOX_ERR_FRIEND_CUSTOM_PACKET_OK;
    const bool ok = tox_friend_send_lossless_packet(
        tox.get(), friendId, reinterpret_cast<const uint8_t*>(frame.constData()),
        static_cast<size_t>(frame.size()), &error);
    ToxRuntime::traceControl("发送无损控制帧", friendId, int(FriendControlProtocol::kPacketId),
                             frame.size(), int(error));
    if (ok && error == TOX_ERR_FRIEND_CUSTOM_PACKET_OK) {
        return true;
    }
    if (shouldRequeue != nullptr) {
        *shouldRequeue = (error == TOX_ERR_FRIEND_CUSTOM_PACKET_FRIEND_NOT_CONNECTED
                          || error == TOX_ERR_FRIEND_CUSTOM_PACKET_SENDQ);
    }
    qWarning() << "[FriendControl] 发送无损控制帧失败 好友=" << friendId
               << "字节=" << frame.size() << "错误=" << int(error);
    return false;
}

void Core::drainQueuedCustomFrames(uint32_t friendId)
{
    auto it = pendingCustomFrames.find(friendId);
    if (it == pendingCustomFrames.end() || it->second.empty()) {
        return;
    }
    if (!isFriendOnline(friendId)) {
        return;
    }
    auto frames = std::move(it->second);
    pendingCustomFrames.erase(it);
    for (size_t i = 0; i < frames.size(); ++i) {
        bool shouldRequeue = false;
        if (!isFriendOnline(friendId)) {
            shouldRequeue = true;
        } else if (sendFriendLosslessFrame(friendId, frames[i], &shouldRequeue)) {
            continue;
        }
        if (shouldRequeue) {
            auto& queue = pendingCustomFrames[friendId];
            queue.insert(queue.end(), std::make_move_iterator(frames.begin() + static_cast<ptrdiff_t>(i)),
                         std::make_move_iterator(frames.end()));
            break;
        }
    }
}

void Core::flushPendingCustomFramesOnline()
{
    std::vector<uint32_t> friendIds;
    friendIds.reserve(pendingCustomFrames.size());
    for (const auto& entry : pendingCustomFrames) {
        if (!entry.second.empty() && isFriendOnline(entry.first)) {
            friendIds.push_back(entry.first);
        }
    }
    for (const uint32_t friendId : friendIds) {
        drainQueuedCustomFrames(friendId);
    }
}

void Core::dispatchFriendControlFrame(uint32_t friendId,
                                      const FriendControlProtocol::DecodedFrame& frame,
                                      int sourceType)
{
    ToxRuntime::traceControl("接收控制帧", friendId, sourceType, frame.text.size(),
                             int(frame.opcode));
    switch (frame.opcode) {
    case FriendControlProtocol::Opcode::Recall:
        emit friendMessageRecalled(friendId, frame.messageId);
        return;
    case FriendControlProtocol::Opcode::Edit:
        emit friendMessageEdited(friendId, frame.messageId, frame.text);
        return;
    case FriendControlProtocol::Opcode::Reply:
        pushPendingReply(friendId, frame.messageId, frame.text);
        return;
    case FriendControlProtocol::Opcode::Reaction:
        emit friendMessageReacted(friendId, frame.messageId, frame.text);
        return;
    case FriendControlProtocol::Opcode::ReadReceipt:
        emit friendMessageRead(friendId, frame.messageId);
        return;
    case FriendControlProtocol::Opcode::Pin:
        emit friendMessagePinned(friendId, frame.messageId, frame.text);
        return;
    case FriendControlProtocol::Opcode::Unpin:
        emit friendMessageUnpinned(friendId, frame.messageId);
        return;
    }
}

void Core::pushPendingReply(uint32_t friendId, const QString& replyToId,
                            const QString& replyContent)
{
    const QMutexLocker<QMutex> locker(&pendingRepliesMutex);
    auto& queue = pendingReplies[friendId];
    constexpr size_t kMaxPendingReplies = 64;
    if (queue.size() >= kMaxPendingReplies) {
        queue.pop_front();
    }
    queue.emplace_back(replyToId, replyContent);
}

/* 发送好友自定义帧：在线优先排空队列后直发；离线或队列满时按 FIFO 缓存，等待上线/循环补发。
 * 调用方需持有 coreLoopLock 或处于核心线程回调中。 */
void Core::sendFriendCustomFrame(uint32_t friendId, const QByteArray& frame)
{
    if (frame.isEmpty()) {
        return;
    }
    if (!isFriendOnline(friendId)) {
        qDebug() << "Friend offline, queueing custom frame (" << frame.size() << " bytes) for"
                 << friendId;
        pendingCustomFrames[friendId].emplace_back(frame);
        return;
    }
    drainQueuedCustomFrames(friendId);
    if (const auto it = pendingCustomFrames.find(friendId);
        it != pendingCustomFrames.end() && !it->second.empty()) {
        pendingCustomFrames[friendId].emplace_back(frame);
        return;
    }
    bool shouldRequeue = false;
    if (!sendFriendLosslessFrame(friendId, frame, &shouldRequeue) && shouldRequeue) {
        pendingCustomFrames[friendId].emplace_back(frame);
    }
}

/* 好友上线时按先进先出顺序补发离线的自定义帧 */
void Core::flushQueuedCustomFrames(uint32_t friendId)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    const auto it = pendingCustomFrames.find(friendId);
    if (it == pendingCustomFrames.end() || it->second.empty()) {
        return;
    }
    ToxRuntime::traceControl("上线补发控制帧", friendId, int(FriendControlProtocol::kPacketId),
                             it->second.size(), 0);
    drainQueuedCustomFrames(friendId);
}

/* 好友消息撤回：通过 0xAC 无损包通道发送 */
void Core::sendFriendRecall(uint32_t friendId, const QString& messageId)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    const QByteArray frame = FriendControlProtocol::encodeRecall(messageId);
    if (!frame.isEmpty()) {
        sendFriendCustomFrame(friendId, frame);
    }
}

/* 好友消息编辑：通过 0xAC 无损包通道发送 */
void Core::sendFriendEdit(uint32_t friendId, const QString& messageId,
                           const QString& newContent)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    const QByteArray frame = FriendControlProtocol::encodeEdit(
        messageId, newContent, static_cast<int>(tox_max_custom_packet_size()));
    if (frame.isEmpty()) {
        qWarning() << "[FriendControl] 编辑指令编码失败或超出单包上限 好友=" << friendId;
        return;
    }
    sendFriendCustomFrame(friendId, frame);
}

/* 好友引用回复：通过 0xAC 无损包通道先于正文发送 */
void Core::sendFriendReply(uint32_t friendId, const QString& messageId,
                           const QString& replyToId, const QString& replyContent,
                           const QString& message)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    std::ignore = messageId;
    std::ignore = message;
    const QByteArray frame = FriendControlProtocol::encodeReply(
        replyToId, replyContent, static_cast<int>(tox_max_custom_packet_size()));
    if (!frame.isEmpty()) {
        sendFriendCustomFrame(friendId, frame);
    }
}

/* 好友消息反应：通过 0xAC 无损包通道发送 */
void Core::sendFriendReaction(uint32_t friendId, const QString& messageId,
                               const QString& reaction)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    const QByteArray frame = FriendControlProtocol::encodeReaction(
        messageId, reaction, static_cast<int>(tox_max_custom_packet_size()));
    if (!frame.isEmpty()) {
        sendFriendCustomFrame(friendId, frame);
    }
}

/* 好友已读回执：通过 0xAC 无损包通道发送 */
void Core::sendFriendReadReceipt(uint32_t friendId, const QString& messageId)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    const QByteArray frame = FriendControlProtocol::encodeReadReceipt(messageId);
    if (!frame.isEmpty()) {
        sendFriendCustomFrame(friendId, frame);
    }
}

/* 好友消息置顶：通过 0xAC 无损包通道发送 */
void Core::sendFriendPin(uint32_t friendId, const QString& messageId, const QString& preview)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    const QByteArray frame = FriendControlProtocol::encodePin(
        messageId, preview, static_cast<int>(tox_max_custom_packet_size()));
    if (!frame.isEmpty()) {
        sendFriendCustomFrame(friendId, frame);
    }
}

/* 好友消息取消置顶：通过 0xAC 无损包通道发送 */
void Core::sendFriendUnpin(uint32_t friendId, const QString& messageId)
{
    const QMutexLocker<QRecursiveMutex> ml(&coreLoopLock);
    const QByteArray frame = FriendControlProtocol::encodeUnpin(messageId);
    if (!frame.isEmpty()) {
        sendFriendCustomFrame(friendId, frame);
    }
}

int Core::maxFriendEditBytes()
{
    return FriendControlProtocol::maxTextPayloadBytes(static_cast<int>(tox_max_custom_packet_size()));
}

bool Core::canSendFriendEdit(const QString& newContent)
{
    return newContent.toUtf8().size() <= maxFriendEditBytes();
}

std::pair<QString, QString> Core::takePendingReply(uint32_t friendId)
{
    const QMutexLocker<QMutex> locker(&pendingRepliesMutex);
    auto it = pendingReplies.find(friendId);
    if (it != pendingReplies.end() && !it->second.empty()) {
        auto result = std::move(it->second.front());
        it->second.pop_front();
        if (it->second.empty()) {
            pendingReplies.erase(it);
        }
        return result;
    }
    return {};
}

void Core::storePendingConferenceReply(uint32_t conferenceNumber, uint32_t peerNumber,
                                       const QString& replyToId, const QString& replyContent)
{
    const uint64_t key = (static_cast<uint64_t>(conferenceNumber) << 32) | peerNumber;
    pendingConferenceReplies[key] = {replyToId, replyContent};
}

std::pair<QString, QString> Core::takePendingConferenceReply(uint32_t conferenceNumber,
                                                             uint32_t peerNumber)
{
    const uint64_t key = (static_cast<uint64_t>(conferenceNumber) << 32) | peerNumber;
    auto it = pendingConferenceReplies.find(key);
    if (it != pendingConferenceReplies.end()) {
        auto result = it->second;
        pendingConferenceReplies.erase(it);
        return result;
    }
    return {};
}

void Core::changeConferenceTitle(uint32_t groupId, const QString& title)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const ToxString cTitle(title);
    Tox_Err_Group_Topic_Set error;
    tox_group_set_topic(tox.get(), groupId, cTitle.data(), cTitle.size(), &error);
    if (PARSE_ERR(error)) {
        // 【群名持久化】NGC 群名可改的是 topic，改名成功即写回本地群记录，
        // 否则 persistGroupRecord 只会拿到 tox_group_get_name（建群时固定名"新建群组"）
        // ——这就是每次重启群名回退成"新建群组"的根因。
        const ConferenceId persistentId = getConferencePersistentId(groupId);
        if (!persistentId.isEmpty()) {
            GroupInfoManager::getInstance().recordConference(persistentId, title);
            qDebug().nospace() << "[NGC-LOG][改名] 群" << groupId
                               << "id:" << persistentId.toString().left(16)
                               << "topic已写本地记录 |" << title;
        }
        emit saveRequest();
        emit conferenceTitleChanged(groupId, getUsername(), title);
    }
}

void Core::removeFriend(uint32_t friendId)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Friend_Delete error;
    tox_friend_delete(tox.get(), friendId, &error);
    if (!PARSE_ERR(error)) {
        emit failedToRemoveFriend(friendId);
        return;
    }

    pendingCustomFrames.erase(friendId);
    {
        const QMutexLocker<QMutex> locker(&pendingRepliesMutex);
        pendingReplies.erase(friendId);
    }

    emit saveRequest();
    emit friendRemoved(friendId);
}

void Core::removeConference(int groupId)
{
    QtoxDiagnosticScope diagnostic("本机退群", groupId, this);
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_Leave error;
    // 【自定义修复】主动退群时清除本地群记录，避免退群后又被自动重新加入
    const ConferenceId persistentId = getConferencePersistentId(groupId);
    pendingGroupMessages.erase(std::remove_if(pendingGroupMessages.begin(), pendingGroupMessages.end(),
        [&](const PendingGroupMessage& message) { return message.chatId == persistentId; }), pendingGroupMessages.end());
    if (!persistentId.isEmpty()) {
        GroupInfoManager::getInstance().clearMemberRoster(getSelfPublicKey().toString(), persistentId);
        GroupInfoManager::getInstance().removeConferenceRecord(persistentId);
        // 用户主动退群后，重入守卫里也不能再留着这个群的记录
        groupRejoinGuard.reset(persistentId.toString());
    }
    // 退群后无需再监控（否则会对一个已离开的群反复重连）
    unwatchGroupConnection(groupId);
    pendingGroupJoins.remove(groupId);
    departedGroupPeers.remove(groupId);
    groupPeerPkByPeerId.remove(groupId);
    groupProfileClaims.remove(groupId);
    groupProfileBindings.remove(groupId);
    lastMemberProfileSent.remove(groupId);
    lastMemberProfileRequested.remove(groupId);
    memberProfileRequestsPending.remove(groupId);
    memberProfileRepliesPending.remove(groupId);
    retiringGroupJoins.insert(groupId);
    diagnostic.stage("调用通信库退群");
    const bool left = tox_group_leave(tox.get(), groupId, nullptr, 0, &error);
    qtoxDiagnosticEvent("群聊", "退群返回", QStringLiteral("群=%1 成功=%2 错误码=%3")
        .arg(groupId).arg(left).arg(int(error)), 0, !left);
    qInfo().nospace() << "[GroupLifecycle] leaveResult grp=" << groupId
                      << " ok=" << left << " error=" << int(error);
    diagnostic.stage("通信库退群已返回");
    if (PARSE_ERR(error)) {
        emit saveRequest();

        if (av != nullptr) {
        }
    }
}

/**
 * @brief Returns our username, or an empty string on failure
 */
QString Core::getUsername() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    QString sname;
    if (!tox) {
        return sname;
    }

    const int size = tox_self_get_name_size(tox.get());
    if (size == 0) {
        return {};
    }
    std::vector<uint8_t> nameBuf(size);
    tox_self_get_name(tox.get(), nameBuf.data());
    return ToxString(nameBuf.data(), size).getQString();
}

void Core::setUsername(const QString& username)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    if (username == getUsername()) {
        return;
    }

    const ToxString cUsername(username);
    Tox_Err_Set_Info error;
    tox_self_set_name(tox.get(), cUsername.data(), cUsername.size(), &error);
    if (!PARSE_ERR(error)) {
        emit failedToSetUsername(username);
        return;
    }

    const auto count = tox_group_get_number_groups(tox.get());
    std::vector<uint32_t> groups(count);
    if (count) tox_group_get_group_list(tox.get(), groups.data());
    for (const auto group : groups) {
        Tox_Err_Group_Self_Name_Set groupError;
        if (!tox_group_self_set_name(tox.get(), group, cUsername.data(), cUsername.size(), &groupError))
            qWarning() << "[GroupProfile] Cannot update group nickname" << group << groupError;
    }
    emit usernameSet(username);
    emit saveRequest();
}

/**
 * @brief Returns our Tox ID
 */
ToxId Core::getSelfId() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    std::vector<uint8_t> friendId(tox_address_size());
    tox_self_get_address(tox.get(), friendId.data());
    return ToxId(friendId.data(), friendId.size());
}

/**
 * @brief Gets self public key
 * @return Self PK
 */
ToxPk Core::getSelfPublicKey() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    std::vector<uint8_t> selfPk(tox_public_key_size());
    tox_self_get_public_key(tox.get(), selfPk.data());
    return ToxPk(selfPk.data());
}

QByteArray Core::getSelfDhtId() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
    QByteArray dhtKey(tox_public_key_size(), 0x00);
    tox_self_get_dht_id(tox.get(), reinterpret_cast<uint8_t*>(dhtKey.data()));
    return dhtKey;
}

int Core::getSelfUdpPort() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
    Tox_Err_Get_Port error;
    auto port = tox_self_get_udp_port(tox.get(), &error);
    if (!PARSE_ERR(error)) {
        return -1;
    }
    return port;
}

/**
 * @brief Returns our status message, or an empty string on failure
 */
QString Core::getStatusMessage() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    assert(tox != nullptr);

    const size_t size = tox_self_get_status_message_size(tox.get());
    if (size == 0u) {
        return {};
    }
    std::vector<uint8_t> nameBuf(size);
    tox_self_get_status_message(tox.get(), nameBuf.data());
    return ToxString(nameBuf.data(), size).getQString();
}

/**
 * @brief Returns our user status
 */
Status::Status Core::getStatus() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    return static_cast<Status::Status>(tox_self_get_status(tox.get()));
}

void Core::setStatusMessage(const QString& message)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    if (message == getStatusMessage()) {
        return;
    }

    const ToxString cMessage(message);
    Tox_Err_Set_Info error;
    tox_self_set_status_message(tox.get(), cMessage.data(), cMessage.size(), &error);
    if (!PARSE_ERR(error)) {
        emit failedToSetStatusMessage(message);
        return;
    }

    emit saveRequest();
    emit statusMessageSet(message);
}

void Core::setStatus(Status::Status status)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_User_Status userstatus;
    switch (status) {
    case Status::Status::Online:
        userstatus = TOX_USER_STATUS_NONE;
        break;

    case Status::Status::Away:
        userstatus = TOX_USER_STATUS_AWAY;
        break;

    case Status::Status::Busy:
        userstatus = TOX_USER_STATUS_BUSY;
        break;

    default:
        return;
    }

    tox_self_set_status(tox.get(), userstatus);
    emit saveRequest();
    emit statusSet(status);
}

/**
 * @brief Returns the unencrypted tox save data
 */
QByteArray Core::getToxSaveData()
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    // 【调试】保存时记录 tox 内部群数量，用于定位群持久化问题
    const uint32_t gCnt = tox_group_get_number_groups(tox.get());
    qDebug() << "[GroupPersist] SAVE: tox 内部群数 =" << gCnt;

    const uint32_t fileSize = tox_get_savedata_size(tox.get());
    QByteArray data;
    data.resize(fileSize);
    tox_get_savedata(tox.get(), reinterpret_cast<uint8_t*>(data.data()));
    return data;
}

void Core::loadFriends()
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const size_t friendCount = tox_self_get_friend_list_size(tox.get());
    if (friendCount == 0) {
        return;
    }

    std::vector<uint32_t> ids(friendCount);
    tox_self_get_friend_list(tox.get(), ids.data());
    std::vector<uint8_t> friendPk(tox_public_key_size());
    for (size_t i = 0; i < friendCount; ++i) {
        Tox_Err_Friend_Get_Public_Key keyError;
        tox_friend_get_public_key(tox.get(), ids[i], friendPk.data(), &keyError);
        if (!PARSE_ERR(keyError)) {
            continue;
        }
        emit friendAdded(ids[i], ToxPk(friendPk.data()));
        emit friendUsernameChanged(ids[i], getFriendUsername(ids[i]));
        Tox_Err_Friend_Query queryError;
        const size_t statusMessageSize =
            tox_friend_get_status_message_size(tox.get(), ids[i], &queryError);
        if (PARSE_ERR(queryError) && (statusMessageSize != 0u)) {
            std::vector<uint8_t> messageData(statusMessageSize);
            tox_friend_get_status_message(tox.get(), ids[i], messageData.data(), &queryError);
            const QString friendStatusMessage =
                ToxString(messageData.data(), statusMessageSize).getQString();
            emit friendStatusMessageChanged(ids[i], friendStatusMessage);
        }
        checkLastOnline(ids[i]);
    }
}

void Core::loadGroups()
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const uint32_t groupCount = tox_group_get_number_groups(tox.get());
    qDebug() << "loadGroups: tox 内部群数 =" << groupCount;

    if (groupCount == 0) {
        // 存档里没有任何群：不必在此处重入（此刻 DHT 尚未就绪，join 必落空），
        // 交给网络就绪后的 scheduleGroupRejoin() 处理。
        return;
    }

    std::vector<Tox_Group_Number> groupNumbers(groupCount);
    tox_group_get_group_list(tox.get(), groupNumbers.data());

    for (uint32_t i = 0; i < groupCount; ++i) {
        const auto groupNumber = groupNumbers[i];
        const ConferenceId persistentId = getConferencePersistentId(groupNumber);

        // 【关键修复】从存档还原的群处于"未连接"状态，toxcore 不会为它触发
        // onGroupSelfJoin，因此不会进入健康监控。若不在此登记，这些群既不会被
        // 自动重连，又会在下次保存时因 numpeers==0 被 toxcore 从存档整段丢弃
        // ——这正是"每次重启群就消失"的元凶之一。故此处对每个还原群登记监控。
        watchGroupConnection(groupNumber);

        // 【群名同步修复】NGC 群的"显示名"存在 topic 里（tox_group_set_topic），
        // tox_group_get_name 返回的是建群固定名"新建群聊"，不可靠。
        // 回退链 = GroupInfoManager本地记录 → topic → name → 兜底
        // 优先查本地记录（其他成员改名后本机曾收到过 onGroupTitle 就会写入）
        QString name = GroupInfoManager::getInstance().getRecordedConferenceName(persistentId);
        if (name.isEmpty()) {
            // 本地无记录，尝试读 topic（NGC 群的可变显示名）
            Tox_Err_Group_State_Query err = TOX_ERR_GROUP_STATE_QUERY_OK;
            const size_t topicSize = tox_group_get_topic_size(tox.get(), groupNumber, &err);
            if (err == TOX_ERR_GROUP_STATE_QUERY_OK && topicSize > 0) {
                std::vector<uint8_t> topicBuf(topicSize);
                tox_group_get_topic(tox.get(), groupNumber, topicBuf.data(), &err);
                if (err == TOX_ERR_GROUP_STATE_QUERY_OK) {
                    name = ToxString(topicBuf.data(), topicSize).getQString();
                }
            }
        }
        if (name.isEmpty()) {
            // topic 也为空，回退到建群固定名
            Tox_Err_Group_State_Query err = TOX_ERR_GROUP_STATE_QUERY_OK;
            const size_t nameSize = tox_group_get_name_size(tox.get(), groupNumber, &err);
            if (err == TOX_ERR_GROUP_STATE_QUERY_OK && nameSize > 0) {
                std::vector<uint8_t> nameBuf(nameSize);
                tox_group_get_name(tox.get(), groupNumber, nameBuf.data(), &err);
                if (err == TOX_ERR_GROUP_STATE_QUERY_OK) {
                    name = ToxString(nameBuf.data(), nameSize).getQString();
                }
            }
        }
        if (name.isEmpty()) {
            name = tr("群聊 %1").arg(persistentId.toString().left(8));
        }

        qDebug().nospace() << "[LoadGroups] grp=" << groupNumber
                           << " id=" << persistentId.toString().left(12)
                           << " name=" << name;
        emit emptyConferenceCreated(groupNumber, persistentId, name);
    }
}

/**
 * @brief 换底层实例后重新登记已存在的群
 * @note 只做健康监控登记：界面上的群模型是启动时建好的，
 *       这里绝不能再发 emptyConferenceCreated，否则界面上会出现重复的群。
 */
void Core::reregisterExistingGroups()
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const uint32_t groupCount = tox_group_get_number_groups(tox.get());
    if (groupCount == 0) {
        return;
    }

    std::vector<Tox_Group_Number> groupNumbers(groupCount);
    tox_group_get_group_list(tox.get(), groupNumbers.data());
    for (const auto groupNumber : groupNumbers) {
        // 从存档还原的群不会触发 onGroupSelfJoin，必须在这里登记监控，
        // 否则群掉线后不会自动重连，下次保存时还会被协议层整段丢弃
        watchGroupConnection(groupNumber);
    }

    qDebug() << "[ProxyApply] 已重新登记群数量 =" << groupCount;
}

void Core::checkLastOnline(uint32_t friendId)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Friend_Get_Last_Online error;
    const uint64_t lastOnline = tox_friend_get_last_online(tox.get(), friendId, &error);
    if (PARSE_ERR(error)) {
        emit friendLastSeenChanged(friendId, QDateTime::fromSecsSinceEpoch(lastOnline));
    }
}

/**
 * @brief Returns the list of friendIds in our friend list, an empty list on error
 */
QVector<uint32_t> Core::getFriendList() const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    QVector<uint32_t> friends;
    friends.resize(tox_self_get_friend_list_size(tox.get()));
    tox_self_get_friend_list(tox.get(), friends.data());
    return friends;
}

ConferenceId Core::getConferencePersistentId(uint32_t groupNumber) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    std::vector<uint8_t> idBuff(TOX_GROUP_CHAT_ID_SIZE);
    if (tox_group_get_chat_id(tox.get(), groupNumber, idBuff.data(), nullptr)) {
        return ConferenceId{idBuff.data()};
    }
    qCritical() << "Failed to get group chat ID of group" << groupNumber;
    return {};
}

/**
 * @brief Get number of peers in the NGC group.
 * NGC API has no direct peer count function. We approximate by attempting to get peer IDs
 * starting from 0 until we get PEER_NOT_FOUND errors.
 * @return The number of peers in the group. UINT32_MAX on failure.
 */
uint32_t Core::getConferenceNumberPeers(int groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    // 成员编号可能稀疏（退群会留空洞），统一交给枚举组件处理
    const uint32_t count = Group::PeerEnumerator::count(tox.get(), static_cast<uint32_t>(groupId));
    if (count == UINT32_MAX) {
        return 0;
    }
    return count;
}

QString Core::getConferencePeerName(int groupId, int peerId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
    size_t nameSize = tox_group_peer_get_name_size(tox.get(), groupId, peerId, &err);
    if (err != TOX_ERR_GROUP_PEER_QUERY_OK || nameSize == 0) {
        return {};
    }
    std::vector<uint8_t> nameBuf(nameSize);
    tox_group_peer_get_name(tox.get(), groupId, peerId, nameBuf.data(), &err);
    if (err != TOX_ERR_GROUP_PEER_QUERY_OK) {
        return {};
    }
    return ToxString(nameBuf.data(), nameSize).getQString();
}

ToxPk Core::getConferenceSelfPublicKey(uint32_t groupId) const
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    uint8_t key[TOX_GROUP_PEER_PUBLIC_KEY_SIZE];
    Tox_Err_Group_Self_Query error = TOX_ERR_GROUP_SELF_QUERY_OK;
    if (!tox_group_self_get_public_key(tox.get(), groupId, key, &error)
        || error != TOX_ERR_GROUP_SELF_QUERY_OK) return {};
    return ToxPk{key};
}

ToxPk Core::getConferencePeerPk(int groupId, int peerId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    std::vector<uint8_t> pkBuf(TOX_GROUP_PEER_PUBLIC_KEY_SIZE);
    Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
    if (tox_group_peer_get_public_key(tox.get(), groupId, peerId, pkBuf.data(), &err)
        && err == TOX_ERR_GROUP_PEER_QUERY_OK) {
        Tox_Err_Group_Self_Query selfError;
        const auto selfId = tox_group_self_get_peer_id(tox.get(), groupId, &selfError);
        if (selfError == TOX_ERR_GROUP_SELF_QUERY_OK && uint32_t(peerId) == selfId)
            return getSelfPublicKey();
        const ToxPk peer{pkBuf.data()};
        const_cast<Core*>(this)->groupPeerPkByPeerId[groupId].insert(peerId, peer);
        return peer;
    }

    // 【群组修复】退群再入群时 peerId 可能错位，优先用入群时缓存的快照兜底
    const ToxPk snap = const_cast<Core*>(this)->lookupGroupPeerPk(groupId, peerId);
    if (!snap.isEmpty()) {
        qDebug().nospace() << "[GrpLog][PK_FALLBACK] grp=" << groupId << " peerId=" << peerId
                           << " pk=" << snap.toString().left(16);
        return snap;
    }

    /* 【群组修复】快照里也没有：成员表可能刚刚重建、快照过期。
     * 交给枚举组件做一次全量刷新（容错稀疏编号），刷新后再查。
     * 需要查"某编号是谁"的调用方一律走这里，不要各自再写一遍裸循环。 */
    QHash<uint32_t, ToxPk> fresh;
    if (Group::PeerEnumerator::snapshot(tox.get(), static_cast<uint32_t>(groupId), fresh)
            == Group::PeerEnumerator::Status::Ok
        && !fresh.isEmpty()) {
        auto& snapshot = const_cast<Core*>(this)->groupPeerPkByPeerId[groupId];
        for (auto it = fresh.cbegin(); it != fresh.cend(); ++it) snapshot.insert(it.key(), it.value());
    }
    const ToxPk refreshed = const_cast<Core*>(this)->lookupGroupPeerPk(groupId, peerId);
    if (!refreshed.isEmpty()) {
        qDebug().nospace() << "[GrpLog][PK_FALLBACK2] grp=" << groupId << " peerId=" << peerId
                           << " pk=" << refreshed.toString().left(16);
        return refreshed;
    }

    qCritical() << "Failed to get peer public key for peer" << peerId << "in group" << groupId;
    return {};
}

QStringList Core::getConferencePeerNames(int groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    QStringList names;
    Group::PeerEnumerator::forEach(tox.get(), static_cast<uint32_t>(groupId), [&](const Group::PeerEnumerator::Peer& peer) {
        if (peer.nameSize == 0) {
            names.append(QString());
            return;
        }
        Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
        std::vector<uint8_t> nameBuf(peer.nameSize);
        tox_group_peer_get_name(tox.get(), static_cast<uint32_t>(groupId), peer.peerId,
                                nameBuf.data(), &err);
        if (err != TOX_ERR_GROUP_PEER_QUERY_OK) {
            names.append(QString());
            return;
        }
        const QString peerName = ToxString(nameBuf.data(), peer.nameSize).getQString();
        names.append(peerName);
        // 【自定义】同步更新成员名缓存（在线时更新，离线时作为回退名字）
        if (!peerName.isEmpty() && peer.hasPublicKey) {
            GroupInfoManager::getInstance().setMemberName(peer.publicKey.toString(), peerName);
        }
    });
    return names;
}



QVector<QPair<ToxPk,QString>> Core::getConferencePeerPkAndNames(int groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    QVector<QPair<ToxPk,QString>> result;
    /* 【修复·群成员重复】按公钥去重。
     *
     * toxcore 的 peer 列表是按 peerId 槽位索引的，而 peerId 会在成员退群、
     * 重新入群时被复用/追加。同一个公钥因此可能同时占据**多个 peerId 槽位**，
     * 下面按 peerId 遍历时就会把同一个人反复 append 进结果。
     *
     * 表现：一个人退群一次再被邀请进来，群成员列表里就多出 1 个同名成员，
     * 来回几次出现 4 个一样的成员 —— 用户看到"旧成员没被清空"。
     *
     * 这里按公钥去重，保留**最后一个**条目（最新的名字/状态）。
     * 不用 peerId 去重是因为 peerId 每次重连都会变，对不上人。
     */
    QHash<QByteArray, int> seenPk;
    Group::PeerEnumerator::forEach(tox.get(), static_cast<uint32_t>(groupId), [&](const Group::PeerEnumerator::Peer& peer) {
        if (!peer.hasPublicKey) {
            return;
        }
        QString peerName;
        if (peer.nameSize > 0) {
            Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
            std::vector<uint8_t> nameBuf(peer.nameSize);
            tox_group_peer_get_name(tox.get(), static_cast<uint32_t>(groupId), peer.peerId,
                                    nameBuf.data(), &err);
            if (err == TOX_ERR_GROUP_PEER_QUERY_OK) {
                peerName = ToxString(nameBuf.data(), peer.nameSize).getQString();
            }
        }
        const QByteArray pkKey = peer.publicKey.getByteArray();
        if (const auto it = seenPk.constFind(pkKey); it != seenPk.constEnd()) {
            // 同一公钥的重复槽位：覆盖成后出现的（名字更新鲜的那条）
            result[it.value()] = {peer.publicKey, peerName};
            return;
        }
        seenPk.insert(pkKey, result.size());
        result.append({peer.publicKey, peerName});
    });
    return result;
}

QVector<std::tuple<ToxPk, QString, bool>> Core::getConferencePeerPkNameAndOnline(int groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    QVector<std::tuple<ToxPk, QString, bool>> result;
    /* 【自定义】把"成员归属 / 显示名 / 是否在线"三件事在同一个 peerId 快照里一次取齐：
     * - 归属与名字：遍历 toxcore 当前可枚举成员表。注意成员掉线超过超时后会被 toxcore
     *   暂时移出该表（保留重连信息，上线会自动回表），真退群则不再回表 —— 两种"出表"
     *   在这里表现一致，区分与保留策略由上层名单重建统一处理。
     * - 在线状态：tox_group_peer_get_connection_status，TOX_CONNECTION_NONE 即当前离线。
     *   toxcore 没有独立的群离线成员接口，连接状态是判定在线/离线的唯一权威依据。
     * 按公钥去重并保留最后出现的槽位（与既有成员表逻辑一致）。
     */
    QHash<QByteArray, int> seenPk;
    // 顺带建立"编号→公钥"快照：退出回调时成员已被移出、编号失效，识别退出者全靠它
    QHash<uint32_t, ToxPk> idPkMap;
    // 本机是否真的连上了这个群：断网/未连上群时，任何人（含自己）都不算在线
    const ConferenceId persistentId = getConferencePersistentId(groupId);
    if (persistentId.isEmpty() || retiringGroupJoins.contains(groupId)) return result;
    auto& roster = GroupInfoManager::getInstance();
    const QString account = getSelfPublicKey().toString();
    const auto departed = roster.getDepartedMembers(account, persistentId);
    const auto cachedNames = roster.getMemberRoster(account, persistentId);
    const bool groupConnected = isGroupConnected(groupId)
        && tox_self_get_connection_status(tox.get()) != TOX_CONNECTION_NONE;
    QMap<QString, QString> observed;
    Group::PeerEnumerator::forEach(tox.get(), static_cast<uint32_t>(groupId), [&](const Group::PeerEnumerator::Peer& peer) {
        if (!peer.hasPublicKey) {
            return;
        }
        const uint32_t peerId = peer.peerId;
        const ToxPk peerPk = peer.publicKey;
        const bool wasDeparted = departedGroupPeers.value(groupId).contains(peerPk) || departed.contains(peerPk.toString());
        idPkMap.insert(peerId, peerPk);
        QString peerName;
        if (peer.nameSize > 0) {
            Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
            std::vector<uint8_t> nameBuf(peer.nameSize);
            tox_group_peer_get_name(tox.get(), static_cast<uint32_t>(groupId), peerId,
                                    nameBuf.data(), &err);
            if (err == TOX_ERR_GROUP_PEER_QUERY_OK) {
                peerName = ToxString(nameBuf.data(), peer.nameSize).getQString();
            }
        }
        Tox_Err_Group_Peer_Query connErr = TOX_ERR_GROUP_PEER_QUERY_OK;
        const Tox_Connection conn =
            tox_group_peer_get_connection_status(tox.get(), static_cast<uint32_t>(groupId), peerId, &connErr);
        /* 【根治·群在线人数/头像灰显】真实在线的唯一可靠判据（需 toxcore 新增接口）：
         * 1) 本机必须先连上群（tox_group_is_connected）。断网时本机没连上群，任何人都不算在线，
         *    避免"断网却显示一堆在线"；自己的在线与否也据此判定（断网=离线）。
         * 2) 成员的 tox_group_peer_get_connection_status 会在"连接记录残留"时仍返回非 NONE
         *    （1=TCP 占位），单看它会把早已离线的人误判成在线，人数来回跳。
         *    因此再叠加"最近是否真的收到过该成员的数据包"：用新增接口
         *    tox_group_peer_get_last_active_ms 取距上次收包的毫秒数，
         *    只有连接非 NONE **且** 活跃未超阈值，才算真正在线。
         *    阈值取 90 秒（toxcore 内部确认成员超时为 ~58s，留余量防抖动）。
         */
        const bool isSelf = peerPk == getSelfPublicKey();
        static constexpr uint64_t PEER_ONLINE_ACTIVE_MS = 90000;
        bool online = false;
        if (isSelf) {
            online = isConnected || groupConnected;
        } else if (groupConnected && connErr == TOX_ERR_GROUP_PEER_QUERY_OK && conn != TOX_CONNECTION_NONE) {
            Tox_Err_Group_Peer_Query activeErr = TOX_ERR_GROUP_PEER_QUERY_OK;
            const uint64_t activeMs =
                tox_group_peer_get_last_active_ms(tox.get(), static_cast<uint32_t>(groupId), peerId, &activeErr);
            online = (activeErr == TOX_ERR_GROUP_PEER_QUERY_OK)
                     && activeMs != UINT64_MAX && activeMs <= PEER_ONLINE_ACTIVE_MS;
        }

        // 退出墓碑只由真实入群回调解除，滞后的在线槽位不能复活旧会话。
        if (wasDeparted) return;
        if (online) roster.confirmMemberJoined(account, persistentId, peerPk.toString(), peerName);
        if (peerName.isEmpty()) peerName = cachedNames.value(peerPk.toString());
        if (isSelf) peerName = getUsername();
        observed.insert(peerPk.toString(), peerName);
        const QByteArray pkKey = peerPk.getByteArray();
        if (const auto it = seenPk.constFind(pkKey); it != seenPk.constEnd()) {
            result[it.value()] = std::make_tuple(peerPk, peerName, online);
            return;
        }
        seenPk.insert(pkKey, result.size());
        result.append(std::make_tuple(peerPk, peerName, online));
    });
    // 保留缺席成员的编号映射，直到退出回调消费；新协议身份覆盖复用编号。
    auto& snapshot = groupPeerPkByPeerId[groupId];
    for (auto it = idPkMap.cbegin(); it != idPkMap.cend(); ++it) snapshot.insert(it.key(), it.value());
    roster.rememberMemberRoster(account, persistentId, observed);
    const auto members = roster.getRetainedMemberRoster(account, persistentId);
    const int unconfirmed = roster.getMemberRoster(account, persistentId).size() - members.size();
    if (unconfirmed > 0)
        qtoxDiagnosticEvent("群成员", "隔离无资格凭据的历史缓存",
            QStringLiteral("群=%1 历史条目=%2 当前协议成员=%3")
                .arg(groupId).arg(unconfirmed).arg(observed.size()), 60000);
    int retained = 0;
    for (auto it = members.begin(); it != members.end(); ++it) {
        const ToxPk peer(it.key());
        if (peer.isEmpty() || seenPk.contains(peer.getByteArray())) continue;
        result.append(std::make_tuple(peer, it.value(), false));
        ++retained;
    }
    if (retained > 0)
        qtoxDiagnosticEvent("群成员", "保留离线成员", QStringLiteral("群=%1 协议成员=%2 离线保留=%3")
            .arg(groupId).arg(observed.size()).arg(retained), 60000);
    return result;
}

void Core::forgetGroupPeer(uint32_t groupId, const ToxPk& peer, const QString& name)
{
    if (peer.isEmpty() || peer == getSelfPublicKey()) return;
    const auto id = getConferencePersistentId(groupId);
    GroupInfoManager::getInstance().confirmMemberLeft(getSelfPublicKey().toString(), id, peer.toString());
    departedGroupPeers[groupId].insert(peer);
    groupProfileClaims[groupId].remove(peer);
    groupProfileBindings[groupId].remove(peer);
    verifiedGroupIdentities.remove(peer);
    memberAvatarHashes.remove(peer);
    memberAvatarPackets.discard(QString::number(groupId) + QLatin1Char(':') + peer.toString());
    qtoxDiagnosticEvent("群成员", "确认离群并清理", QStringLiteral("群=%1 身份=%2")
        .arg(groupId).arg(qtoxDiagnosticToken(peer.getByteArray())), 0);
    emit conferencePeerRemoved(groupId, peer, name);
}

ToxPk Core::lookupGroupPeerPk(uint32_t groupId, uint32_t peerId) const
{
    const auto groupIt = groupPeerPkByPeerId.constFind(groupId);
    if (groupIt == groupPeerPkByPeerId.constEnd()) {
        return {};
    }
    const auto peerIt = groupIt->constFind(peerId);
    if (peerIt == groupIt->constEnd()) {
        return {};
    }
    return peerIt.value();
}

/**
 * @brief Accept a group invite.
 * @param inviteInfo Object which contains info about group invitation
 *
 * @return Group number on success, UINT32_MAX on failure.
 */
uint32_t Core::joinConference(const ConferenceInvite& inviteInfo, const QString& password)
{
    QtoxDiagnosticScope diagnostic("接受群邀请", -1, this);
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const uint32_t friendId = inviteInfo.getFriendId();
    const QByteArray invite = inviteInfo.getInvite();
    Tox_Err_Friend_Query inviteFriendError;
    const auto inviteFriendConnection = tox_friend_get_connection_status(tox.get(), friendId, &inviteFriendError);
    qInfo().nospace() << "[GroupJoin] inviterConnection=" << int(inviteFriendConnection)
                      << " queryError=" << int(inviteFriendError);
    qtoxDiagnosticEvent("群邀请", "接受邀请开始", QStringLiteral("好友=%1 邀请字节数=%2 提供密码=%3")
        .arg(friendId).arg(invite.size()).arg(!password.isEmpty()));
    if (invite.size() < TOX_GROUP_CHAT_ID_SIZE + TOX_GROUP_PEER_PUBLIC_KEY_SIZE) {
        qtoxDiagnosticEvent("群邀请", "拒绝无效邀请", QStringLiteral("好友=%1 字节数=%2")
            .arg(friendId).arg(invite.size()), 0, true);
        return std::numeric_limits<uint32_t>::max();
    }
    const QByteArray requestedId = invite.left(TOX_GROUP_CHAT_ID_SIZE);
    // Pending groups may not yet be returned by tox's group-state queries.
    // Use the invitation's chat ID to identify an existing handshake directly.
    for (auto it = pendingGroupJoins.cbegin(); it != pendingGroupJoins.cend(); ++it) {
        const auto& pending = it.value();
        if (!pending.cookie.isEmpty()
            && pending.cookie.left(TOX_GROUP_CHAT_ID_SIZE) == requestedId
            && (password.isEmpty() || password == pending.password)) {
            emit conferenceJoinStarted(it.key(), ConferenceId(requestedId), tr("正在加入群聊"));
            return it.key();
        }
    }
    // 已选择邀请入群，就暂停按公开群搜索的兜底；密码弹窗等待期间也不能另建空群。
    // 此守卫只约束自动兜底，不限制再次接受邀请；真正入群后由 self-join 解除。
    groupRejoinGuard.markFailed(ConferenceId(requestedId).toString());
    const auto count = tox_group_get_number_groups(tox.get());
    std::vector<Tox_Group_Number> groups(count);
    if (count) tox_group_get_group_list(tox.get(), groups.data());
    // 协议列表只列出已取得群状态的群，等待入群的槽位须一起检查。
    for (auto it = pendingGroupJoins.cbegin(); it != pendingGroupJoins.cend(); ++it) {
        if (std::find(groups.begin(), groups.end(), it.key()) == groups.end())
            groups.push_back(it.key());
    }
    for (const auto existing : groups) {
        if (getConferencePersistentId(existing).getByteArray() != requestedId) continue;
        if (isGroupConnected(existing)) {
            emit conferenceJoined(existing, getConferencePersistentId(existing), QString());
            return existing;
        }
        if (pendingGroupJoins.contains(existing) && pendingGroupJoins.value(existing).cookie == invite) {
            const auto& pending = pendingGroupJoins.value(existing);
            // 重复邀请不清空已填写的密码；用户换了非空密码则重启这次握手。
            if (password.isEmpty() || password == pending.password) {
                qInfo() << "[GroupJoin] 复用等待中的邀请 群=" << existing
                        << "保留已填写密码=" << !pending.password.isEmpty();
                emit conferenceJoinStarted(existing, getConferencePersistentId(existing), tr("正在加入群聊"));
                return existing;
            }
            qInfo() << "[GroupJoin] 用户更新密码，重新开始邀请握手 群=" << existing;
        }
        // 只释放协议层已失联的同群槽位，不删除历史、群名称或头像。
        Tox_Err_Group_Leave leaveError;
        retiringGroupJoins.insert(existing);
        if (!tox_group_leave(tox.get(), existing, nullptr, 0, &leaveError)
            && leaveError != TOX_ERR_GROUP_LEAVE_GROUP_NOT_FOUND) {
            qWarning().nospace() << "[GroupJoin] releaseFailed grp=" << existing
                                << " error=" << int(leaveError);
            return UINT32_MAX;
        }
        unwatchGroupConnection(existing);
        pendingGroupJoins.remove(existing);
        departedGroupPeers.remove(existing);
        groupPeerPkByPeerId.remove(existing);
        groupProfileClaims.remove(existing);
        groupProfileBindings.remove(existing);
        lastMemberProfileSent.remove(existing);
    }
    const auto* const cookie = reinterpret_cast<const uint8_t*>(invite.data());
    const size_t cookieLength = invite.length();

    qDebug() << "Trying to accept NGC group invite from friend" << friendId;
    Tox_Err_Group_Invite_Accept error;
    const QString selfName = getUsername().isEmpty() ? tr("Tox 用户") : getUsername();
    const ToxString cName(selfName);
    /* 【关键修复】原实现把密码硬编码成 nullptr/0，于是所有加密群都永远进不去：
     * 协议层直接拒绝，且失败只走异步回调，现象就是"点同意后什么都没发生"。 */
    const ToxString cPwd(password);
    const uint8_t* const pwdData = password.isEmpty() ? nullptr : cPwd.data();
    const size_t pwdLength = password.isEmpty() ? 0 : cPwd.size();

    const uint32_t groupNumber = tox_group_invite_accept(tox.get(), friendId, cookie,
                                                         cookieLength,
                                                         cName.data(), cName.size(),
                                                         pwdData, pwdLength, &error);
    qtoxDiagnosticEvent("群邀请", "接受邀请返回", QStringLiteral("好友=%1 群=%2 错误码=%3")
        .arg(friendId).arg(groupNumber).arg(int(error)), 0, error != TOX_ERR_GROUP_INVITE_ACCEPT_OK);
    if (PARSE_ERR(error)) {
        emit saveRequest();
        const auto now = QDateTime::currentMSecsSinceEpoch();
        retiringGroupJoins.remove(groupNumber);
        pendingGroupJoins.insert(groupNumber, {now, now, friendId, invite, password, 1});
        departedGroupPeers.remove(groupNumber);
        qInfo().nospace() << "[GroupJoin] accepted grp=" << groupNumber
                          << " friend=" << friendId << " passwordProvided=" << !password.isEmpty()
                          << " waitingForSelfJoin=1";
        for (auto& message : pendingGroupMessages) {
            if (message.chatId.getByteArray() == requestedId) message.groupId = groupNumber;
        }
        emit conferenceJoinStarted(groupNumber, getConferencePersistentId(groupNumber), tr("正在加入群聊"));
        return groupNumber;
    }
    // 某些接受邀请错误会在协议层留下半成品群，必须释放，避免后续邀请被判为已加入。
    const auto remainingCount = tox_group_get_number_groups(tox.get());
    std::vector<Tox_Group_Number> remaining(remainingCount);
    if (remainingCount) tox_group_get_group_list(tox.get(), remaining.data());
    for (const auto group : remaining) {
        if (getConferencePersistentId(group).getByteArray() == requestedId
            && !pendingGroupJoins.contains(group)) {
            retiringGroupJoins.insert(group);
            Tox_Err_Group_Leave leaveError;
            tox_group_leave(tox.get(), group, nullptr, 0, &leaveError);
        }
    }
    qWarning() << "joinConference: NGC group invite accept failed, error:" << error;
    return std::numeric_limits<uint32_t>::max();
}

void Core::conferenceInviteFriend(uint32_t friendId, int groupId)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    // 【邀请补发】记录好友真实身份与连接状态，供排障；
    // 同好友同群只保留一条待重发记录（用户重复点击不叠加）
    pendingGroupInvites.erase(
        std::remove_if(pendingGroupInvites.begin(), pendingGroupInvites.end(),
                       [&](const PendingGroupInvite& p) {
                           return p.friendId == friendId && p.groupId == groupId;
                       }),
        pendingGroupInvites.end());

    const ToxPk friendPk = getFriendPublicKey(friendId);
    const bool online = isFriendOnline(friendId);
    Tox_Err_Friend_Query inviteFriendError;
    const auto inviteFriendConnection = tox_friend_get_connection_status(tox.get(), friendId, &inviteFriendError);
    qInfo().nospace() << "[GroupInvite] friendConnection=" << int(inviteFriendConnection)
                      << " queryError=" << int(inviteFriendError);
    Tox_Err_Group_Invite_Friend error;
    const bool ok = tox_group_invite_friend(tox.get(), groupId, friendId, &error);
    qtoxDiagnosticEvent("群邀请", "发送邀请返回", QStringLiteral("好友=%1 群=%2 在线=%3 成功=%4 错误码=%5")
        .arg(friendId).arg(groupId).arg(online).arg(ok).arg(int(error)), 0, !ok);
    qDebug().nospace() << "[Invite] send friend=" << friendId
                       << " pk=" << friendPk.toString().left(16)
                       << " grp=" << groupId
                       << " online=" << (online ? 1 : 0)
                       << " ok=" << ok
                       << " err=" << static_cast<int>(error);

    if (ok) {
        qDebug() << "NGC: invited friend" << friendId << "to group" << groupId;
    } else {
        qWarning() << "NGC: invite friend failed, groupId:" << groupId
                   << "friendId:" << friendId << "error:" << error;
    }

    // 无论发送是否成功都入队：成功后可能因链路抖动丢失，需重发直到好友入群；
    // 失败（离线/发送错误）则等好友上线后补发。
    //
    // 【回归修复】queuedAtMs 必须一起初始化。之前结构体加了该字段并给了
    // `= 0` 默认值，这里却仍按三参数初始化 —— 编译照过，运行期它恒为 0，
    // 于是 flushPendingGroupInvites 里 `expired = (now - queuedAtMs) > 10min`
    // 在第一次重试就恒为真，邀请刚入队就被当成"超期"丢弃。
    // 症状：第一次邀请可能成功，但补发机制完全失效
    //（对方退群后再次邀请 → 收不到任何邀请消息）。
    pendingGroupInvites.push_back(
        {friendId, groupId, 1, QDateTime::currentMSecsSinceEpoch()});
}

/* 创建群组
 *
 * 此前本函数的 type 参数（老协议的音视频类型）被直接丢弃、隐私状态硬编码为
 * "公开"，导致所有群都是公开可发现的 —— 任何拿到群 ID 的人都能直接进来。
 * 现改为真正吃下隐私类型与密码。
 *
 * 注意：隐私状态在 NGC 里**建群时确定、之后不可更改**，
 * 隐私类型沿用建群选项；密码则可由群主通过 setGroupPassword 后续修改。
 */
int Core::createConference(Group::Privacy privacy, const QString& password, uint16_t peerLimit,
                           const QString& name)
{
    qtoxDiagnosticEvent("群聊", "创建群组开始", QStringLiteral("隐私类型=%1 提供密码=%2 人数上限=%3 名称字符数=%4")
        .arg(int(privacy)).arg(!password.isEmpty()).arg(peerLimit).arg(name.size()));
    // 先取锁再调 toxcore；setGroupPassword 等需要重新加锁，故放在最后单独调用
    Tox_Err_Group_New error = TOX_ERR_GROUP_NEW_OK;
    const Tox_Group_Privacy_State privacyState = Group::PrivacySettings::toToxState(privacy);
    const QString groupName = name.trimmed().isEmpty() ? tr("新建群聊") : name.trimmed();
    if (!Group::PrivacySettings::validateName(groupName).isEmpty()
        || !Group::PrivacySettings::validatePassword(password).isEmpty()) {
        qWarning() << "[GroupCreate] 群名称或密码超过协议长度限制";
        return -1;
    }
    const QString peerName = getUsername();
    const ToxString cGroupName(groupName);
    const ToxString cPeerName(peerName);

    uint32_t groupNumber = 0;
    {
        const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
        groupNumber = tox_group_new(tox.get(), privacyState, cGroupName.data(), cGroupName.size(),
                                    cPeerName.data(), cPeerName.size(), &error);
    }

    qtoxDiagnosticEvent("群聊", "创建群组返回", QStringLiteral("群=%1 错误码=%2")
        .arg(groupNumber).arg(int(error)), 0, error != TOX_ERR_GROUP_NEW_OK);
    if (!PARSE_ERR(error)) {
        qCritical() << "Failed to create NGC group, error:" << error;
        return -1;
    }

    // 建群者即群主，随后这些设置才会被协议接受
    if (!password.isEmpty()) {
        QString errMsg;
        if (!setGroupPassword(groupNumber, password, &errMsg)) {
            qWarning().nospace() << "[GrpLog] 新建群设置密码失败 grp=" << groupNumber
                                << " 原因:" << errMsg;
        }
    }
    if (peerLimit > 0) {
        QString errMsg;
        if (!setGroupPeerLimit(groupNumber, peerLimit, &errMsg)) {
            qWarning().nospace() << "[GrpLog] 新建群设置人数上限失败 grp=" << groupNumber
                                << " 原因:" << errMsg;
        }
    }

    emit saveRequest();
    // 【自定义】创建后立刻记录本地群账，重启后即使 toxcore 无法还原也能重入
    persistGroupRecord(groupNumber);
    const ConferenceId persistentId = getConferencePersistentId(groupNumber);
    emit emptyConferenceCreated(groupNumber, persistentId, groupName);
    return static_cast<int>(groupNumber);
}

void Core::persistGroupRecord(uint32_t groupNumber)
{
    if (getConferencePersistentId(groupNumber).isEmpty()) {
        return;
    }
    const ConferenceId persistentId = getConferencePersistentId(groupNumber);
    // 获取群名（本地已记录则沿用，避免每次覆盖手改的别名）
    QString name = GroupInfoManager::getInstance().getRecordedConferenceName(persistentId);
    // NGC 可改名的是 topic（tox_group_set_topic 建的展示名），get_name 是建群固定名"新建群组"
    // 故回退链 = 本地记录 → topic(改名) → 固定名 → 兜底
    if (name.isEmpty()) {
        Tox_Err_Group_State_Query err = TOX_ERR_GROUP_STATE_QUERY_OK;
        const size_t topicSize = tox_group_get_topic_size(tox.get(), groupNumber, &err);
        if (err == TOX_ERR_GROUP_STATE_QUERY_OK && topicSize > 0) {
            std::vector<uint8_t> topicBuf(topicSize);
            tox_group_get_topic(tox.get(), groupNumber, topicBuf.data(), &err);
            if (err == TOX_ERR_GROUP_STATE_QUERY_OK) {
                name = ToxString(topicBuf.data(), topicSize).getQString();
            }
        }
    }
    if (name.isEmpty()) {
        Tox_Err_Group_State_Query err = TOX_ERR_GROUP_STATE_QUERY_OK;
        const size_t nameSize = tox_group_get_name_size(tox.get(), groupNumber, &err);
        if (err == TOX_ERR_GROUP_STATE_QUERY_OK && nameSize > 0) {
            std::vector<uint8_t> nameBuf(nameSize);
            tox_group_get_name(tox.get(), groupNumber, nameBuf.data(), &err);
            if (err == TOX_ERR_GROUP_STATE_QUERY_OK) {
                name = ToxString(nameBuf.data(), nameSize).getQString();
            }
        }
    }
    if (name.isEmpty()) {
        name = tr("群聊 %1").arg(persistentId.toString().left(8));
    }
    GroupInfoManager::getInstance().recordConference(persistentId, name);
    qDebug() << "[GroupPersist] Recorded NGC group" << groupNumber
             << "id:" << persistentId.toString().left(16) << "name:" << name;
}

void Core::emitPeerlistRefresh(uint32_t groupId)
{
    emit conferencePeerlistChanged(groupId);
}

int Core::rejoinRecordedGroups()
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    // 对本机记录、但 tox 当前群列表里没有的 public 群，按 chat_id 用 tox_group_join 重新加入。
    // 自行读取当前群列表，保证任何时刻调用都能得到"此刻仍缺哪些群"。
    const uint32_t groupCount = tox_group_get_number_groups(tox.get());
    QSet<QString> loadedPersistentIds;
    // 等待邀请握手的群不一定出现在原生已加载列表里，不能被无密码公开重入抢占。
    for (const auto& pending : pendingGroupJoins) {
        if (pending.cookie.size() >= TOX_GROUP_CHAT_ID_SIZE)
            loadedPersistentIds.insert(ConferenceId(pending.cookie.left(TOX_GROUP_CHAT_ID_SIZE)).toString());
    }
    if (groupCount > 0) {
        std::vector<Tox_Group_Number> groupNumbers(groupCount);
        tox_group_get_group_list(tox.get(), groupNumbers.data());
        for (uint32_t i = 0; i < groupCount; ++i) {
            const QString idHex = getConferencePersistentId(groupNumbers[i]).toString();
            loadedPersistentIds.insert(idHex);
            // 群确实回来了：清掉它的重入记录，下次再丢时可以重新获得完整额度
            groupRejoinGuard.markLoaded(idHex);
        }
    }

    int attempted = 0;
    const QMap<QString, QString> recorded = GroupInfoManager::getInstance().getRecordedConferences();
    for (auto it = recorded.begin(); it != recorded.end(); ++it) {
        const QString idHex = it.key();
        if (loadedPersistentIds.contains(idHex)) {
            continue; // 已在 tox 群列表里，无需重入
        }

        /* 【修复·群号漂移】join 返回成功但下一轮仍不在群列表的群，
         * 原实现会被无限当成"缺失"反复 join（最多 40 轮），
         * 导致同一 chat_id 的群编号来回变化、消息对不上人。
         * 现在每个群每会话最多尝试固定次数，用尽即判定失败并收手。 */
        if (!groupRejoinGuard.canAttempt(idHex)) {
            if (groupRejoinGuard.confirmStillMissing(idHex)) {
                qWarning().nospace() << "[GroupPersist] 群重入多次失败，本会话不再尝试 id="
                                     << idHex.left(16)
                                     << " 已尝试=" << groupRejoinGuard.attemptCount(idHex);
            }
            continue;
        }

        const QByteArray rawId = QByteArray::fromHex(idHex.toLatin1());
        if (rawId.size() != TOX_GROUP_CHAT_ID_SIZE) {
            continue;
        }
        /* 【修复·重入后自己的昵称变成群名】
         *
         * tox_group_join 的第二个参数是"我在这个群里显示成什么名字"，不是群名。
         * 原实现把本地记录的群名当成昵称传了进去，于是重新入群之后：
         *   - 别人看到我的名字是"新建群聊"这类群标题；
         *   - 我自己的昵称也被写成了群名，成员表里出现"群名当人名"的怪状。
         * 群名由群自身保存，重新入群时会自动同步回来，这里只需要传我自己的用户名。
         * 用户名取不到时退回一个固定占位，绝不能再拿群名顶替。 */
        QString selfName = getUsername();
        if (selfName.isEmpty()) {
            selfName = tr("我");
        }
        const ToxString cName(selfName);
        Tox_Err_Group_Join err;
        const uint32_t groupNumber =
            tox_group_join(tox.get(), reinterpret_cast<const uint8_t*>(rawId.constData()),
                           cName.data(), cName.size(), nullptr, 0, &err);
        ++attempted;
        groupRejoinGuard.recordAttempt(idHex);
        if (err == TOX_ERR_GROUP_JOIN_OK) {
            qDebug() << "[GroupPersist] Rejoined NGC group by chat_id, new num:" << groupNumber
                     << "id:" << idHex.left(16)
                     << "attempt:" << groupRejoinGuard.attemptCount(idHex);
            // 连上后 onGroupSelfJoin 会走 conferenceJoined 重建群界面
        } else {
            qWarning() << "[GroupPersist] Rejoin failed for group" << idHex.left(16)
                       << "error:" << err;
            // 入参层面就失败（chat_id/名字/密码非法）的，重试也不会成功，直接收手
            if (err == TOX_ERR_GROUP_JOIN_BAD_CHAT_ID
                || err == TOX_ERR_GROUP_JOIN_EMPTY
                || err == TOX_ERR_GROUP_JOIN_TOO_LONG
                || err == TOX_ERR_GROUP_JOIN_PASSWORD) {
                groupRejoinGuard.markFailed(idHex);
            }
        }
    }
    if (attempted > 0) {
        emit saveRequest();
    }
    return attempted;
}

void Core::scheduleGroupRejoin()
{
    assert(groupRejoinTimer == nullptr);

    // 【关键修复】重入必须在网络就绪后进行。原实现在 loadGroups()（onStarted 内、
    // 尚未 bootstrapDht / 一次 tox_iterate 都没跑）就调用 tox_group_join，
    // 此时没有任何通往群成员的路由，join 必然落空且无重试
    // —— 表现为"每次重启群就消失，只能靠别人重新拉"。
    groupRejoinTimer = new QTimer{this};
    groupRejoinTimer->setSingleShot(true);
    // 每 15s 尝试一次；网络就绪后执行重入，未就绪或仍有群缺失则继续重试。
    groupRejoinTimer->setInterval(15000);
    connect(groupRejoinTimer, &QTimer::timeout, this, &Core::retryGroupRejoin);
    groupRejoinTimer->start();
}

void Core::retryGroupRejoin()
{
    // 网络未就绪：等待并下轮再试（此时 join 无意义）
    if (!isConnected) {
        if (groupRejoinTimer != nullptr) {
            groupRejoinTimer->start();
        }
        return;
    }

    if (!groupRejoinNetworkReady) {
        groupRejoinNetworkReady = true;
        qDebug() << "[GroupPersist] 网络就绪，开始按 chat_id 重入本地记录群";
    }

    const int attempted = rejoinRecordedGroups();
    if (attempted == 0) {
        // 所有本地记录群都已在 tox 群列表里，重入完成，停止重试
        qDebug() << "[GroupPersist] 本地记录群已全部在列，停止重入重试";
        if (groupRejoinTimer != nullptr) {
            groupRejoinTimer->stop();
        }
        return;
    }

    // 仍有群缺失：继续重试若干轮（应对对端暂时不可达）
    if (groupRejoinTimer != nullptr) {
        ++groupRejoinRetryCount;
        groupRejoinTimer->start();
    } else {
        qWarning() << "[GroupPersist] 群重入重试达上限，仍有"
                   << attempted << "个群未回归";
    }
}

/**
 * @brief Checks if a friend is online. Unknown friends are considered offline.
 */
bool Core::isFriendOnline(uint32_t friendId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Friend_Query error;
    const Tox_Connection connection = tox_friend_get_connection_status(tox.get(), friendId, &error);
    PARSE_ERR(error);
    return connection != TOX_CONNECTION_NONE;
}

/**
 * @brief Checks if we have a friend by public key
 */
bool Core::hasFriendWithPublicKey(const ToxPk& publicKey) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    if (publicKey.isEmpty()) {
        return false;
    }

    Tox_Err_Friend_By_Public_Key error;
    (void)tox_friend_by_public_key(tox.get(), publicKey.getData(), &error);
    return PARSE_ERR(error);
}

/**
 * @brief Get the public key part of the ToxID only
 */
ToxPk Core::getFriendPublicKey(uint32_t friendNumber) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    std::vector<uint8_t> rawid(tox_public_key_size());
    Tox_Err_Friend_Get_Public_Key error;
    tox_friend_get_public_key(tox.get(), friendNumber, rawid.data(), &error);
    if (!PARSE_ERR(error)) {
        qWarning() << "getFriendPublicKey: Getting public key failed";
        return {};
    }

    return ToxPk(rawid.data());
}

/**
 * @brief Get the username of a friend
 */
QString Core::getFriendUsername(uint32_t friendNumber) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Friend_Query error;
    const size_t nameSize = tox_friend_get_name_size(tox.get(), friendNumber, &error);
    if (!PARSE_ERR(error) || (nameSize == 0u)) {
        return {};
    }

    std::vector<uint8_t> nameBuf(nameSize);
    tox_friend_get_name(tox.get(), friendNumber, nameBuf.data(), &error);
    if (!PARSE_ERR(error)) {
        return {};
    }
    return ToxString(nameBuf.data(), nameSize).getQString();
}

uint64_t Core::getMaxMessageSize()
{
    /*
     * TODO: Remove this hack; the reported max message length we receive from c-toxcore
     * as of 08-02-2019 is inaccurate, causing us to generate too large messages when splitting
     * them up.
     *
     * The inconsistency lies in c-toxcore group.c:2480 using MAX_GROUP_MESSAGE_DATA_LEN to verify
     * message size is within limit, but tox_max_message_length giving a different size limit to us.
     *
     * (uint32_t tox_max_message_length(void); declared in tox.h, unable to see explicit definition)
     */
    return tox_max_message_length() - 50;
}

QString Core::getPeerName(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Friend_By_Public_Key keyError;
    const uint32_t friendId = tox_friend_by_public_key(tox.get(), id.getData(), &keyError);
    if (!PARSE_ERR(keyError)) {
        qWarning() << "getPeerName: No such peer";
        return {};
    }

    Tox_Err_Friend_Query queryError;
    const size_t nameSize = tox_friend_get_name_size(tox.get(), friendId, &queryError);
    if (!PARSE_ERR(queryError) || (nameSize == 0u)) {
        return {};
    }

    std::vector<uint8_t> nameBuf(nameSize);
    tox_friend_get_name(tox.get(), friendId, nameBuf.data(), &queryError);
    if (!PARSE_ERR(queryError)) {
        qWarning() << "getPeerName: Can't get name of friend" << friendId;
        return {};
    }

    return ToxString(nameBuf.data(), nameSize).getQString();
}

/**
 * @brief Sets the NoSpam value to prevent friend request spam
 * @param nospam an arbitrary which becomes part of the Tox ID
 */
void Core::setNospam(uint32_t nospam)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    tox_self_set_nospam(tox.get(), nospam);
    emit idSet(getSelfId());
}

// ========== NGC 群聊辅助方法 ==========

/**
 * @brief 检查当前用户是否为群的 Founder（建群者）
 */
bool Core::isGroupFounder(uint32_t groupId) const
{
    return getGroupSelfRole(groupId) == TOX_GROUP_ROLE_FOUNDER;
}

/**
 * @brief 检查当前用户是否为群的 Moderator 或更高
 */
bool Core::isGroupModerator(uint32_t groupId) const
{
    const Tox_Group_Role role = getGroupSelfRole(groupId);
    return role == TOX_GROUP_ROLE_FOUNDER || role == TOX_GROUP_ROLE_MODERATOR;
}

/**
 * @brief 获取当前用户在群中的角色
 */
Tox_Group_Role Core::getGroupSelfRole(uint32_t groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
    Tox_Err_Group_Self_Query err = TOX_ERR_GROUP_SELF_QUERY_OK;
    const auto role = tox_group_self_get_role(tox.get(), groupId, &err);
    return err == TOX_ERR_GROUP_SELF_QUERY_OK ? role : TOX_GROUP_ROLE_USER;
}

/**
 * @brief 获取群中指定成员的公开角色（群主/管理员/普通成员）
 */
Tox_Group_Role Core::getGroupPeerRole(uint32_t groupId, uint32_t peerNumber) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
    Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
    return tox_group_peer_get_role(tox.get(), groupId, peerNumber, &err);
}

/**
 * @brief 根据成员公钥查找其在群中的编号，未找到返回 UINT32_MAX
 */
/* ================= NGC 群组原生管理封装 =================
 *
 * 这一层只负责"调 toxcore + 把错误码翻成人话"，不做任何策略判断。
 * 能不能踢、踢完刷不刷界面这类决策放在 src/core/group/ 组件里，
 * 避免权限逻辑散落在核心层。
 */

/** 踢出群成员：走协议层，真正把对方从群里移除并同步给所有成员 */
bool Core::kickGroupPeer(uint32_t groupId, uint32_t peerNumber, QString* errorMessage)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const ToxPk target = getConferencePeerPk(groupId, peerNumber);
    const QString name = getConferencePeerName(groupId, peerNumber);
    Tox_Err_Group_Kick_Peer err = TOX_ERR_GROUP_KICK_PEER_OK;
    const bool ok = tox_group_kick_peer(tox.get(), groupId, peerNumber, &err);

    if (!ok && errorMessage != nullptr) {
        switch (err) {
        case TOX_ERR_GROUP_KICK_PEER_GROUP_NOT_FOUND:
            *errorMessage = tr("群不存在，可能已解散");
            break;
        case TOX_ERR_GROUP_KICK_PEER_PEER_NOT_FOUND:
            *errorMessage = tr("该成员已不在群里");
            break;
        case TOX_ERR_GROUP_KICK_PEER_PERMISSIONS:
            *errorMessage = tr("只有群主或管理员可以移出成员");
            break;
        case TOX_ERR_GROUP_KICK_PEER_SELF:
            *errorMessage = tr("不能移出自己");
            break;
        case TOX_ERR_GROUP_KICK_PEER_FAIL_SEND:
            *errorMessage = tr("群连接失败，请检查网络后重试");
            break;
        default:
            *errorMessage = tr("移出成员失败（错误码 %1）").arg(static_cast<int>(err));
            break;
        }
    }
    if (ok) {
        forgetGroupPeer(groupId, target, name);
        emit saveRequest();
    }
    return ok;
}

/** 设置成员角色：走协议层，权限由协议保证 */
bool Core::setGroupPeerRole(uint32_t groupId, uint32_t peerNumber, Tox_Group_Role role,
                            QString* errorMessage)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_Set_Role err = TOX_ERR_GROUP_SET_ROLE_OK;
    const bool ok = tox_group_set_role(tox.get(), groupId, peerNumber, role, &err);

    if (!ok && errorMessage != nullptr) {
        switch (err) {
        case TOX_ERR_GROUP_SET_ROLE_GROUP_NOT_FOUND:
            *errorMessage = tr("群不存在，可能已解散");
            break;
        case TOX_ERR_GROUP_SET_ROLE_PEER_NOT_FOUND:
            *errorMessage = tr("该成员已不在群里");
            break;
        case TOX_ERR_GROUP_SET_ROLE_PERMISSIONS:
            *errorMessage = tr("只有群主可以设置管理员");
            break;
        case TOX_ERR_GROUP_SET_ROLE_ASSIGNMENT:
            *errorMessage = tr("不能直接指定该角色");
            break;
        case TOX_ERR_GROUP_SET_ROLE_SELF:
            *errorMessage = tr("不能修改自己的权限");
            break;
        case TOX_ERR_GROUP_SET_ROLE_FAIL_ACTION:
            *errorMessage = tr("群主状态异常，暂时无法设置管理员");
            break;
        default:
            *errorMessage = tr("设置管理员失败（错误码 %1）").arg(static_cast<int>(err));
            break;
        }
    }
    return ok;
}

/** 设置/修改群密码：传空字符串表示取消密码 */
bool Core::setGroupPassword(uint32_t groupId, const QString& password, QString* errorMessage)
{
    const QString validation = Group::PrivacySettings::validatePassword(password);
    if (!validation.isEmpty()) {
        if (errorMessage) *errorMessage = validation;
        return false;
    }
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const QByteArray bytes = password.toUtf8();
    Tox_Err_Group_Set_Password err = TOX_ERR_GROUP_SET_PASSWORD_OK;
    const bool ok = tox_group_set_password(tox.get(), groupId,
                                           reinterpret_cast<const uint8_t*>(bytes.constData()),
                                           static_cast<size_t>(bytes.size()), &err);

    if (!ok && errorMessage != nullptr) {
        switch (err) {
        case TOX_ERR_GROUP_SET_PASSWORD_GROUP_NOT_FOUND:
            *errorMessage = tr("群不存在，可能已解散");
            break;
        case TOX_ERR_GROUP_SET_PASSWORD_PERMISSIONS:
            *errorMessage = tr("只有群主可以设置密码");
            break;
        case TOX_ERR_GROUP_SET_PASSWORD_TOO_LONG:
            *errorMessage = tr("密码太长");
            break;
        case TOX_ERR_GROUP_SET_PASSWORD_DISCONNECTED:
            *errorMessage = tr("群连接已断开，请稍后重试");
            break;
        default:
            *errorMessage = tr("设置密码失败（错误码 %1）").arg(static_cast<int>(err));
            break;
        }
    }
    if (ok) {
        emit saveRequest();
        qInfo() << "[GroupPassword] 群密码已更新并请求保存 群=" << groupId
                << "启用密码=" << !password.isEmpty();
    } else {
        qWarning() << "[GroupPassword] 设置失败 群=" << groupId << "错误码=" << int(err);
    }
    return ok;
}

/** 设置人数上限 */
bool Core::setGroupPeerLimit(uint32_t groupId, uint16_t peerLimit, QString* errorMessage)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_Set_Peer_Limit err = TOX_ERR_GROUP_SET_PEER_LIMIT_OK;
    const bool ok = tox_group_set_peer_limit(tox.get(), groupId, peerLimit, &err);

    if (!ok && errorMessage != nullptr) {
        switch (err) {
        case TOX_ERR_GROUP_SET_PEER_LIMIT_GROUP_NOT_FOUND:
            *errorMessage = tr("群不存在，可能已解散");
            break;
        case TOX_ERR_GROUP_SET_PEER_LIMIT_PERMISSIONS:
            *errorMessage = tr("只有群主可以设置人数上限");
            break;
        case TOX_ERR_GROUP_SET_PEER_LIMIT_DISCONNECTED:
            *errorMessage = tr("群连接已断开，请稍后重试");
            break;
        default:
            *errorMessage = tr("设置人数上限失败（错误码 %1）").arg(static_cast<int>(err));
            break;
        }
    }
    return ok;
}

/** 锁定/解锁群话题（仅允许管理员改群名） */
bool Core::setGroupTopicLockEnabled(uint32_t groupId, bool enabled, QString* errorMessage)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_Set_Topic_Lock err = TOX_ERR_GROUP_SET_TOPIC_LOCK_OK;
    const bool ok = tox_group_set_topic_lock(
        tox.get(), groupId, enabled ? TOX_GROUP_TOPIC_LOCK_ENABLED : TOX_GROUP_TOPIC_LOCK_DISABLED, &err);

    if (!ok && errorMessage != nullptr) {
        switch (err) {
        case TOX_ERR_GROUP_SET_TOPIC_LOCK_GROUP_NOT_FOUND:
            *errorMessage = tr("群不存在，可能已解散");
            break;
        case TOX_ERR_GROUP_SET_TOPIC_LOCK_PERMISSIONS:
            *errorMessage = tr("只有群主可以锁定群名");
            break;
        case TOX_ERR_GROUP_SET_TOPIC_LOCK_INVALID:
            *errorMessage = tr("群名锁定状态无效");
            break;
        case TOX_ERR_GROUP_SET_TOPIC_LOCK_DISCONNECTED:
            *errorMessage = tr("群连接已断开，请稍后重试");
            break;
        default:
            *errorMessage = tr("设置群名锁定失败（错误码 %1）").arg(static_cast<int>(err));
            break;
        }
    }
    return ok;
}

/** 群内私聊：协议层保证只有目标成员收得到 */
bool Core::sendGroupPrivateMessage(uint32_t groupId, uint32_t peerNumber, const QString& content,
                                   bool isAction, QString* errorMessage)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    const QByteArray bytes = content.toUtf8();
    if (bytes.isEmpty()) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("消息内容为空");
        }
        return false;
    }

    Tox_Err_Group_Send_Private_Message err = TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_OK;
    tox_group_send_private_message(
        tox.get(), groupId, peerNumber, isAction ? TOX_MESSAGE_TYPE_ACTION : TOX_MESSAGE_TYPE_NORMAL,
        reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size()), &err);

    if (err != TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_OK) {
        if (errorMessage != nullptr) {
            switch (err) {
            case TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_GROUP_NOT_FOUND:
                *errorMessage = tr("群不存在，可能已解散");
                break;
            case TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_PEER_NOT_FOUND:
                *errorMessage = tr("该成员已不在群里");
                break;
            case TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_EMPTY:
                *errorMessage = tr("消息内容为空");
                break;
            case TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_TOO_LONG:
                *errorMessage = tr("消息太长，拆成几条发吧");
                break;
            case TOX_ERR_GROUP_SEND_PRIVATE_MESSAGE_DISCONNECTED:
                *errorMessage = tr("群连接已断开，请稍后重试");
                break;
            default:
                *errorMessage = tr("发送私聊失败（错误码 %1）").arg(static_cast<int>(err));
                break;
            }
        }
        return false;
    }

    return true;
}

/** 断线后重新连接群组 */
bool Core::reconnectGroup(uint32_t groupId, QString* errorMessage)
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_Reconnect err = TOX_ERR_GROUP_RECONNECT_OK;
    const bool ok = tox_group_reconnect(tox.get(), groupId, &err);

    if (!ok && errorMessage != nullptr) {
        switch (err) {
        case TOX_ERR_GROUP_RECONNECT_GROUP_NOT_FOUND:
            *errorMessage = tr("群不存在，可能已解散");
            break;
        default:
            *errorMessage = tr("重新连接群组失败（错误码 %1）").arg(static_cast<int>(err));
            break;
        }
    }
    return ok;
}

/** 群是否已连上（成员表有意义的前提）——供 Group::PeerSync 使用 */
bool Core::isGroupPeerConnectedForSync(uint32_t groupId)
{
    return isGroupPeerConnected(static_cast<int>(groupId));
}

/** 把掉线期间暂存的消息冲出去——供 Group::PeerSync 使用 */
void Core::flushPendingGroupMessagesForSync(uint32_t groupId)
{
    if (!isGroupPeerConnected(groupId) || pendingGroupMessages.empty()) {
        return;
    }
    qDebug() << "[GrpSend] flushing pending messages for grp=" << groupId;
    flushPendingGroupMessages(groupId);
}

/** 让指定群纳入掉线自动重连的监控范围 */
void Core::watchGroupConnection(uint32_t groupId)
{
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, groupId] {
            if (!getConferencePersistentId(groupId).isEmpty()) watchGroupConnection(groupId);
        }, Qt::QueuedConnection);
        return;
    }
    if (groupHealthMonitor == nullptr) {
        groupHealthMonitor = new Group::HealthMonitor(*this);
        // 监控器信号转成 Core 信号，便于会话层统一接收
        connect(groupHealthMonitor, &Group::HealthMonitor::conferenceReconnectRequested, this,
                &Core::conferenceReconnectRequested);
        groupHealthMonitor->start();
    }
    groupHealthMonitor->watchGroup(groupId);
}

/** 群退群/解散后移出监控 */
void Core::unwatchGroupConnection(uint32_t groupId)
{
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, groupId] { unwatchGroupConnection(groupId); }, Qt::QueuedConnection);
        return;
    }
    if (groupHealthMonitor != nullptr) {
        groupHealthMonitor->forgetGroup(groupId);
    }
}

/** 查询群是否仍连接（断线健康检查用） */
bool Core::isGroupConnected(uint32_t groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};
    // 新入群必须等待 self-join 回调确认，不能把等待中的槽当成已连接。
    if (pendingGroupJoins.contains(groupId) || retiringGroupJoins.contains(groupId)) return false;

    Tox_Err_Group_Is_Connected err = TOX_ERR_GROUP_IS_CONNECTED_OK;
    return tox_group_is_connected(tox.get(), groupId, &err)
           && err == TOX_ERR_GROUP_IS_CONNECTED_OK;
}

/** 读取当前人数上限 */
uint16_t Core::getGroupPeerLimit(uint32_t groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_State_Query err = TOX_ERR_GROUP_STATE_QUERY_OK;
    const uint16_t limit = tox_group_get_peer_limit(tox.get(), groupId, &err);
    return err == TOX_ERR_GROUP_STATE_QUERY_OK ? limit : 0;
}

/** 读取当前群名锁定状态 */
bool Core::getGroupTopicLockEnabled(uint32_t groupId) const
{
    const QMutexLocker<QRecursiveMutex> ml{&coreLoopLock};

    Tox_Err_Group_State_Query err = TOX_ERR_GROUP_STATE_QUERY_OK;
    const Tox_Group_Topic_Lock lock = tox_group_get_topic_lock(tox.get(), groupId, &err);
    return err == TOX_ERR_GROUP_STATE_QUERY_OK && lock == TOX_GROUP_TOPIC_LOCK_ENABLED;
}

uint32_t Core::getConferencePeerNumber(uint32_t groupId, const ToxPk& pk) const
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    uint32_t result = UINT32_MAX;
    Group::PeerEnumerator::forEach(tox.get(), groupId, [&](const Group::PeerEnumerator::Peer& peer) {
        if (peer.hasPublicKey && peer.publicKey == pk) result = peer.peerId;
    });
    return result;
}

// 群内公钥与好友公钥只能通过群连接及好友加密控制通道共同确认，不能按名字关联。
ToxPk Core::resolveGroupMemberIdentity(const ToxPk& peer) const
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    const auto current = verifiedGroupIdentities.constFind(peer);
    if (current != verifiedGroupIdentities.cend()) return current.value();
    const QString saved = GroupInfoManager::getInstance().getMemberIdentity(
        getSelfPublicKey().toString(), peer.toString());
    return saved.isEmpty() ? peer : ToxPk(saved);
}

void Core::sendGroupProfileBinding(uint32_t friendId, uint32_t groupId)
{
    uint8_t pk[TOX_GROUP_PEER_PUBLIC_KEY_SIZE];
    Tox_Err_Group_Self_Query error;
    if (!tox_group_self_get_public_key(tox.get(), groupId, pk, &error)) return;
    // 原生加密无损数据通道不经过聊天正文，旧客户端也不会显示成乱码。
    QByteArray frame(1, char(0xBC));
    frame += "QTGP1";
    frame += getConferencePersistentId(groupId).getByteArray().toHex();
    frame += QByteArray(reinterpret_cast<const char*>(pk), sizeof(pk)).toHex();
    Tox_Err_Friend_Custom_Packet packetError;
    tox_friend_send_lossless_packet(tox.get(), friendId,
        reinterpret_cast<const uint8_t*>(frame.constData()), frame.size(), &packetError);
}

void Core::onFriendLosslessPacket(Tox*, uint32_t friendId, const uint8_t* data, size_t length, void* userData)
{
    if (!data || length == 0 || !userData) {
        return;
    }
    auto* core = static_cast<Core*>(userData);
    const QByteArrayView packet(reinterpret_cast<const char*>(data), static_cast<qsizetype>(length));
    if (static_cast<uint8_t>(data[0]) == FriendControlProtocol::kPacketId) {
        if (const auto decoded = FriendControlProtocol::decodeLosslessPacket(packet)) {
            core->dispatchFriendControlFrame(friendId, *decoded, int(FriendControlProtocol::kPacketId));
        }
        return;
    }
    const QByteArray frame(reinterpret_cast<const char*>(data), qsizetype(length));
    if (RemoteControl::isRemoteControlPacket(frame)) {
        emit core->friendRemoteControlPacket(friendId, frame);
        return;
    }
    if (SharedFile::isSharedFilePacket(frame)) {
        emit core->friendSharedFilePacket(friendId, frame);
        return;
    }
    if (length == 134 && static_cast<uint8_t>(data[0]) == FriendControlProtocol::kGroupBindingPacketId
        && packet.sliced(1, 5) == QByteArrayView("QTGP1", 5)) {
        core->acceptGroupProfileBinding(friendId, QByteArray(reinterpret_cast<const char*>(data + 6), 128));
    }
}

bool Core::sendRemoteControlPacket(uint32_t friendId, const QByteArray& packet)
{
    if (QThread::currentThread() != coreThread.get()) {
        QMetaObject::invokeMethod(this, [this, friendId, packet] {
            sendRemoteControlPacket(friendId, packet);
        }, Qt::QueuedConnection);
        return true;
    }
    const QMutexLocker<QRecursiveMutex> locker{&coreLoopLock};
    if (!tox || !RemoteControl::isRemoteControlPacket(packet)) {
        qWarning() << "[RemoteControl] sendRemoteControlPacket dropped invalid/no-tox friend=" << friendId
                   << "size=" << packet.size();
        return false;
    }
    Tox_Err_Friend_Custom_Packet err;
    const bool ok = tox_friend_send_lossless_packet(
        tox.get(), friendId, reinterpret_cast<const uint8_t*>(packet.constData()),
        static_cast<size_t>(packet.size()), &err);
    if (!ok || err != TOX_ERR_FRIEND_CUSTOM_PACKET_OK) {
        qWarning() << "[RemoteControl] tox_friend_send_lossless_packet failed friend=" << friendId
                   << "size=" << packet.size() << "err=" << static_cast<int>(err);
        return false;
    }
    return true;
}

bool Core::sendSharedFilePacket(uint32_t friendId, const QByteArray& packet)
{
    if (QThread::currentThread() != coreThread.get()) {
        QMetaObject::invokeMethod(this, [this, friendId, packet] {
            sendSharedFilePacket(friendId, packet);
        }, Qt::QueuedConnection);
        return true;
    }
    const QMutexLocker<QRecursiveMutex> locker{&coreLoopLock};
    if (!tox || !SharedFile::isSharedFilePacket(packet)) {
        return false;
    }
    Tox_Err_Friend_Custom_Packet err;
    const bool ok = tox_friend_send_lossless_packet(
        tox.get(), friendId, reinterpret_cast<const uint8_t*>(packet.constData()),
        static_cast<size_t>(packet.size()), &err);
    if (!ok || err != TOX_ERR_FRIEND_CUSTOM_PACKET_OK) {
        qWarning() << "[SharedFile] tox_friend_send_lossless_packet failed friend=" << friendId
                   << "size=" << packet.size() << "err=" << static_cast<int>(err);
        return false;
    }
    return true;
}

void Core::acceptGroupProfileBinding(uint32_t friendId, const QByteArray& body)
{
    if (body.size() != 128 || !std::all_of(body.cbegin(), body.cend(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        })) return;
    const auto id = QByteArray::fromHex(body.left(64));
    const ToxPk peer(QByteArray::fromHex(body.mid(64)));
    const auto count = tox_group_get_number_groups(tox.get());
    std::vector<Tox_Group_Number> groups(count);
    if (count) tox_group_get_group_list(tox.get(), groups.data());
    for (const auto groupId : groups) {
        if (getConferencePersistentId(groupId).getByteArray() != id) continue;
        auto& bindings = groupProfileBindings[groupId];
        if (!bindings.contains(peer) && bindings.size() >= 1024) return;
        bindings.insert(peer, getFriendPublicKey(friendId));
        verifyGroupProfileBinding(groupId, peer);
        return;
    }
}

void Core::verifyGroupProfileBinding(uint32_t groupId, const ToxPk& peer)
{
    const auto claimed = groupProfileClaims.value(groupId).value(peer);
    const auto bound = groupProfileBindings.value(groupId).value(peer);
    if (claimed.isEmpty() || claimed != bound) return;
    const bool alreadyVerified = verifiedGroupIdentities.value(peer) == claimed;
    if (!verifiedGroupIdentities.contains(peer) && verifiedGroupIdentities.size() >= 4096)
        verifiedGroupIdentities.erase(verifiedGroupIdentities.begin());
    verifiedGroupIdentities.insert(peer, claimed);
    const auto replaced = GroupInfoManager::getInstance().confirmMemberIdentity(
        getSelfPublicKey().toString(), getConferencePersistentId(groupId), peer.toString(), claimed.toString());
    for (const auto& old : replaced) forgetGroupPeer(groupId, ToxPk(old));
    if (alreadyVerified && replaced.isEmpty()) return;
    emit conferenceMemberIdentityChanged(peer);
    emit conferencePeerlistChanged(groupId);
}

void Core::requestGroupMemberProfiles(uint32_t groupId)
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    if (!isGroupConnected(groupId)) return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto id = getConferencePersistentId(groupId);
    const auto elapsed = now - lastMemberProfileRequested.value(groupId, 0);
    if (elapsed < 5000) {
        if (!memberProfileRequestsPending.contains(groupId)) {
            memberProfileRequestsPending.insert(groupId);
            QTimer::singleShot(int(5001 - elapsed), this, [this, groupId, id] {
                memberProfileRequestsPending.remove(groupId);
                if (getConferencePersistentId(groupId) == id) requestGroupMemberProfiles(groupId);
            });
        }
        return;
    }
    Tox_Err_Group_Self_Query error;
    const auto self = tox_group_self_get_peer_id(tox.get(), groupId, &error);
    if (error != TOX_ERR_GROUP_SELF_QUERY_OK) return;
    int count = 0;
    Group::PeerEnumerator::forEach(tox.get(), groupId, [&](const Group::PeerEnumerator::Peer& peer) {
        if (!peer.hasPublicKey || peer.peerId == self || departedGroupPeers.value(groupId).contains(peer.publicKey)) return;
        memberAvatarHashes.remove(peer.publicKey); // 允许补回先前未成功解码或落盘的同摘要头像。
        QByteArray request(1, Group::MemberProfilePackets::Request);
        request += peer.publicKey.getByteArray();
        sendGroupProfilePacket(groupId, id, request, memberAvatarGeneration);
        ++count;
    });
    if (count > 0) lastMemberProfileRequested.insert(groupId, now);
    qtoxDiagnosticEvent("群成员资料", "请求群内头像同步", QStringLiteral("群=%1 成员数=%2").arg(groupId).arg(count), 5000);
}

void Core::setGroupMemberAvatar(const QByteArray& avatar)
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    if (avatar.size() > Group::MemberProfilePackets::MaxBytes) return;
    localMemberAvatar = avatar;
    ++memberAvatarGeneration;
    lastMemberProfileSent.clear();
    const auto count = tox_group_get_number_groups(tox.get());
    std::vector<Tox_Group_Number> groups(count);
    if (count) tox_group_get_group_list(tox.get(), groups.data());
    for (const auto group : groups) publishGroupMemberProfile(group);
}

void Core::publishGroupMemberProfile(uint32_t groupId)
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    if (!isGroupConnected(groupId)) return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (now - lastMemberProfileSent.value(groupId, 0) < 1000) return;
    lastMemberProfileSent.insert(groupId, now);
    const auto hello = groupMemberHello();
    const auto id = getConferencePersistentId(groupId);
    const auto generation = memberAvatarGeneration;
    sendGroupProfilePacket(groupId, id, hello, generation);
    const auto packets = Group::MemberProfilePackets::avatarPackets(localMemberAvatar);
    for (int i = 0; i < packets.size(); ++i) {
        const auto packet = packets.at(i);
        QTimer::singleShot(100 + (i / 4) * 100, this, [this, groupId, id, packet, generation] {
            sendGroupProfilePacket(groupId, id, packet, generation);
        });
    }
}

QByteArray Core::groupMemberHello() const
{
    QByteArray hello(1, Group::MemberProfilePackets::Hello);
    hello += getSelfPublicKey().getByteArray();
    hello += QCryptographicHash::hash(localMemberAvatar, QCryptographicHash::Sha256);
    return hello;
}

void Core::sendGroupProfilePacket(uint32_t groupId, const ConferenceId& id, const QByteArray& packet,
                                  quint64 generation, int retries)
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    if (generation != memberAvatarGeneration || getConferencePersistentId(groupId) != id
        || !isGroupConnected(groupId)) return;
    Tox_Err_Group_Send_Custom_Packet error;
    if (tox_group_send_custom_packet(tox.get(), groupId, true,
            reinterpret_cast<const uint8_t*>(packet.constData()), packet.size(), &error)) return;
    // 不能在核心线程睡眠等队列：只有继续 tox_iterate 才能真正排空发送队列。
    if (error == TOX_ERR_GROUP_SEND_CUSTOM_PACKET_FAIL_SEND && retries > 0) {
        QTimer::singleShot(200, this, [this, groupId, id, packet, generation, retries] {
            sendGroupProfilePacket(groupId, id, packet, generation, retries - 1);
        });
    } else {
        lastMemberProfileSent.remove(groupId);
    }
}

void Core::failGroupJoin(uint32_t groupId, const QString& reason)
{
    qtoxDiagnosticEvent("群邀请", "释放失败入群槽", QStringLiteral("群=%1 允许再次邀请=1 原因字符数=%2")
        .arg(groupId).arg(reason.size()), 0, true);
    QtoxDiagnosticScope diagnostic("清理失败的入群尝试", groupId, this);
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    const auto chatId = getConferencePersistentId(groupId);
    if (!chatId.isEmpty()) groupRejoinGuard.markFailed(chatId.toString());
    pendingGroupJoins.remove(groupId);
    unwatchGroupConnection(groupId);
    retiringGroupJoins.insert(groupId);
    Tox_Err_Group_Leave error;
    const bool released = tox_group_leave(tox.get(), groupId, nullptr, 0, &error);
    if (error == TOX_ERR_GROUP_LEAVE_GROUP_NOT_FOUND) retiringGroupJoins.remove(groupId);
    departedGroupPeers.remove(groupId);
    groupPeerPkByPeerId.remove(groupId);
    groupProfileClaims.remove(groupId);
    groupProfileBindings.remove(groupId);
    lastMemberProfileSent.remove(groupId);
    qInfo().nospace() << "[GroupJoin] failedAttemptReleased grp=" << groupId
                      << " leaveAccepted=" << released << " error=" << int(error)
                      << " newInvitationAllowed=1";
    emit saveRequest();
    emit conferenceJoinFailed(groupId, reason);
}

void Core::checkPendingGroupJoins()
{
    // 退群标记只维持到协议槽真正释放，不累积失败次数，也不限制下一张邀请。
    for (auto it = retiringGroupJoins.begin(); it != retiringGroupJoins.end();) {
        uint8_t id[TOX_GROUP_CHAT_ID_SIZE];
        if (!tox_group_get_chat_id(tox.get(), *it, id, nullptr)) it = retiringGroupJoins.erase(it);
        else ++it;
    }
    const auto pending = pendingGroupJoins;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = pending.constBegin(); it != pending.constEnd(); ++it) {
        if (!pendingGroupJoins.contains(it.key())) continue;
        const auto state = it.value();
        if (now - state.startedAt >= 120000) {
            qtoxDiagnosticEvent("群邀请", "入群超时", QStringLiteral("群=%1 尝试次数=%2 等待毫秒=%3")
                .arg(it.key()).arg(state.attempts).arg(now - state.startedAt), 0, true);
            qWarning().nospace() << "[GroupJoin] timeout grp=" << it.key()
                                << " attempts=" << state.attempts;
            failGroupJoin(it.key(), tr("入群连接超时，可以再次接受新的邀请重试。"));
        } else if (now - state.attemptStartedAt >= (state.attempts == 1 ? 15000 : 30000)
                   && state.attempts < 3
                   && isFriendOnline(state.friendId)) {
            // 私有群握手可能丢失；沿用用户已同意的邀请及密码重试，不改为公开入群。
            // 保留“尚未完成”的状态，防止通信库把 CONNECTING 误报为已连接。
            pendingGroupJoins[it.key()].cookie.clear();
            const auto group = joinConference(ConferenceInvite(state.friendId, 0, state.cookie),
                                              state.password);
            if (group != UINT32_MAX && pendingGroupJoins.contains(group)) {
                auto& next = pendingGroupJoins[group];
                next.startedAt = state.startedAt;
                next.attempts = state.attempts + 1;
                qtoxDiagnosticEvent("群邀请", "重新入群尝试", QStringLiteral("原群=%1 新群=%2 次数=%3")
                    .arg(it.key()).arg(group).arg(next.attempts));
                qInfo().nospace() << "[GroupJoin] retry oldGrp=" << it.key()
                                  << " grp=" << group << " attempt=" << next.attempts;
            } else if (group == UINT32_MAX) {
                qWarning().nospace() << "[GroupJoin] retryFailed grp=" << it.key();
                if (pendingGroupJoins.contains(it.key())) {
                    // 旧槽释放失败仍然有效，恢复状态并计入限次，避免每次循环重试刷日志。
                    auto next = state;
                    next.attemptStartedAt = now;
                    ++next.attempts;
                    pendingGroupJoins[it.key()] = next;
                } else {
                    failGroupJoin(it.key(), tr("入群重试失败，可以再次接受新的邀请重试。"));
                }
            }
        }
    }
    // 从存档恢复的群可能没有 self-join 回调；首次恢复连接时也要发布成员资料。
    if (now - lastMemberProfileSweep >= 5000) {
        lastMemberProfileSweep = now;
        const auto count = tox_group_get_number_groups(tox.get());
        std::vector<Tox_Group_Number> groups(count);
        if (count) tox_group_get_group_list(tox.get(), groups.data());
        for (const auto group : groups) {
            if (!isGroupConnected(group)) {
                lastMemberProfileSent.remove(group);
                lastMemberProfileHelloAt.remove(group);
            } else if (!lastMemberProfileSent.contains(group)) {
                publishGroupMemberProfile(group);
                lastMemberProfileHelloAt.insert(group, now);
            } else if (now - lastMemberProfileHelloAt.value(group, 0)
                       >= Group::MemberProfilePackets::HelloIntervalMs) {
                lastMemberProfileHelloAt.insert(group, now);
                sendGroupProfilePacket(group, getConferencePersistentId(group), groupMemberHello(), memberAvatarGeneration);
            }
        }
    }
}

bool Core::sendConferenceTyping(uint32_t groupId, bool typing)
{
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    if (!tox || !isGroupConnected(groupId)) return false;
    const QByteArray packet = Group::TypingPackets::encode(typing);
    Tox_Err_Group_Send_Custom_Packet error;
    return tox_group_send_custom_packet(tox.get(), groupId, true,
        reinterpret_cast<const uint8_t*>(packet.constData()), packet.size(), &error);
}

bool Core::sendGroupVoicePacket(uint32_t groupId, const QByteArray& packet, bool lossless)
{
    if (packet.isEmpty() || packet.size() > TOX_MAX_CUSTOM_PACKET_SIZE) return false;
    const QMutexLocker<QRecursiveMutex> lock{&coreLoopLock};
    if (!tox || !isGroupConnected(groupId)) return false;
    Tox_Err_Group_Send_Custom_Packet error;
    return tox_group_send_custom_packet(tox.get(), groupId, lossless,
        reinterpret_cast<const uint8_t*>(packet.constData()), packet.size(), &error);
}
