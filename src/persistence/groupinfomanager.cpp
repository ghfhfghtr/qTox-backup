/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "groupinfomanager.h"

#include <QFile>
#include <QSaveFile>
#include <QMutexLocker>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

GroupInfoManager& GroupInfoManager::getInstance()
{
    static GroupInfoManager instance;
    return instance;
}

void GroupInfoManager::init(const QString& settingsDir)
{
    GroupInfoManager& self = getInstance();
    const QMutexLocker<QRecursiveMutex> lock{&self.mutex};
    if (self.settingsDir == settingsDir) {
        return;
    }
    self.settingsDir = settingsDir;
    self.load();
}

GroupInfoManager::GroupInfoManager(QObject* parent)
    : QObject(parent)
{
}

QString GroupInfoManager::filePath() const
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    return settingsDir + QStringLiteral("groupinfo.json");
}

QString GroupInfoManager::getDescription(const ConferenceId& conferenceId) const
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    return descriptions.value(conferenceId.toString());
}

QString GroupInfoManager::getRecordedConferenceName(const ConferenceId& conferenceId) const
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    return conferences.value(conferenceId.toString());
}

QMap<QString, QString> GroupInfoManager::getRecordedConferences() const
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    return conferences;
}

void GroupInfoManager::recordConference(const ConferenceId& conferenceId, const QString& name)
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString idStr = conferenceId.toString();
    if (idStr.isEmpty()) {
        return;
    }
    const QString trimmed = name.trimmed();
    const QString existing = conferences.value(idStr);
    if (existing == trimmed) {
        return;
    }
    if (trimmed.isEmpty()) {
        conferences.remove(idStr);
    } else {
        conferences[idStr] = trimmed;
    }
    save();
}

void GroupInfoManager::removeConferenceRecord(const ConferenceId& conferenceId)
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString idStr = conferenceId.toString();
    if (!conferences.contains(idStr)) {
        return;
    }
    conferences.remove(idStr);
    save();
}

QString GroupInfoManager::getMemberName(const QString& memberPk) const
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString trimmed = memberPk.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    return memberNames.value(trimmed);
}

void GroupInfoManager::setMemberName(const QString& memberPk, const QString& name)
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString trimmed = memberPk.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    const QString trimmedName = name.trimmed();
    if (trimmedName.isEmpty() || trimmedName == trimmed) {
        return; // 空名或长得像公钥的名不缓存
    }
    const QString existing = memberNames.value(trimmed);
    if (existing == trimmedName) {
        return;
    }
    memberNames[trimmed] = trimmedName;
    save();
}

QStringList GroupInfoManager::getAdminList(const ConferenceId& conferenceId) const
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    return adminLists.value(conferenceId.toString());
}

void GroupInfoManager::setAdminList(const ConferenceId& conferenceId, const QStringList& adminPks)
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString key = conferenceId.toString();
    if (key.isEmpty()) {
        return;
    }
    const QStringList existing = adminLists.value(key);
    if (existing == adminPks) {
        return;
    }
    if (adminPks.isEmpty()) {
        adminLists.remove(key);
    } else {
        adminLists[key] = adminPks;
    }
    save();
}

void GroupInfoManager::setDescription(const ConferenceId& conferenceId, const QString& description)
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString key = conferenceId.toString();
    const QString trimmed = description.trimmed();
    const QString existing = descriptions.value(key);
    if (existing == trimmed) {
        return;
    }
    if (trimmed.isEmpty()) {
        descriptions.remove(key);
    } else {
        descriptions[key] = trimmed;
    }
    save();
    lock.unlock();
    emit descriptionChanged(conferenceId, trimmed);
}

