/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "recoveryvault.h"
#include "src/core/toxencrypt.h"

#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <sodium.h>

namespace {
constexpr int MaxRecordBytes = 32768;
constexpr int MaxPasswordBytes = 4096;

struct Record {
    QByteArray codeEnvelope;
    QByteArray passwordEnvelope;
};

std::optional<Record> parse(const QByteArray& bytes)
{
    if (bytes.isEmpty() || bytes.size() > MaxRecordBytes) return {};
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return {};
    const auto json = doc.object();
    if (json.value(QStringLiteral("version")).toInt() != 1) return {};
    const auto code = QByteArray::fromBase64(json.value(QStringLiteral("codeEnvelope")).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    const auto password = QByteArray::fromBase64(json.value(QStringLiteral("passwordEnvelope")).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (code.isEmpty() || password.isEmpty()) return {};
    return Record{code, password};
}

bool validCode(const QString& code)
{
    const auto latin = code.toLatin1();
    const auto raw = QByteArray::fromBase64(latin, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    return raw.size() == 32 && raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) == latin;
}

std::optional<QByteArray> seal(const QString& password, const QString& code)
{
    const auto passwordBytes = password.toUtf8();
    if (passwordBytes.isEmpty() || passwordBytes.size() > MaxPasswordBytes || !validCode(code)) return {};
    const auto a = ToxEncrypt::encryptPass(password, code.toLatin1());
    const auto b = ToxEncrypt::encryptPass(code, passwordBytes);
    if (a.isEmpty() || b.isEmpty()) return {};
    QJsonObject object{{QStringLiteral("version"), 1},
                       {QStringLiteral("codeEnvelope"), QString::fromLatin1(a.toBase64())},
                       {QStringLiteral("passwordEnvelope"), QString::fromLatin1(b.toBase64())}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
}

namespace {
bool validStoredRecord(const QByteArray& record)
{
    if (record.isEmpty() || record.size() > 131072) return false;
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(record, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto version = doc.object().value(QStringLiteral("version")).toInt();
    if ((version == 1 && !parse(record)) || (version != 1 && version != 2)) return false;
    if (version == 2) {
        const auto object = doc.object();
        const auto previous = QByteArray::fromBase64(object.value(QStringLiteral("previous")).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        const auto next = QByteArray::fromBase64(object.value(QStringLiteral("next")).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!parse(previous) || !parse(next)) return false;
    }
    return true;
}
}

bool RecoveryVault::saveRecord(const QString& path, const QByteArray& record)
{
    if (path.isEmpty() || !validStoredRecord(record)) return false;
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (file.write(record) != record.size()) { file.cancelWriting(); return false; }
    return file.commit();
}

std::optional<QByteArray> RecoveryVault::loadRecord(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > 131072) return {};
    const auto bytes = file.read(131073);
    if (bytes.isEmpty() || bytes.size() > 131072 || file.error() != QFileDevice::NoError) return {};
    if (!validStoredRecord(bytes)) return {};
    return bytes;
}

std::optional<RecoveryVault::Created> RecoveryVault::create(const QString& password)
{
    if (sodium_init() < 0) return {};
    QByteArray random(32, '\0');
    randombytes_buf(random.data(), size_t(random.size()));
    const auto code = QString::fromLatin1(random.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    sodium_memzero(random.data(), size_t(random.size()));
    const auto record = seal(password, code);
    if (!record) return {};
    return Created{code, *record};
}

std::optional<QString> RecoveryVault::recover(const QByteArray& bytes, const QString& code)
{
    const auto record = parse(bytes);
    if (!record || !validCode(code)) return {};
    const auto password = ToxEncrypt::decryptPass(code, record->passwordEnvelope);
    if (password.isEmpty() || password.size() > MaxPasswordBytes) return {};
    return QString::fromUtf8(password);
}

std::optional<QByteArray> RecoveryVault::preparePasswordChange(const QByteArray& bytes,
                                                                const QString& oldPassword,
                                                                const QString& newPassword)
{
    const auto changed = changePassword(bytes, oldPassword, newPassword);
    if (!changed) return {};
    const QJsonObject pending{{QStringLiteral("version"), 2},
                              {QStringLiteral("previous"), QString::fromLatin1(bytes.toBase64())},
                              {QStringLiteral("next"), QString::fromLatin1(changed->toBase64())}};
    return QJsonDocument(pending).toJson(QJsonDocument::Compact);
}

QStringList RecoveryVault::recoverCandidates(const QByteArray& bytes, const QString& code)
{
    QStringList result;
    const auto add = [&](const QByteArray& record) {
        const auto value = recover(record, code);
        if (value && !result.contains(*value)) result.append(*value);
    };
    if (bytes.isEmpty() || bytes.size() > 131072 || !validCode(code)) return result;
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return result;
    const auto object = doc.object();
    if (object.value(QStringLiteral("version")).toInt() == 1) {
        add(bytes);
    } else if (object.value(QStringLiteral("version")).toInt() == 2) {
        const auto decode = [&](const char* field) {
            return QByteArray::fromBase64(object.value(QLatin1String(field)).toString().toLatin1(),
                                          QByteArray::AbortOnBase64DecodingErrors);
        };
        add(decode("previous"));
        add(decode("next"));
    }
    return result;
}

std::optional<QByteArray> RecoveryVault::changePassword(const QByteArray& bytes,
                                                         const QString& oldPassword,
                                                         const QString& newPassword)
{
    const auto record = parse(bytes);
    if (!record || oldPassword.isEmpty()) return {};
    const auto code = QString::fromLatin1(ToxEncrypt::decryptPass(oldPassword, record->codeEnvelope));
    const auto previous = recover(bytes, code);
    if (!previous || *previous != oldPassword) return {};
    return seal(newPassword, code);
}
