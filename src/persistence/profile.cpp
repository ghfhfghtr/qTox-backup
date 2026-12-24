/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/untrustedimage.h"
#include "profile.h"
#include "src/audio/voicechanger/modelassets.h"
#include "db/historydiagnostics.h"
#include "recoveryvault.h"
#include <QImageReader>
#include <QBuffer>

#include "errorlogpath.h"
#include "diagnostictimer.h"
#include "profilelocker.h"
#include "settings.h"

#include "src/core/conferenceid.h"
#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/core/corefile.h"
#include "src/net/avatarbroadcaster.h"
#include "util/errorlog.h"
#include "src/net/bootstrapnodeupdater.h"
#include "src/nexus.h"
#include "src/widget/tool/identicon.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/widget.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QNetworkProxy>
#include <QSaveFile>
#include <QThread>
#include <QTimer>

static void crashLog(const char* msg)
{
    qtoxDiagnosticTrace("interaction", "%s", msg);
}

#include <cassert>
#include <memory>
#include <sodium.h>
#include <utility>

namespace {
enum class LoadToxDataError
{
    OK = 0,
    FILE_NOT_FOUND,
    COULD_NOT_READ_FILE,
    FILE_IS_EMPTY,
    ENCRYPTED_NO_PASSWORD,
    COULD_NOT_DERIVE_KEY,
    DECRYPTION_FAILED,
    DECRYPT_UNENCRYPTED_FILE
};

enum class CreateToxDataError
{
    OK = 0,
    COULD_NOT_DERIVE_KEY,
    PROFILE_LOCKED,
    ALREADY_EXISTS,
    LOCK_FAILED
};

/**
 * Loads tox data from a file.
 * @param password The password to use to unlock the tox file.
 * @param filePath The path to the tox save file.
 * @param data A QByteArray reference where data will be stored.
 * @param error A LoadToxDataError enum value indicating operation result.
 * @return Pointer to the tox encryption key.
 */
std::tuple<std::unique_ptr<ToxEncrypt>, const QByteArray, const LoadToxDataError>
loadToxData(const QString& password, const QString& filePath)
{
    std::unique_ptr<ToxEncrypt> tmpKey;
    qint64 fileSize = 0;

    QFile saveFile(filePath);
    qDebug() << "Loading tox save" << filePath;

    if (!saveFile.exists()) {
        return {nullptr, QByteArray{}, LoadToxDataError::FILE_NOT_FOUND};
    }

    if (!saveFile.open(QIODevice::ReadOnly)) {
        return {nullptr, QByteArray{}, LoadToxDataError::COULD_NOT_READ_FILE};
    }

    fileSize = saveFile.size();
    if (fileSize <= 0) {
        return {nullptr, QByteArray{}, LoadToxDataError::FILE_IS_EMPTY};
    }

    auto data = saveFile.readAll();
    if (ToxEncrypt::isEncrypted(data)) {
        if (password.isEmpty()) {
            return {nullptr, QByteArray{}, LoadToxDataError::ENCRYPTED_NO_PASSWORD};
        }

        tmpKey = ToxEncrypt::makeToxEncrypt(password, data);
        if (!tmpKey) {
            return {nullptr, QByteArray{}, LoadToxDataError::COULD_NOT_DERIVE_KEY};
        }

        data = tmpKey->decrypt(data);
        if (data.isEmpty()) {
            return {nullptr, QByteArray{}, LoadToxDataError::DECRYPTION_FAILED};
        }
    }

    return {std::move(tmpKey), data, LoadToxDataError::OK};
}

/**
 * Create a new tox data save file.
 * @param name The name to use for the new data file.
 * @param password The password to encrypt the data file with, if any.
 * @param error A CreateToxDataError enum value indicating operation result.
 * @return Pointer to the tox encryption key.
 */
std::unique_ptr<ToxEncrypt> createToxData(const QString& name, const QString& password,
                                          const QString& filePath, CreateToxDataError& error,
                                          Paths& paths)
{
    std::unique_ptr<ToxEncrypt> newKey;
    if (!password.isEmpty()) {
        newKey = ToxEncrypt::makeToxEncrypt(password);
        if (!newKey) {
            error = CreateToxDataError::COULD_NOT_DERIVE_KEY;
            return nullptr;
        }
    }

#ifdef Q_OS_ANDROID
    if (ProfileLocker::hasLock(name, paths)) {
#else
    if (ProfileLocker::hasLock()) {
#endif
        error = CreateToxDataError::PROFILE_LOCKED;
        return nullptr;
    }

    if (QFile::exists(filePath)) {
        error = CreateToxDataError::ALREADY_EXISTS;
        return nullptr;
    }

    if (!ProfileLocker::lock(name, paths)) {
        error = CreateToxDataError::LOCK_FAILED;
        return nullptr;
    }

    error = CreateToxDataError::OK;
    return newKey;
}

bool logLoadToxDataError(const LoadToxDataError& error, const QString& path)
{
    switch (error) {
    case LoadToxDataError::OK:
        return false;
    case LoadToxDataError::FILE_NOT_FOUND:
        qWarning() << "The tox save file" << path << "was not found";
        break;
    case LoadToxDataError::COULD_NOT_READ_FILE:
        qCritical() << "The tox save file" << path << "couldn't be opened";
        break;
    case LoadToxDataError::FILE_IS_EMPTY:
        qWarning() << "The tox save file" << path << "is empty";
        break;
    case LoadToxDataError::ENCRYPTED_NO_PASSWORD:
        qCritical() << "The tox save file is encrypted, but we don't have a password";
        break;
    case LoadToxDataError::COULD_NOT_DERIVE_KEY:
        qCritical() << "Failed to derive key of the tox save file";
        break;
    case LoadToxDataError::DECRYPTION_FAILED:
        qCritical() << "Failed to decrypt the tox save file";
        break;
    case LoadToxDataError::DECRYPT_UNENCRYPTED_FILE:
        qWarning() << "We have a password, but the tox save file is not encrypted";
        break;
    default:
        break;
    }
    return true;
}

bool logCreateToxDataError(const CreateToxDataError& error, const QString& userName)
{
    switch (error) {
    case CreateToxDataError::OK:
        return false;
    case CreateToxDataError::COULD_NOT_DERIVE_KEY:
        qCritical() << "Failed to derive key for the tox save";
        break;
    case CreateToxDataError::PROFILE_LOCKED:
        qCritical().nospace() << "Tried to create profile " << userName
                              << ", but another profile is already locked";
        break;
    case CreateToxDataError::ALREADY_EXISTS:
        qCritical().nospace() << "Tried to create profile " << userName << ", but it already exists";
        break;
    case CreateToxDataError::LOCK_FAILED:
        qWarning() << "Failed to lock profile" << userName;
        break;
    default:
        break;
    }
    return true;
}
} // namespace

/**
 * @class Profile
 * @brief Manages user profiles.
 *
 * @var bool Profile::newProfile
 * @brief True if this is a newly created profile, with no .tox save file yet.
 *
 * @var bool Profile::isRemoved
 * @brief True if the profile has been removed by remove().
 */

QStringList Profile::profiles;

bool Profile::initCore(const QByteArray& toxSave, Settings& s, bool isNewProfile,
                       CameraSource& cameraSource)
{
    if (toxSave.isEmpty() && !isNewProfile) {
        qCritical() << "Existing toxSave is empty";
        emit failedToStart();
    }

    if (!toxSave.isEmpty() && isNewProfile) {
        qCritical() << "New profile has toxSave data";
        emit failedToStart();
    }

    QtoxDiagnosticTimer coreStage(QStringLiteral("核心初始化"));
    bootstrapNodes = std::make_unique<BootstrapNodeUpdater>(s.getProxy(), paths);
    coreStage.stage(QStringLiteral("创建引导节点服务"));

    auto [newCore, err] = Core::makeToxCore(toxSave, s, *bootstrapNodes);
    coreStage.stage(QStringLiteral("创建通信实例"));
    switch (err) {
    case Core::ToxCoreErrors::OK:
        qDebug() << "Toxcore started";
        core = std::move(newCore);
        break;
    case Core::ToxCoreErrors::BAD_PROXY:
        qWarning() << "启动 Toxcore 失败: BAD_PROXY";
        emit badProxy();
        return false;
    case Core::ToxCoreErrors::ERROR_ALLOC:
    case Core::ToxCoreErrors::FAILED_TO_START:
    case Core::ToxCoreErrors::INVALID_SAVE:
    default:
        qCritical() << "启动 Toxcore 失败, 错误码:" << static_cast<int>(err);
        emit failedToStart();
        return false;
    }

    coreAv = CoreAV::makeCoreAV(core->getTox(), core->getCoreLoopLock(), s, s, cameraSource);
    coreStage.stage(QStringLiteral("创建音视频核心"));
    if (!coreAv) {
        qCritical() << "启动 ToxAV 失败";
        emit failedToStart();
        return false;
    }

    // Tell Core that we run with AV before doing anything else
    core->setAv(coreAv.get());
    qRegisterMetaType<Group::VoicePacket>();
    connect(core.get(), &Core::conferenceVoicePacket, coreAv.get(),
            [this](uint32_t groupId, const ToxPk& sender, Group::VoicePacket packet) {
        coreAv->handleGroupVoicePacket(groupId, sender, std::move(packet));
    }, Qt::QueuedConnection);
    connect(coreAv.get(), &CoreAV::groupVoicePacketReady, core.get(),
            [this](uint32_t groupId, const QByteArray& packet, bool lossless) {
        core->sendGroupVoicePacket(groupId, packet, lossless);
    }, Qt::QueuedConnection);
    coreAv->start();

    if (isNewProfile) {
        core->setStatusMessage(tr("正在使用 qTox"));
        core->setUsername(name);
        onSaveToxSave();
    }

    // save tox file when Core requests it
    connect(core.get(), &Core::saveRequest, this, &Profile::requestSaveToxSave);
    connect(core.get(), &Core::usernameSet, this, [this](const QString&) { saveUsernameToxSave(); });
    // 代理设置变更后，用新代理重新拉取节点列表与语音变声资源；启动时也立即同步一次已保存的代理
    connect(core.get(), &Core::proxyApplied, this, &Profile::onProxyApplied);
    onProxyApplied(static_cast<int>(s.getProxyType()), s.getProxyAddr(), s.getProxyPort());
    // react to avatar changes
    connect(core.get(), &Core::friendAvatarRemoved, this, &Profile::removeAvatar);
    connect(core.get(), &Core::friendAvatarChanged, this, &Profile::setFriendAvatar);
    connect(core.get(), &Core::fileAvatarOfferReceived, this, &Profile::onAvatarOfferReceived,
            Qt::ConnectionType::QueuedConnection);
    connect(core.get(), &Core::conferencePeerRemoved, this,
            [this](uint32_t, const ToxPk& peer, const QString&) {
        // 只清理该群会话公钥的头像，不能删除好友账号或其他会话的共享头像。
        if (peer == core->getSelfPublicKey() || core->hasFriendWithPublicKey(peer)) return;
        removeAvatar(peer);
    });
    connect(core.get(), &Core::conferenceMemberAvatarReceived, this,
            [this](const ToxPk& peer, const QByteArray& data) {
        if (!data.isEmpty()) {
            const auto image = UntrustedImage::decode(data);
            if (image.isNull()) return;
        }
        if (groupAvatarReceivedPeers.size() >= 4096)
            groupAvatarReceivedPeers.erase(groupAvatarReceivedPeers.begin());
        groupAvatarReceivedPeers.insert(peer);
        ToxPk identity = core->resolveGroupMemberIdentity(peer);
        if (identity == peer) identity = settings.getGroupMemberIdentity(peer);
        // 只有已核验的群身份才同步到好友头像；非好友只更新自己的群内头像。
        setFriendAvatar(peer, data);
        if (identity != peer) setFriendAvatar(identity, data);
    });
    connect(core.get(), &Core::conferenceMemberIdentityChanged, this, [this](const ToxPk& peer) {
        const auto identity = core->resolveGroupMemberIdentity(peer);
        settings.setGroupMemberIdentity(peer, identity);
        if (identity != peer && groupAvatarReceivedPeers.contains(peer))
            setFriendAvatar(identity, loadAvatarData(peer));
        emit friendAvatarChanged(peer, loadAvatar(peer));
    });
    // broadcast our own avatar
    avatarBroadcaster = std::make_unique<AvatarBroadcaster>(*core);
    coreStage.stage(QStringLiteral("连接核心服务"));

    return true;
}

Profile::Profile(QString name_, std::unique_ptr<ToxEncrypt> passkey_, Paths& paths_, Settings& settings_)
    : name{std::move(name_)}
    , passkey{std::move(passkey_)}
    , isRemoved{false}
    , encrypted{passkey != nullptr}
    , paths{paths_}
    , settings{settings_}
{
    saveToxSaveTimer.setSingleShot(true);
    connect(&saveToxSaveTimer, &QTimer::timeout, this, [this] {
        saveToxSavePending = false;
        onSaveToxSave();
    });
}

/**
 * @brief Locks and loads an existing profile and creates the associate Core* instance.
 * @param name Profile name.
 * @param password Profile password.
 * @return Returns a nullptr on error. Profile pointer otherwise.
 *
 * @note If the profile is already in use return nullptr.
 */
std::unique_ptr<Profile> Profile::loadProfile(const QString& name, const QString& password,
                                              Settings& settings, const QCommandLineParser* parser,
                                              CameraSource& cameraSource,
                                              IMessageBoxManager& messageBoxManager)
{
    QtoxDiagnosticTimer stage(QStringLiteral("启动性能"));
    crashLog("loadProfile: entry");

#ifdef Q_OS_ANDROID
    if (ProfileLocker::hasLock(name, settings.getPaths())) {
#else
    if (ProfileLocker::hasLock()) {
#endif
        qCritical().nospace() << "Tried to load profile " << name
                              << ", but another profile is already locked";
        crashLog("loadProfile: hasLock -> null");
        return nullptr;
    }
    crashLog("loadProfile: no lock, continuing");

    Paths& paths = settings.getPaths();
    if (!ProfileLocker::lock(name, paths)) {
        qWarning() << "Failed to lock profile" << name;
        crashLog("loadProfile: lock failed -> null");
        return nullptr;
    }
    crashLog("loadProfile: locked");

    const QString path = paths.getSettingsDirPath() + name + ".tox";
    auto [tmpKey, toxSave, error] = loadToxData(password, path);
    if (logLoadToxDataError(error, path)) {

#ifdef Q_OS_ANDROID
        ProfileLocker::unlock(name, paths);
#else
        ProfileLocker::unlock();
#endif
        crashLog("loadProfile: loadToxData error -> null");
        return nullptr;
    }
    crashLog("loadProfile: loadToxData OK");
    stage.stage(QStringLiteral("读取与解锁档案"));

    auto p = std::unique_ptr<Profile>(new Profile(name, std::move(tmpKey), paths, settings));
    crashLog("loadProfile: Profile created");

    constexpr bool isNewProfile = false;
    settings.updateProfileData(*p, parser, isNewProfile);
    crashLog("loadProfile: updateProfileData done");
    stage.stage(QStringLiteral("读取个人设置"));

    if (!p->initCore(toxSave, settings, isNewProfile, cameraSource)) {

#ifdef Q_OS_ANDROID
        ProfileLocker::unlock(name, paths);
#else
        ProfileLocker::unlock();
#endif
        crashLog("loadProfile: initCore failed -> null");
        return nullptr;
    }
    crashLog("loadProfile: initCore OK");
    stage.stage(QStringLiteral("初始化通信核心"));

    p->loadDatabase(password, messageBoxManager);
    crashLog("loadProfile: loadDatabase OK");
    stage.stage(QStringLiteral("加载聊天数据库"));

    crashLog("loadProfile: returning profile");
    return p;
}

/**
 * @brief Creates a new profile and the associated Core* instance.
 * @param name Username.
 * @param password If password is not empty, the profile will be encrypted.
 * @return Returns a nullptr on error. Profile pointer otherwise.
 *
 * @note If the profile is already in use return nullptr.
 */
std::unique_ptr<Profile> Profile::createProfile(const QString& name, const QString& password,
                                                Settings& settings, const QCommandLineParser* parser,
                                                CameraSource& cameraSource,
                                                IMessageBoxManager& messageBoxManager)
{
    CreateToxDataError error;
    Paths& paths = settings.getPaths();
    const QString path = paths.getSettingsDirPath() + name + ".tox";
    std::unique_ptr<ToxEncrypt> tmpKey = createToxData(name, password, path, error, paths);

    if (logCreateToxDataError(error, name)) {
        return nullptr;
    }

    Settings::createPersonal(paths, name);
    auto p = std::unique_ptr<Profile>(new Profile(name, std::move(tmpKey), paths, settings));

    constexpr bool isNewProfile = true;
    settings.updateProfileData(*p, parser, isNewProfile);

    if (!p->initCore(QByteArray(), settings, isNewProfile, cameraSource)) {
        qCritical() << "Failed to initialize core for new profile" << name;
        return nullptr;
    }
    p->loadDatabase(password, messageBoxManager);
    return p;
}

#ifdef Q_OS_ANDROID
void Profile::syncForExport()
{
    onSaveToxSave();
    if(history)history->sync();
    settings.savePersonal();settings.sync();
}
#endif

void Profile::save()
{
    if (isRemoved) {
        return;
    }

    onSaveToxSave();
    settings.savePersonal();
    settings.sync();
#ifdef Q_OS_ANDROID
    ProfileLocker::assertLock(name, paths);
#else
    ProfileLocker::assertLock(paths);
    assert(ProfileLocker::getCurLockName() == name);
#endif

#ifdef Q_OS_ANDROID
        ProfileLocker::unlock(name, paths);
#else
        ProfileLocker::unlock();
#endif
}

Profile::~Profile()
{
#ifdef Q_OS_ANDROID
    ProfileLocker::unlock(name, paths);
#endif
}

/**
 * @brief Lists all the files in the config dir with a given extension
 * @param extension Raw extension, e.g. "jpeg" not ".jpeg".
 * @return Vector of filenames.
 */
QStringList Profile::getFilesByExt(QString extension, Paths& paths)
{
    QDir dir(paths.getSettingsDirPath());
    QStringList out;
    dir.setFilter(QDir::Files | QDir::NoDotAndDotDot);
    dir.setNameFilters(QStringList("*." + extension));
    const QFileInfoList list = dir.entryInfoList();
    out.reserve(list.size());
    for (const QFileInfo& file : list) {
        out += file.completeBaseName();
    }

    return out;
}

/**
 * @brief Scan for profile, automatically importing them if needed.
 * @warning NOT thread-safe.
 */
QStringList Profile::getAllProfileNames(Paths& paths)
{
    profiles.clear();
    const QStringList toxFiles = getFilesByExt("tox", paths);
    const QStringList iniFiles = getFilesByExt("ini", paths);
    for (const QString& toxFile : toxFiles) {
        if (!iniFiles.contains(toxFile)) {
            Settings::createPersonal(paths, toxFile);
        }

        profiles.append(toxFile);
    }
    return profiles;
}

Core& Profile::getCore() const
{
    Core* c = core.get();
    assert(c != nullptr);
    return *c;
}

QString Profile::getName() const
{
    return name;
}

/**
 * @brief Starts the Core thread
 */
void Profile::startCore()
{
    // kriby: code duplication belongs in initCore, but cannot yet due to Core/Profile coupling
    connect(core.get(), &Core::requestSent, this, &Profile::onRequestSent);
    emit coreChanged(*core);

    core->start();

    const ToxPk& selfPk = core->getSelfPublicKey();
    // 【诊断】实例启动时打印自身 PK，用于区分两个测试实例在共享日志中的归属
    qDebug().nospace() << "[SelfPk] profile=" << name << " selfPk=" << selfPk.toString();
    const QByteArray data = loadAvatarData(selfPk);
    if (data.isEmpty()) {
        qDebug() << "Self avatar not found, will broadcast empty avatar to friends";
    }
    // TODO(sudden6): moved here, because it crashes in the constructor
    // reason: Core::getInstance() returns nullptr, because it's not yet initialized
    // solution: kill Core::getInstance
    setAvatar(data);
}

/**
 * @brief Saves the profile's .tox save, encrypted if needed.
 * @warning Invalid on deleted profiles.
 */
void Profile::onSaveToxSave()
{
    const QByteArray data = core->getToxSaveData();
    assert(data.size());
    saveToxSave(data);
}

/**
 * @brief 合并高频存档请求后再真正落盘。
 *
 * 群消息、成员变动等路径都会 request 一次存档，而每次存档都要把整份 tox 状态
 * 序列化一遍并写文件（都在界面线程完成）。秒回几十条消息时必须连续写几十次，
 * 界面会明显卡顿。这里做 2 秒合并：请求先攒着，到点只写一次。
 *
 * 注意：退出、改密码、新建资料等关键时机的保存仍然直接调用 onSaveToxSave()，
 * 不会被延迟，避免丢状态。
 */
void Profile::requestSaveToxSave()
{
    if (saveToxSavePending) {
        return;
    }
    saveToxSavePending = true;
    saveToxSaveTimer.start(2000);
}

void Profile::saveUsernameToxSave()
{
    saveToxSaveTimer.stop();
    saveToxSavePending = false;
    onSaveToxSave();
}

/**
 * @brief 代理设置变更后，用新代理重新拉取节点列表
 * @param proxyType 代理类型（0=无 1=SOCKS5 2=HTTP）
 * @param proxyAddr 代理地址
 * @param proxyPort 代理端口
 * @note 节点列表更新器跑在界面线程，本槽也在界面线程执行，可以直接改它的代理
 */
void Profile::onProxyApplied(int proxyType, const QString& proxyAddr, quint16 proxyPort)
{
    if (!bootstrapNodes) {
        return;
    }

    QNetworkProxy proxy;
    switch (static_cast<ICoreSettings::ProxyType>(proxyType)) {
    case ICoreSettings::ProxyType::ptSOCKS5:
        proxy.setType(QNetworkProxy::Socks5Proxy);
        break;
    case ICoreSettings::ProxyType::ptHTTP:
        proxy.setType(QNetworkProxy::HttpProxy);
        break;
    default:
        proxy.setType(QNetworkProxy::NoProxy);
        break;
    }
    proxy.setHostName(proxyAddr);
    proxy.setPort(proxyPort);

    QNetworkProxy::setApplicationProxy(proxy);
    bootstrapNodes->setProxy(proxy);
    VoiceChange::ModelAssets::instance().setProxy(proxy);
    qDebug() << "[ProxyApply] 节点列表与语音模型代理已同步:" << static_cast<int>(proxy.type())
             << proxyAddr << proxyPort;
}

/* 【头像诊断】接收端第一站：好友主动送来头像。
 *
 * 若这行始终不出现，说明**对方的头包根本没发到我们这边**，
 * 需回头查对方发送端（是否设置过头像、是否在上线时发过）。
 */
void Profile::onAvatarOfferReceived(uint32_t friendId, uint32_t fileId,
    const QByteArray& avatarHash, uint64_t filesize)
{
    const ToxPk friendPk = core->getFriendPublicKey(friendId);
    const QByteArray currentHash = getAvatarHash(friendPk);
    const QByteArray localData = loadAvatarData(friendPk);

    // 【修复·对方头像收不到】原判定 `currentHash != avatarHash` 单独看是合理的
    // （已经有一模一样的就别重复收），但它建立在一个错误前提上：
    // getAvatarHash 对"本地无头像"也返回非空哈希（已一并修正），
    // 于是本地没头像时会被判成"已有"；而只要本地存在任何一份数据，
    // 哪怕是**另一个时期/另一个来源的旧图**，也可能因为哈希恰好相同而被拒，
    // 对方的新头像就永远收不下来 —— 群里看到的于是一直是字母头像。
    //
    // 现在的判定：本地没有任何数据才需要接收；本地有数据但哈希不同 → 更新；
    // 哈希相同 → 确实是同一张，不重复收（这才是原本的意图）。
    const QImage cached = UntrustedImage::decode(localData);
    const bool accept = cached.isNull() || currentHash != avatarHash;
    qtoxDiagnosticEvent("头像同步", "收到头像报价", QStringLiteral("好友=%1 字节数=%2 本地可解码=%3 接受=%4")
        .arg(friendId).arg(qulonglong(filesize)).arg(!cached.isNull()).arg(accept), 2000);
    if (!accept) emit friendAvatarSet(friendPk, QPixmap::fromImage(cached));

    qDebug().nospace() << "[AvatarDiag] 接收端: 收到好友" << friendId
      << " 的头像报价, 对方哈希=" << avatarHash.size() << "字节"
  << ", 文件大小=" << filesize
   << ", 本地数据=" << (localData.isEmpty() ? "无(将接收)" : "有")
                       << " 本地字节=" << localData.size()
                      << ", 判定=" << (accept ? "接受" : "拒绝(已缓存相同头像)");

  core->getCoreFile()->handleAvatarOffer(friendId, fileId, accept, filesize);
}

/**
 * @brief Write the .tox save, encrypted if needed.
 * @param data Byte array of profile save.
 * @return true if successfully saved, false otherwise
 * @warning Invalid on deleted profiles.
 */
bool Profile::saveToxSave(QByteArray data)
{
    assert(!isRemoved);
#ifdef Q_OS_ANDROID
    ProfileLocker::assertLock(name, paths);
#else
    ProfileLocker::assertLock(paths);
    assert(ProfileLocker::getCurLockName() == name);
#endif

    const QString path = paths.getSettingsDirPath() + name + ".tox";
    qDebug() << "Saving tox save to" << path;
    QSaveFile saveFile(path);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        qCritical() << "Tox save file" << path << "couldn't be opened";
        return false;
    }

    if (encrypted) {
        data = passkey->encrypt(data);
        if (data.isEmpty()) {
            qCritical() << "Failed to encrypt, can't save";
            saveFile.cancelWriting();
            return false;
        }
    }

    if (saveFile.write(data) != data.size()) {
        saveFile.cancelWriting();
        qCritical() << "Failed to write complete tox save";
        return false;
    }

    if (!saveFile.flush()) {
        saveFile.cancelWriting();
        qCritical() << "Failed to write, can't save";
        return false;
    }
    if (!saveFile.commit()) {
        qCritical() << "Failed to commit tox save" << path;
        return false;
    }
    qDebug() << "Tox save written OK:" << path << "bytes =" << data.size();
    return true;
}

/**
 * @brief Gets the path of the avatar file cached by this profile and corresponding to this owner
 * ID.
 * @param owner Path to avatar of friend with this PK will returned.
 * @param forceUnencrypted If true, return the path to the plaintext file even if this is an
 * encrypted profile.
 * @return Path to the avatar.
 */
QString Profile::avatarPath(const ToxPk& owner, bool forceUnencrypted)
{
    const QString ownerStr = owner.toString();
    if (!encrypted || forceUnencrypted) {
        return paths.getSettingsDirPath() + "avatars/" + ownerStr + ".png";
    }

    QByteArray idData = ownerStr.toUtf8();
    QByteArray pubkeyData = core->getSelfPublicKey().getByteArray();
    const uint32_t hashSize = tox_public_key_size();
    Q_ASSERT_X(hashSize >= crypto_generichash_BYTES_MIN && hashSize <= crypto_generichash_BYTES_MAX,
               "avatarPath", "Hash size not supported by libsodium");
    Q_ASSERT_X(hashSize >= crypto_generichash_KEYBYTES_MIN && hashSize <= crypto_generichash_KEYBYTES_MAX,
               "avatarPath", "Key size not supported by libsodium");
    QByteArray hash(hashSize, 0);
    crypto_generichash(reinterpret_cast<uint8_t*>(hash.data()), hashSize,
                       reinterpret_cast<uint8_t*>(idData.data()), idData.size(),
                       reinterpret_cast<uint8_t*>(pubkeyData.data()), pubkeyData.size());
    return paths.getSettingsDirPath() + "avatars/" + QString::fromUtf8(hash.toHex()).toUpper() + ".png";
}

/**
 * @brief Get our avatar from cache.
 * @return Avatar as QPixmap.
 */
QPixmap Profile::loadAvatar()
{
    return loadAvatar(core->getSelfPublicKey(), getName());
}

/**
 * @brief Get a contact's avatar from cache.
 * @param owner Friend PK to load avatar.
 * @return Avatar as QPixmap.
 */
QPixmap Profile::loadAvatar(const ToxPk& owner)
{
    const QString displayName = core->getPeerName(owner);
    return loadAvatar(owner, displayName);
}

/**
 * @brief 加载某人的头像
 *
 * 【头像诊断】本次仅在原版逻辑上"插入日志"，不改动任何控制流。
 *
 * 【回归教训·2026-10-10】上一版我把这个函数整个重写了，结果：
 *   - 把"顶部声明 pic、末尾统一 return"改成了"块内声明、末尾 return QPixmap()"，
 *     于是成功解码并存入缓存后仍返回空图 → 好友自定义头像全变字母头像；
 *   - 还把 96px 的生成尺寸写成 32px，头像显示变小；
 *   - 同时丢掉了 avatarCacheMutex 互斥与 trimCache 上限（防缓存无限增长）。
 *
 * 教训：既有函数除非确有必要，否则**只加日志、不重写**。
 * 本函数已回退到 4a64884 的原始结构。
 */
QPixmap Profile::loadAvatar(const ToxPk& owner, const QString& displayName)
{
    ToxPk identity = core->resolveGroupMemberIdentity(owner);
    if (identity == owner)
        identity = settings.getGroupMemberIdentity(owner);
    const QByteArray key = identity.getByteArray();
    const QString alias = settings.getFriendAlias(identity);
    const QString avatarName = !alias.isEmpty() ? alias : displayName;
    {
        const QMutexLocker<QMutex> locker{&avatarCacheMutex};
        auto it = avatarPixmapCache.constFind(key);
        if (it != avatarPixmapCache.cend()) {
            return *it;
        }
    }

    QPixmap pic;
    QByteArray avatarData = loadAvatarData(identity);
    if (avatarData.isEmpty() && identity != owner)
        avatarData = loadAvatarData(owner);
    if (!avatarData.isEmpty()) {
        pic = QPixmap::fromImage(UntrustedImage::decode(avatarData));
        qDebug().nospace() << "[AvatarDiag] 读取: 命中本地头像, 公钥" << owner.toString().left(16)
                          << ", 字节数=" << avatarData.size()
                          << ", 解码成功=" << (pic.isNull() ? "否" : "是");
        // 仅缓存"自定义头像"（与显示名无关），避免好友改名后文字头像陈旧
        {
            const QMutexLocker<QMutex> locker{&avatarCacheMutex};
            if (!pic.isNull()) {
                avatarPixmapCache.insert(key, pic);
                trimCache(avatarPixmapCache);
            }
        }
        if (pic.isNull()) pic = generateLetterAvatar(avatarName, 96, key);
    } else {
        // 无自定义头像 → 生成文字头像（首字/首字母彩色圆形）
        // 用较大尺寸生成，适配 38/48/52px 显示与聊天气泡，避免放大模糊
        // 【性能优化】文字头像也做缓存（键=公钥+显示名，改名后自动失效），
        // 渲染历史时同发送者多条消息共用同一实例，避免重复绘制 96px 头像
        const int fallbackSize = 96;
        const QString letterKey =
            QString::fromLatin1(key.toBase64()) + QLatin1Char('\x1f') + avatarName;
        QPixmap cached;
        {
            const QMutexLocker<QMutex> locker{&avatarCacheMutex};
            auto letterIt = letterAvatarCache.constFind(letterKey);
            if (letterIt != letterAvatarCache.cend()) {
                cached = *letterIt;
            }
        }
        if (!cached.isNull()) {
            pic = cached;
        } else {
            pic = generateLetterAvatar(avatarName, fallbackSize, key);
            qDebug().nospace() << "[AvatarDiag] 读取: 无本地文件, 回落文字头像, 公钥="
                              << owner.toString().left(16)
                              << ", 期望路径=" << avatarPath(owner)
                              << ", 是否已在缺失表中="
                              << (avatarMissing.contains(key) ? "是(30秒冷却中)" : "否");
            {
                const QMutexLocker<QMutex> locker{&avatarCacheMutex};
                letterAvatarCache.insert(letterKey, pic);
                trimCache(letterAvatarCache);
            }
        }
    }

    return pic;
}

/**
 * @brief Get a contact's avatar from cache.
 * @param owner Friend PK to load avatar.
 * @return Avatar as QByteArray.
 */
QByteArray Profile::loadAvatarData(const ToxPk& owner)
{
    // 【自定义】内存缓存：同一会话内头像不会变，渲染历史时避免逐条读盘/刷日志
    const QByteArray key = owner.getByteArray();
    auto it = avatarDataCache.find(key);
    if (it != avatarDataCache.end()) {
        return it.value();
    }
    // 【修复·对方头像收不到】原来只要读过一次失败，就把公钥**永久**记进 avatarMissing，
    // 此后每次都直接返回空、再也不碰磁盘。而对方往往是"稍后才把头像发过来"的，
    // 于是这个公钥在本会话内就再也拿不到头像了 —— 群里永远显示字母头像。
    // 现在改为带时间戳的短期冷却：只抑制短时间内的重复读盘，冷却过后自动重试。
    const auto now = std::chrono::steady_clock::now();
    if (const auto it = avatarMissing.find(key); it != avatarMissing.end()) {
        if (now - it.value() < kAvatarMissingRetry) {
            return {};
        }
        avatarMissing.erase(it);  // 冷却已过，允许重试
    }

    QString path = avatarPath(owner);
    bool avatarEncrypted = encrypted;
    // If the encrypted avatar isn't found, try loading the unencrypted one for the same ID
    if (avatarEncrypted && !QFile::exists(path)) {
        avatarEncrypted = false;
        path = avatarPath(owner, true);
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        // 记录失败时刻，仅用于短期抑制重复读盘；冷却后会自动重试，
        // 否则"对方晚点才发来头像"的场景将永远收不到。
        avatarMissing.insert(key, now);
        ErrorLog::record("avatar_load", "open avatar file failed", 404,
                         QStringLiteral("path=%1").arg(path));
        return {};
    }

    QByteArray pic = file.readAll();
    if (avatarEncrypted && !pic.isEmpty()) {
        pic = passkey->decrypt(pic);
        if (pic.isEmpty()) {
            ErrorLog::record("avatar_load", "decrypt avatar failed", 1,
                             QStringLiteral("path=%1").arg(path));
        }
    }
    avatarDataCache.insert(key, pic);
    return pic;
}

void Profile::loadDatabase(QString password, IMessageBoxManager& messageBoxManager)
{
    assert(core);

    if (isRemoved) {
        qDebug() << "Can't load database of removed profile";
        return;
    }

    const QByteArray salt = core->getSelfPublicKey().getByteArray();
    if (salt.size() != TOX_PASS_SALT_LENGTH) {
        qWarning() << "Couldn't compute salt from public key" << name
                    << ", salt length:" << salt.size() << "!=" << TOX_PASS_SALT_LENGTH;
    }
    // 个人设置（含 enableLogging）已在 loadProfile() → updateProfileData() → loadPersonal()
    // 中加载完毕，所以 history 始终创建；若数据库打开失败则留空指针
    const QString databasePath = getDbPath(name, settings.getPaths());
    HistoryDiagnostics::environment(databasePath, !password.isEmpty(), settings.getEnableLogging());
    database = RawDatabase::open(databasePath, password, salt);
    if (database && database->isOpen()) {
        history = std::make_shared<History>(database, settings, messageBoxManager);
        if (!history->isValid()) {
            qWarning() << "[HistoryDiag] stage=schema outcome=failed";
            qWarning() << "History schema is unavailable for profile" << name;
            messageBoxManager.showWarning(tr("聊天记录不可用"),
                tr("聊天数据库未能正常加载，新消息暂时无法保存。请先备份账号目录中的数据库和备份文件，不要删除或重建，然后联系技术支持。"));
            return;
        }
        // 单次会话仅弹窗提示一次，避免后台批量写入连续失败时反复打断用户。
        connect(history.get(), &History::historyWriteFailed, this,
                [&messageBoxManager, warned = std::make_shared<bool>(false)](
                    const QString& stage, int primaryCode, int extendedCode,
                    const QString& reason) {
                    if (*warned || QCoreApplication::closingDown()) {
                        return;
                    }
                    *warned = true;
                    messageBoxManager.showWarning(
                        tr("聊天记录写入失败"),
                        tr("新发送或接收的聊天消息写入本地数据库失败，重启后可能会丢失。\n\n"
                           "诊断信息：阶段 %1，SQLite 错误码 %2（扩展码 %3，%4）。\n"
                           "请检查磁盘剩余空间、数据目录写权限，或确认杀毒软件与同步工具未占用数据库文件；如需排查，请在设置中导出诊断日志。")
                            .arg(stage)
                            .arg(primaryCode)
                            .arg(extendedCode)
                            .arg(reason));
                });
        qWarning() << "History loaded for profile" << name
                   << "db-path:" << databasePath
                   << "keep-history-setting:" << settings.getEnableLogging();
        qInfo() << "[HistoryDiag] stage=open_and_schema outcome=success";
    } else {
        qWarning() << "[HistoryDiag] stage=open outcome=failed";
        qWarning() << "Failed to open database for profile" << name
                   << "db-path:" << getDbPath(name, settings.getPaths());
        messageBoxManager.showWarning(tr("聊天记录不可用"),
            tr("聊天数据库未能正常打开，新消息暂时无法保存。请先备份账号目录中的数据库和备份文件，不要删除或重建，然后联系技术支持。"));
    }
}

/**
 * @brief Sets our own avatar
 * @param pic Picture to use as avatar, if empty an Identicon will be used depending on settings
 */
void Profile::setAvatar(QByteArray pic)
{
    QPixmap pixmap;
    QByteArray avatarData;
    const ToxPk& selfPk = core->getSelfPublicKey();
    if (!pic.isEmpty()) {
        pixmap = QPixmap::fromImage(UntrustedImage::decode(pic));
        avatarData = pic;
    } else {
        pixmap = generateLetterAvatar(getName(), 96, selfPk.getByteArray());
    }

    if ((!pic.isEmpty() && pixmap.isNull()) || !saveAvatar(selfPk, avatarData)) return;

    emit selfAvatarChanged(pixmap);
    avatarBroadcaster->setAvatar(avatarData);
    avatarBroadcaster->enableAutoBroadcast();
}


/* 【头像诊断】落盘埋点：确认收到的头像是否真的写进了本地。
 * 存好后路径为 avatars/<哈希>.png，loadAvatar 才能读到。
 * 若这行不出现而上面"收完"出现过，说明数据在传递途中丢了。 */
void Profile::setFriendAvatar(const ToxPk& owner, QByteArray pic)
{
    const auto previous = loadAvatarData(owner);
    if (previous == pic) {
        if (pic.isEmpty()) saveAvatar(owner, {});
        return;
    }
    qDebug().nospace() << "[AvatarDiag] 落盘: 收到好友" << owner.toString().left(16)
            << " 的头像, 字节数=" << pic.size();
    if (pic.isEmpty()) {
        if (!saveAvatar(owner, {})) return;
        emit friendAvatarRemoved(owner);
        return;
    }

  QPixmap probe;
    probe = QPixmap::fromImage(UntrustedImage::decode(pic));
    if (probe.isNull()) {
        qtoxDiagnosticEvent("头像同步", "拒绝无效图片", QStringLiteral("关联=%1 字节数=%2")
            .arg(qtoxDiagnosticToken(owner.getByteArray())).arg(pic.size()), 2000, true);
        return;
    }
    const bool isNew = previous.isEmpty();

    if (!saveAvatar(owner, pic)) return;

  qDebug().nospace() << "[AvatarDiag] 落盘: 已写入 " << avatarPath(owner)
   << ", 是否新增=" << (isNew ? "是" : "否(覆盖旧头像)")
    << ", 能解码成图片=" << (probe.isNull() ? "否" : "是")
         << ", 尺寸=" << (probe.isNull() ? "无" : QString("%1x%2").arg(probe.width()).arg(probe.height()));

    friendAvatarChanged(owner, probe);
    emit friendAvatarSet(owner, probe);
    qtoxDiagnosticEvent("头像同步", "缓存与界面已更新", QStringLiteral("关联=%1 字节数=%2")
        .arg(qtoxDiagnosticToken(owner.getByteArray())).arg(pic.size()), 2000);
}

/**
 * @brief Adds history message about friendship request attempt if history is enabled
 * @param friendPk Pk of a friend which request is destined to
 * @param message Friendship request message
 */
void Profile::onRequestSent(const ToxPk& friendPk, const QString& message)
{
    Q_UNUSED(friendPk);
    Q_UNUSED(message);
    // 不再生成 "/me offers friendship" 之类的好友请求提示消息，
    // 去除聊天记录里的垃圾提示（群聊/单聊同样不提示）
}

/**
 * @brief Save an avatar to cache.
 * @param pic Picture to save.
 * @param owner PK of avatar owner.
 */
bool Profile::saveAvatar(const ToxPk& owner, const QByteArray& avatar)
{
    const bool needEncrypt = encrypted && !avatar.isEmpty();
    const QByteArray& pic = needEncrypt ? passkey->encrypt(avatar) : avatar;
    if (needEncrypt && pic.isEmpty()) return false;
    const QString path = avatarPath(owner);
    if (pic.isEmpty()) {
        if (QFile::exists(path) && !QFile::remove(path)) return false;
        const QString legacy = avatarPath(owner, true);
        if (legacy != path && QFile::exists(legacy) && !QFile::remove(legacy)) return false;
    } else {
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(pic) != pic.size() || !file.commit()) {
            qtoxDiagnosticEvent("头像同步", "保存头像失败", QStringLiteral("关联=%1 错误=%2")
                .arg(qtoxDiagnosticToken(owner.getByteArray()), file.errorString()), 2000, true);
            return false;
        }
    }
    // 文件提交成功后再失效缓存，写入失败不能抹掉仍然可用的旧头像。
    {
        const QMutexLocker<QMutex> locker{&avatarCacheMutex};
        avatarPixmapCache.remove(owner.getByteArray());
    }
    const QByteArray key = owner.getByteArray();
    avatarDataCache.remove(key);
    avatarMissing.remove(key);
    return true;
}