void GroupInfoManager::load()
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    descriptions.clear();
    conferences.clear();
    memberNames.clear();
    adminLists.clear();
    memberRosters.clear();
    memberIdentities.clear();
    departedMembers.clear();
    if (settingsDir.isEmpty()) {
        return;
    }
    QFile file(filePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    const QJsonObject root = doc.object();
    const QJsonArray arr = root[QStringLiteral("groups")].toArray();
    for (const QJsonValue& val : arr) {
        const QJsonObject obj = val.toObject();
        const QString id = obj[QStringLiteral("conferenceId")].toString();
        const QString desc = obj[QStringLiteral("description")].toString();
        if (!id.isEmpty()) {
            descriptions[id] = desc;
        }
    }
    const QJsonArray confArr = root[QStringLiteral("conferences")].toArray();
    for (const QJsonValue& val : confArr) {
        const QJsonObject obj = val.toObject();
        const QString id = obj[QStringLiteral("conferenceId")].toString();
        const QString name = obj[QStringLiteral("name")].toString();
        if (!id.isEmpty()) {
            conferences[id] = name;
        }
    }
    const QJsonArray memberArr = root[QStringLiteral("members")].toArray();
    for (const QJsonValue& val : memberArr) {
        const QJsonObject obj = val.toObject();
        const QString pk = obj[QStringLiteral("pk")].toString();
        const QString name = obj[QStringLiteral("name")].toString();
        if (!pk.isEmpty()) {
            memberNames[pk] = name;
        }
    }
    const auto rosters = root.value(QStringLiteral("memberRosters")).toObject();
    for (auto it = rosters.begin(); it != rosters.end(); ++it) {
        const auto scope = it.value().toObject();
        const auto members = scope.value(QStringLiteral("members")).toObject();
        const auto identities = scope.value(QStringLiteral("identities")).toObject();
        for (auto member = members.begin(); member != members.end(); ++member)
            if (member.key().size() == 64 && QByteArray::fromHex(member.key().toLatin1()).size() == 32)
                memberRosters[it.key()].insert(member.key(), member.value().toString());
        for (auto identity = identities.begin(); identity != identities.end(); ++identity)
            if (identity.key().size() == 64 && identity.value().toString().size() == 64)
                memberIdentities[it.key()].insert(identity.key(), identity.value().toString());
        for (const auto& peer : scope.value(QStringLiteral("departed")).toArray()) {
            departedMembers[it.key()].insert(peer.toString());
            memberRosters[it.key()].remove(peer.toString());
        }
    }
    const QJsonArray adminArr = root[QStringLiteral("admins")].toArray();
    for (const QJsonValue& val : adminArr) {
        const QJsonObject obj = val.toObject();
        const QString id = obj[QStringLiteral("conferenceId")].toString();
        const QJsonArray pks = obj[QStringLiteral("admins")].toArray();
        if (id.isEmpty()) continue;
        QStringList list;
        for (const QJsonValue& pkVal : pks) {
            const QString pk = pkVal.toString();
            if (!pk.isEmpty()) {
                list << pk;
            }
        }
        adminLists[id] = list;
    }
}

void GroupInfoManager::save()
{
    QMutexLocker<QRecursiveMutex> lock{&mutex};
    if (settingsDir.isEmpty()) {
        return;
    }
    QSaveFile file(filePath());
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    QJsonArray arr;
    for (auto it = descriptions.begin(); it != descriptions.end(); ++it) {
        QJsonObject obj;
        obj[QStringLiteral("conferenceId")] = it.key();
        obj[QStringLiteral("description")] = it.value();
        arr.append(obj);
    }
    QJsonArray confArr;
    for (auto it = conferences.begin(); it != conferences.end(); ++it) {
        QJsonObject obj;
        obj[QStringLiteral("conferenceId")] = it.key();
        obj[QStringLiteral("name")] = it.value();
        confArr.append(obj);
    }
    QJsonArray memberArr;
    for (auto it = memberNames.begin(); it != memberNames.end(); ++it) {
        QJsonObject obj;
        obj[QStringLiteral("pk")] = it.key();
        obj[QStringLiteral("name")] = it.value();
        memberArr.append(obj);
    }
    QJsonArray adminArr;
    for (auto it = adminLists.begin(); it != adminLists.end(); ++it) {
        QJsonObject obj;
        obj[QStringLiteral("conferenceId")] = it.key();
        QJsonArray pks;
        for (const QString& pk : it.value()) {
            pks.append(pk);
        }
        obj[QStringLiteral("admins")] = pks;
        adminArr.append(obj);
    }
    QJsonObject root;
    root[QStringLiteral("groups")] = arr;
    root[QStringLiteral("conferences")] = confArr;
    root[QStringLiteral("members")] = memberArr;
    root[QStringLiteral("admins")] = adminArr;
    QJsonObject rosters;
    QSet<QString> scopes;
    for (const auto& key : memberRosters.keys()) scopes.insert(key);
    for (const auto& key : departedMembers.keys()) scopes.insert(key);
    for (const auto& key : scopes) {
        QJsonObject members, identities;
        const auto names = memberRosters.value(key);
        const auto ids = memberIdentities.value(key);
        for (auto it = names.begin(); it != names.end(); ++it) members.insert(it.key(), it.value());
        for (auto it = ids.begin(); it != ids.end(); ++it) identities.insert(it.key(), it.value());
        QJsonArray departed;
        for (const auto& peer : departedMembers.value(key)) departed.append(peer);
        rosters.insert(key, QJsonObject{{QStringLiteral("members"), members},
            {QStringLiteral("identities"), identities}, {QStringLiteral("departed"), departed}});
    }
    root.insert(QStringLiteral("memberRosters"), rosters);
    const auto bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(bytes) != bytes.size() || !file.commit())
        qWarning("群成员资料保存失败，保留原有文件");
}


namespace {
QString rosterScope(const QString& account, const ConferenceId& group)
{
    if (account.isEmpty() || group.isEmpty()) return {};
    return account.toUpper() + QLatin1Char(':') + group.toString().toUpper();
}
}

