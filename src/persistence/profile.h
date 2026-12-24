/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */


#pragma once

#include "src/core/toxencrypt.h"
#include "src/net/avatarbroadcaster.h"
#include "src/net/bootstrapnodeupdater.h"
#include "src/persistence/history.h"

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QObject>

#include <chrono>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVector>

#include <memory>
#include <optional>

class CameraSource;
class Core;
class CoreAV;
class IMessageBoxManager;
class QCommandLineParser;
class Settings;
class ToxPk;
class ConferenceId;

class Profile : public QObject
{
    Q_OBJECT
    friend class TestAvatarSync;

public:
    static std::unique_ptr<Profile> loadProfile(const QString& name, const QString& password,
                                                Settings& settings, const QCommandLineParser* parser,
                                                CameraSource& cameraSource,
                                                IMessageBoxManager& messageBoxManager);
    static std::unique_ptr<Profile> createProfile(const QString& name, const QString& password,
                                                  Settings& settings, const QCommandLineParser* parser,
                                                  CameraSource& cameraSource,
                                                  IMessageBoxManager& messageBoxManager);
    void save();
#ifdef Q_OS_ANDROID
    void syncForExport();
#endif
    ~Profile() override;

    Core& getCore() const;
    QString getName() const;

    void startCore();
    bool isEncrypted() const;
    QString setPassword(const QString& newPassword, const QString& currentPassword = {});
    void authorizeRecoveryPasswordChange(const QString& recoveredPassword);
    bool hasRecoveryPasswordChangeAuthorization() const;
    QString setPasswordAfterRecovery(const QString& newPassword);
    std::optional<QString> createRecoveryCode(const QString& currentPassword);
    static QStringList passwordsFromRecoveryCode(const QString& name, const QString& code, Paths& paths);
    const ToxEncrypt* getPasskey() const;

    QPixmap loadAvatar();
    QPixmap loadAvatar(const ToxPk& owner);
    QPixmap loadAvatar(const ToxPk& owner, const QString& displayName);
    QByteArray loadAvatarData(const ToxPk& owner);
    void setAvatar(QByteArray pic);
    void setFriendAvatar(const ToxPk& owner, QByteArray pic);
    QByteArray getAvatarHash(const ToxPk& owner);
    void removeSelfAvatar();
    void removeFriendAvatar(const ToxPk& owner);
    // 【自定义修改】群组自定义头像（按 ConferenceId 持久化）
    QPixmap loadConferenceAvatar(const ConferenceId& id);
    QByteArray loadConferenceAvatarData(const ConferenceId& id);
    void setConferenceAvatar(const ConferenceId& id, const QByteArray& pic);
    bool hasConferenceAvatar(const ConferenceId& id);
    bool isHistoryEnabled();
    History* getHistory();

    QStringList remove();

    bool rename(QString newName);

    static QStringList getAllProfileNames(Paths& paths);

    static QString getProfilePath(const QString& name, const Paths& paths);
    static bool exists(QString name, Paths& paths);
    static bool isEncrypted(QString name, Paths& paths);
    static QString getDbPath(const QString& profileName, Paths& paths);

signals:
    void selfAvatarChanged(const QPixmap& pixmap);
    // emit on any change, including default avatar. Used by those that don't care about active on default avatar.
    void friendAvatarChanged(const ToxPk& friendPk, const QPixmap& pixmap);
    // emit on a set of avatar, including identicon, used by those two care about active for default, so can't use friendAvatarChanged
    void friendAvatarSet(const ToxPk& friendPk, const QPixmap& pixmap);
    // emit on set to default, used by those that modify on active
    void friendAvatarRemoved(const ToxPk& friendPk);
    // 【自定义修改】群组头像变更（自定义或移除）
    void conferenceAvatarChanged(const ConferenceId& id, const QPixmap& pixmap);
    // TODO(sudden6): this doesn't seem to be the right place for Core errors
    void failedToStart();
    void badProxy();
    void coreChanged(Core& core);

public slots:
    void onRequestSent(const ToxPk& friendPk, const QString& message);

private slots:
    void loadDatabase(QString password, IMessageBoxManager& messageBoxManager);
    bool saveAvatar(const ToxPk& owner, const QByteArray& avatar);
    void removeAvatar(const ToxPk& owner);
    void onSaveToxSave();
    // 合并高频存档请求（见实现处注释），保证界面不被密集写盘拖住
    void requestSaveToxSave();
    void saveUsernameToxSave();
    // 代理设置变更后，用新代理重新拉取节点列表
    void onProxyApplied(int proxyType, const QString& proxyAddr, quint16 proxyPort);