/**
 * @brief Get the tox hash of a cached avatar.
 * @param owner Friend PK to get hash.
 * @return Avatar tox hash.
 */
QByteArray Profile::getAvatarHash(const ToxPk& owner)
{
    const QByteArray pic = loadAvatarData(owner);
    // 【修复·对方头像收不到】原来这里无条件对 pic 求哈希：
    //   tox_hash() 对**空数据**照样会算出一个非空的 32 字节哈希。
    // 于是"本地根本没有头像"和"本地确实有头像"得到的都是非空哈希，
    // 调用方 onAvatarOfferReceived 里的
    //     const bool accept = currentHash != avatarHash;
    //     "本地已有=" << (currentHash.isEmpty() ? "无" : "有")
    // 就全都判成了"本地已有"，既误报状态、也可能误拒对方的好头像。
    //
    // 修正：无头像时返回**空**，让"没有"和"有"能被区分开。
    if (pic.isEmpty() || UntrustedImage::decode(pic).isNull()) {
        return {};
    }
    QByteArray avatarHash(tox_hash_length(), 0);
    tox_hash(reinterpret_cast<uint8_t*>(avatarHash.data()), reinterpret_cast<const uint8_t*>(pic.data()),
             static_cast<uint32_t>(pic.size()));
    return avatarHash;
}

