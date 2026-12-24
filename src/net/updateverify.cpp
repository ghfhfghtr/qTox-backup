/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/net/updateverify.h"
#include "src/net/update_public_key.h"

#include <QByteArray>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>

#ifdef QTOX_HAVE_OPENSSL
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#endif

#ifdef QTOX_HAVE_OPENSSL

namespace {

// 从内置 DER 公钥(base64)构建 EVP_PKEY 用于验签。
// 失败返回 nullptr（不应发生，属于参数错误）。
EVP_PKEY* loadPublicKey()
{
    QByteArray der = QByteArray::fromBase64(kQtoxUpdatePublicKeyDerBase64);
    if (der.isEmpty()) {
        qWarning() << "update verify: empty embedded public key";
        return nullptr;
    }
    const unsigned char* p = reinterpret_cast<const unsigned char*>(der.constData());
    EVP_PKEY* key = d2i_PUBKEY(nullptr, &p, static_cast<long>(der.size()));
    if (!key) {
        qWarning() << "update verify: failed to parse embedded public key DER";
        return nullptr;
    }
    return key;
}

} // namespace

bool verifyUpdateManifest(const QByteArray& envelopeJson, QByteArray* payloadOut)
{
    const QJsonObject env = QJsonDocument::fromJson(envelopeJson).object();
    if (env.isEmpty()) {
        qWarning() << "update verify: manifest is not valid JSON";
        return false;
    }

    // 只接受已知 schema，拒绝未知 schema（不做尽力猜测）。
    if (env[QStringLiteral("schema")].toInt() != 2) {
        qWarning() << "update verify: unknown schema, refusing";
        return false;
    }

    const QByteArray payloadB64 = env[QStringLiteral("payload")].toString().toLatin1();
    const QByteArray sigB64 = env[QStringLiteral("signature")].toString().toLatin1();
    if (payloadB64.isEmpty() || sigB64.isEmpty()) {
        qWarning() << "update verify: missing payload or signature";
        return false;
    }

    const QByteArray payload = QByteArray::fromBase64(payloadB64);
    const QByteArray signature = QByteArray::fromBase64(sigB64);
    if (payload.isEmpty() || signature.isEmpty()) {
        qWarning() << "update verify: bad base64 in payload or signature";
        return false;
    }

    EVP_PKEY* key = loadPublicKey();
    if (!key) {
        return false;
    }

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    bool ok = false;
    // 与发布端 update_signing.py 一致：RSA PKCS#1 v1.5 + SHA-256。
    if (ctx) {
        if (EVP_DigestVerifyInit(ctx, nullptr, EVP_sha256(), nullptr, key) == 1
            && EVP_DigestVerify(ctx,
                                reinterpret_cast<const unsigned char*>(signature.constData()),
                                static_cast<size_t>(signature.size()),
                                reinterpret_cast<const unsigned char*>(payload.constData()),
                                static_cast<size_t>(payload.size())) == 1) {
            ok = true;
        } else {
            qWarning() << "update verify: signature verification failed (tampered or wrong key)";
        }
        EVP_MD_CTX_free(ctx);
    }
    EVP_PKEY_free(key);

    if (!ok) {
        return false;
    }

    if (payloadOut) {
        *payloadOut = payload;
    }
    return true;
}

#else // !QTOX_HAVE_OPENSSL

// 无 OpenSSL 时 fail-closed：绝不相信未验签的 manifest。
bool verifyUpdateManifest(const QByteArray& envelopeJson, QByteArray* payloadOut)
{
    Q_UNUSED(envelopeJson);
    Q_UNUSED(payloadOut);
    qWarning() << "update verify: OpenSSL unavailable, refusing unsigned manifest";
    return false;
}

#endif // QTOX_HAVE_OPENSSL