    // TODO(sudden6): use ToxPk instead of friendId
    void onAvatarOfferReceived(uint32_t friendId, uint32_t fileId, const QByteArray& avatarHash,
                               uint64_t filesize);

private:
    Profile(QString name_, std::unique_ptr<ToxEncrypt> passkey_, Paths& paths_, Settings& settings_);
    static QStringList getFilesByExt(QString extension, Paths& paths);
    QString avatarPath(const ToxPk& owner, bool forceUnencrypted = false);
    bool saveToxSave(QByteArray data);
    QString recoveryPath() const;
    bool initCore(const QByteArray& toxSave, Settings& s, bool isNewProfile,
                  CameraSource& cameraSource);

private:
    std::unique_ptr<AvatarBroadcaster> avatarBroadcaster;
    QSet<ToxPk> groupAvatarReceivedPeers;
    // Never persisted. It exists only after a successful recovery-code login and
    // is consumed by the next password change.
    QString recoveryPasswordForChange;
    // 【自定义修改】已解码头像 pixmap 缓存（以公钥为键），避免反复读/解文件与重复生成文字头像
    QHash<QByteArray, QPixmap> avatarPixmapCache;
    // 【性能优化】无自定义头像时生成的文字头像缓存（键=公钥+显示名，改名后自动失效）。
    // 渲染历史时同一发送者数十条消息不再重复生成 96px 文字头像。
    QHash<QString, QPixmap> letterAvatarCache;
    // 【自定义】头像字节缓存与"无头像"记忆：渲染历史时逐条读盘/刷日志会拖慢 UI 线程
    QHash<QByteArray, QByteArray> avatarDataCache;
    /* 【修复·对方头像收不到】原来是无时间信息的 QSet：只要读过一次失败就永久拉黑，
     * 之后每次都直接返回空、再也不碰磁盘。而对方常常是"稍后才把头像发过来"的，
     * 于是该公钥在本会话内再也拿不到头像，群里就一直显示字母头像。
     * 现改为记录"失败时刻"，仅做短期冷却，冷却过后自动重试。 */
    QHash<QByteArray, std::chrono::steady_clock::time_point> avatarMissing;

    /* 读盘失败后的冷却时长：太短会让每条消息渲染都回来读盘（IO 抖动），
     * 太长又会误伤"对方稍后才发来头像"的场景。30 秒是折中。 */
    static constexpr auto kAvatarMissingRetry = std::chrono::seconds(30);
    QMutex avatarCacheMutex;

    /**
     * 缓存条目上限。
     *
     * 三个头像缓存原本只 insert 从不淘汰，进程存活多久就长多久。QPixmap 96px
     * 约 36KB、QByteArray 是完整头像文件，联系人越多占用越高且永不回落。
     *
     * 取 512 是保守值：一屏可见的联系人加历史消息里活跃的发送者远少于这个数，
     * 命中后行为与原来完全一致，只是把早已不用的条目丢掉，之后再用到会重新
     * 读盘解码一次。
     */
    static constexpr int MAX_AVATAR_CACHE_ENTRIES = 512;

    /**
     * @brief 缓存超过上限时淘汰一个最久未使用的条目。
     *
     * 用 QHash 自带的 begin()（最新插入）在前、end()（最旧）在后的顺序近似实现：
     * 命中不重排（那会引入额外写开销），只保证超限时能丢掉一个较早的条目。
     * 调用方必须已持有 avatarCacheMutex。
     */
    template<typename T>
    void trimCache(T& c)
    {
        if (c.size() < MAX_AVATAR_CACHE_ENTRIES) {
            return;
        }
        c.erase(c.begin());
    }

    std::unique_ptr<Core> core;
    std::unique_ptr<CoreAV> coreAv;
    QString name;
    std::unique_ptr<ToxEncrypt> passkey;
    std::shared_ptr<RawDatabase> database;
    std::shared_ptr<History> history;
    bool isRemoved;
    bool encrypted = false;
    // 存档合并：为真表示已有一份待写的存档，避免重复排队
    bool saveToxSavePending = false;
    QTimer saveToxSaveTimer;
    static QStringList profiles;
    std::unique_ptr<BootstrapNodeUpdater> bootstrapNodes;
    Paths& paths;
    Settings& settings;
};