/**
 * @brief Removes our own avatar.
 */
void Profile::removeSelfAvatar()
{
    removeAvatar(core->getSelfPublicKey());
}

/**
 * @brief Removes friend avatar.
 */
void Profile::removeFriendAvatar(const ToxPk& owner)
{
    removeAvatar(owner);
}

/* 【自定义修改】群组自定义头像持久化：存于 avatars/ 下，文件名带 conf_ 前缀避免与联系人冲突 */
static QString conferenceAvatarFile(const Paths& paths, const ConferenceId& id)
{
    return paths.getSettingsDirPath() + "avatars/conf_" + id.toString() + ".png";
}

QByteArray Profile::loadConferenceAvatarData(const ConferenceId& id)
{
    const QString path = conferenceAvatarFile(paths, id);
    QFile file(path);
    if (!file.exists()) {
        return {};
    }
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "无法打开群头像文件" << path;
        return {};
    }
    QByteArray pic = file.readAll();
    if (encrypted && !pic.isEmpty()) {
        QByteArray dec = passkey->decrypt(pic);
        if (!dec.isEmpty()) {
            pic = dec;
        }
    }
    return pic;
}

bool Profile::hasConferenceAvatar(const ConferenceId& id)
{
    return QFile::exists(conferenceAvatarFile(paths, id));
}