QMap<QString, QString> GroupInfoManager::getMemberRoster(const QString& account, const ConferenceId& group) const
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    return memberRosters.value(rosterScope(account, group));
}

QMap<QString, QString> GroupInfoManager::getRetainedMemberRoster(const QString& account, const ConferenceId& group) const
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    const auto scope = rosterScope(account, group);
    QMap<QString, QString> result;
    const auto names = memberRosters.value(scope);
    const auto identities = memberIdentities.value(scope);
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        // 未经确认的旧名称留作显示名缓存，不再凭空增加成员计数。
        if (identities.contains(it.key()) && !departedMembers.value(scope).contains(it.key()))
            result.insert(it.key(), it.value());
    }
    return result;
}

QString GroupInfoManager::getMemberIdentity(const QString& account, const QString& peer) const
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString prefix = account.toUpper() + QLatin1Char(':');
    const QString key = peer.toUpper();
    QString owner;
    for (auto it = memberIdentities.cbegin(); it != memberIdentities.cend(); ++it) {
        if (!it.key().startsWith(prefix) || departedMembers.value(it.key()).contains(key)) continue;
        const auto candidate = it.value().value(key);
        if (candidate.isEmpty() || candidate == key) continue;
        if (!owner.isEmpty() && owner != candidate) return {}; // 冲突身份不用于合并。
        owner = candidate;
    }
    return owner;
}

QSet<QString> GroupInfoManager::getDepartedMembers(const QString& account, const ConferenceId& group) const
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    return departedMembers.value(rosterScope(account, group));
}

void GroupInfoManager::rememberMemberRoster(const QString& account, const ConferenceId& group,
                                           const QMap<QString, QString>& observed)
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString scope = rosterScope(account, group);
    if (scope.isEmpty() || observed.isEmpty()) return;
    const auto old = memberRosters.value(scope);
    auto next = old;
    const auto departed = departedMembers.value(scope);
    for (auto it = observed.begin(); it != observed.end(); ++it) {
        const auto peer = it.key().toUpper();
        if (peer.size() != 64 || departed.contains(peer)) continue;
        if (!next.contains(peer) || !it.value().isEmpty()) next.insert(peer, it.value());
    }
    if (old == next) return;
    memberRosters.insert(scope, next);
    save();
}

void GroupInfoManager::confirmMemberJoined(const QString& account, const ConferenceId& group,
                                          const QString& peer, const QString& name)
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString scope = rosterScope(account, group), key = peer.toUpper();
    if (scope.isEmpty() || key.size() != 64) return;
    const bool removed = departedMembers[scope].remove(key);
    const bool missingEvidence = !memberIdentities[scope].contains(key);
    if (missingEvidence) memberIdentities[scope].insert(key, key);
    const bool changed = missingEvidence || !memberRosters[scope].contains(key)
        || (!name.isEmpty() && memberRosters[scope].value(key) != name);
    if (!removed && !changed) return;
    if (!memberRosters[scope].contains(key) || !name.isEmpty()) memberRosters[scope].insert(key, name);
    save();
}

void GroupInfoManager::confirmMemberLeft(const QString& account, const ConferenceId& group, const QString& peer)
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString scope = rosterScope(account, group), key = peer.toUpper();
    if (scope.isEmpty() || key.size() != 64) return;
    const bool removed = memberRosters[scope].remove(key) > 0;
    const bool marked = departedMembers[scope].contains(key);
    departedMembers[scope].insert(key);
    memberIdentities[scope].remove(key);
    if (removed || !marked) save();
}

QStringList GroupInfoManager::confirmMemberIdentity(const QString& account, const ConferenceId& group,
                                                   const QString& peer, const QString& identity)
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString scope = rosterScope(account, group), key = peer.toUpper(), owner = identity.toUpper();
    if (scope.isEmpty() || key.size() != 64 || owner.size() != 64) return {};
    QStringList replaced;
    const auto identities = memberIdentities.value(scope);
    for (auto it = identities.begin(); it != identities.end(); ++it)
        if (it.key() != key && it.value() == owner) replaced.append(it.key());
    for (const auto& old : replaced) confirmMemberLeft(account, group, old);
    if (memberIdentities[scope].value(key) != owner) {
        memberIdentities[scope].insert(key, owner);
        save();
    }
    return replaced;
}

void GroupInfoManager::clearMemberRoster(const QString& account, const ConferenceId& group)
{
    const QMutexLocker<QRecursiveMutex> lock{&mutex};
    const QString scope = rosterScope(account, group);
    const bool namesChanged = memberRosters.remove(scope) > 0;
    const bool identitiesChanged = memberIdentities.remove(scope) > 0;
    const bool departuresChanged = departedMembers.remove(scope) > 0;
    const bool changed = namesChanged || identitiesChanged || departuresChanged;
    if (changed) save();
}