QPixmap Profile::loadConferenceAvatar(const ConferenceId& id)
{
    QPixmap pic;
    const QByteArray data = loadConferenceAvatarData(id);
    if (!data.isEmpty()) {
        pic = QPixmap::fromImage(UntrustedImage::decode(data));
    }
    return pic;
}

void Profile::setConferenceAvatar(const ConferenceId& id, const QByteArray& pic)
{
    const QString path = conferenceAvatarFile(paths, id);
    QDir(paths.getSettingsDirPath()).mkdir("avatars");

    QPixmap pixmap;
    if (pic.isEmpty()) {
        QFile::remove(path);
    } else {
        const bool needEncrypt = encrypted;
        const QByteArray& out = needEncrypt ? passkey->encrypt(pic) : pic;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            qWarning() << "Conference avatar" << path << "couldn't be saved";
            return;
        }
        file.write(out);
        file.commit();
        pixmap = QPixmap::fromImage(UntrustedImage::decode(pic));
    }
    emit conferenceAvatarChanged(id, pixmap);
}

/**
 * @brief Checks that the history is enabled in the settings, and loaded successfully for this
 * profile.
 * @return True if enabled, false otherwise.
 */
bool Profile::isHistoryEnabled()
{
    return settings.getEnableLogging() && history;
}

/**
 * @brief Get chat history.
 * @return May return a nullptr if the history failed to load.
 */
History* Profile::getHistory()
{
    return history.get();
}

/**
 * @brief Removes a cached avatar.
 * @param owner Friend PK whose avatar to delete.
 */
void Profile::removeAvatar(const ToxPk& owner)
{
    if (owner == core->getSelfPublicKey()) {
        setAvatar({});
    } else {
        if (!core->hasFriendWithPublicKey(owner)) {
            settings.setGroupMemberIdentity(owner, {});
            groupAvatarReceivedPeers.remove(owner);
        }
        setFriendAvatar(owner, {});
    }
}

bool Profile::exists(QString name, Paths& paths)
{
    const QString path = paths.getSettingsDirPath() + name;
    return QFile::exists(path + ".tox");
}

/**
 * @brief Checks, if profile has a password.
 * @return True if we have a password set (doesn't check the actual file on disk).
 */
bool Profile::isEncrypted() const
{
    return encrypted;
}

/**
 * @brief Checks if profile is encrypted.
 * @note Checks the actual file on disk.
 * @param name Profile name.
 * @return True if profile is encrypted, false otherwise.
 */
bool Profile::isEncrypted(QString name, Paths& paths)
{
    uint8_t data[TOX_PASS_ENCRYPTION_EXTRA_LENGTH] = {0};
    const QString path = paths.getSettingsDirPath() + name + ".tox";
    QFile saveFile(path);
    if (!saveFile.open(QIODevice::ReadOnly)) {
        qWarning() << "Couldn't open tox save" << path;
        return false;
    }

    saveFile.read(reinterpret_cast<char*>(data), TOX_PASS_ENCRYPTION_EXTRA_LENGTH);

    return tox_is_data_encrypted(data);
}

/**
 * @brief Removes the profile permanently.
 * Updates the profiles vector.
 * @return Vector of filenames that could not be removed.
 * @warning It is invalid to call loadToxSave or saveToxSave on a deleted profile.
 */
QStringList Profile::remove()
{
    if (isRemoved) {
        qWarning() << "Profile" << name << "is already removed";
        return {};
    }
    isRemoved = true;

    qDebug() << "Removing profile" << name;
    for (int i = 0; i < profiles.size(); ++i) {
        if (profiles[i] == name) {
            profiles.removeAt(i);
            i--;
        }
    }
    const QString path = paths.getSettingsDirPath() + name;

#ifdef Q_OS_ANDROID
        ProfileLocker::unlock(name, paths);
#else
        ProfileLocker::unlock();
#endif

    QFile profileMain{path + ".tox"};
    QFile profileConfig{path + ".ini"};
    QFile recovery{path + ".recovery"};
    QFile recoveryPending{path + ".recovery.pending"};

    QStringList ret;

    if (!profileMain.remove() && profileMain.exists()) {
        ret.push_back(profileMain.fileName());
        qWarning() << "Could not remove file" << profileMain.fileName();
    }
    if (!profileConfig.remove() && profileConfig.exists()) {
        ret.push_back(profileConfig.fileName());
        qWarning() << "Could not remove file" << profileConfig.fileName();
    }
    if (!recovery.remove() && recovery.exists()) ret.push_back(recovery.fileName());
    if (!recoveryPending.remove() && recoveryPending.exists()) ret.push_back(recoveryPending.fileName());

    const QString dbPath = getDbPath(name, settings.getPaths());
    if (database && database->isOpen() && !database->remove() && QFile::exists(dbPath)) {
        ret.push_back(dbPath);
        qWarning() << "Could not remove file" << dbPath;
    }

    history.reset();
    database.reset();

    return ret;
}

/**
 * @brief Tries to rename the profile.
 * @param newName New name for the profile.
 * @return False on error, true otherwise.
 */
bool Profile::rename(QString newName)
{
    const QString path = paths.getSettingsDirPath() + name;
    const QString newPath = paths.getSettingsDirPath() + newName;

    if (!ProfileLocker::lock(newName, paths)) {
        return false;
    }

    QFile::rename(path + ".tox", newPath + ".tox");
    QFile::rename(path + ".ini", newPath + ".ini");
    QFile::rename(path + ".recovery", newPath + ".recovery");
    QFile::rename(path + ".recovery.pending", newPath + ".recovery.pending");
    if (database) {
        database->rename(newPath + ".db");
    }

    const bool resetAutorun = settings.getAutorun();
    settings.setAutorun(false);
    settings.setCurrentProfile(newName);
    if (resetAutorun) {
        settings.setAutorun(true); // fixes -p flag in autostart command line
    }

#ifdef Q_OS_ANDROID
    ProfileLocker::unlock(name, paths);
#endif
    name = newName;
    return true;
}

const ToxEncrypt* Profile::getPasskey() const
{
    return passkey.get();
}

QString Profile::recoveryPath() const
{
    return paths.getSettingsDirPath() + name + QStringLiteral(".recovery");
}

QStringList Profile::passwordsFromRecoveryCode(const QString& name, const QString& code, Paths& paths)
{
    const auto record = RecoveryVault::loadRecord(paths.getSettingsDirPath() + name
                                                  + QStringLiteral(".recovery"));
    return record ? RecoveryVault::recoverCandidates(*record, code) : QStringList{};
}

std::optional<QString> Profile::createRecoveryCode(const QString& currentPassword)
{
    if (!encrypted || currentPassword.isEmpty()) return {};
    const auto [key, data, error] = loadToxData(currentPassword,
        paths.getSettingsDirPath() + name + QStringLiteral(".tox"));
    Q_UNUSED(key)
    if (error != LoadToxDataError::OK || data.isEmpty()) return {};
    const auto created = RecoveryVault::create(currentPassword);
    if (!created || !RecoveryVault::saveRecord(recoveryPath(), created->record)) return {};
    return created->code;
}

/**
 * @brief Changes the encryption password and re-saves everything with it
 * @param newPassword Password for encryption, if empty profile will be decrypted.
 * @param oldPassword Supply previous password if already encrypted or empty QString if not yet
 * encrypted.
 * @return Empty QString on success or error message on failure.
 */
QString Profile::setPassword(const QString& newPassword, const QString& currentPassword)
{
    const QString verifiedCurrentPassword = recoveryPasswordForChange.isEmpty()
        ? currentPassword : recoveryPasswordForChange;
    const auto oldRecovery = RecoveryVault::loadRecord(recoveryPath());
    if (oldRecovery && verifiedCurrentPassword.isEmpty()) {
        return tr("Current password is required to preserve the recovery code.");
    }
    if (newPassword.isEmpty()) {
        // remove password
        encrypted = false;
    } else {
        std::unique_ptr<ToxEncrypt> newpasskey = ToxEncrypt::makeToxEncrypt(newPassword);
        if (!newpasskey) {
            qCritical()
                << "Failed to derive key from password, the profile won't use the new password";
            return tr(
                "Failed to derive key from password, the profile won't use the new password.");
        }
        // apply change
        passkey = std::move(newpasskey);
        encrypted = true;
    }

    // apply new encryption
    onSaveToxSave();

    bool dbSuccess = false;

    // TODO: ensure the database and the tox save file use the same password
    if (database) {
        dbSuccess = database->setPassword(newPassword);
    }

    QString error{};
    if (!dbSuccess) {
        error = tr("无法更改数据库密码，数据库可能已损坏或仍在使用旧密码。");
    }

    const QByteArray avatar = loadAvatarData(core->getSelfPublicKey());
    saveAvatar(core->getSelfPublicKey(), avatar);

    const QVector<uint32_t> friendList = core->getFriendList();
    QVectorIterator<uint32_t> i(friendList);
    while (i.hasNext()) {
        const ToxPk friendPublicKey = core->getFriendPublicKey(i.next());
        saveAvatar(friendPublicKey, loadAvatarData(friendPublicKey));
    }
    if (error.isEmpty() && oldRecovery) {
        const auto updated = RecoveryVault::changePassword(*oldRecovery, verifiedCurrentPassword, newPassword);
        if (!updated || !RecoveryVault::saveRecord(recoveryPath(), *updated)) {
            return tr("Password changed, but the recovery code could not be updated safely.");
        }
    }
    if (error.isEmpty()) recoveryPasswordForChange.clear();
    return error;
}

void Profile::authorizeRecoveryPasswordChange(const QString& recoveredPassword)
{
    if (encrypted && !recoveredPassword.isEmpty()) recoveryPasswordForChange = recoveredPassword;
}

bool Profile::hasRecoveryPasswordChangeAuthorization() const
{
    return !recoveryPasswordForChange.isEmpty();
}

QString Profile::setPasswordAfterRecovery(const QString& newPassword)
{
    if (!hasRecoveryPasswordChangeAuthorization()) {
        return tr("Recovery authorization is not available for this session.");
    }
    return setPassword(newPassword);
}

/**
 * @brief Retrieves the path to the database file for a given profile.
 * @param profileName Profile name.
 * @return Path to database.
 */
QString Profile::getDbPath(const QString& profileName, Paths& paths)
{
    return paths.getSettingsDirPath() + profileName + ".db";
}
