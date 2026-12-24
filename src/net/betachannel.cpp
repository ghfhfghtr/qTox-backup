/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "betachannel.h"
#include "networkrequestpolicy.h"
#include "updateverify.h"
#include "src/persistence/settings.h"
#include "src/persistence/errorlogpath.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

BetaChannel::BetaChannel(const Settings& settings_, QObject* parent)
    : QObject(parent), settings(settings_), preferencesPath(QDir(settings.getPaths().getSettingsDirPath())
        .filePath(QStringLiteral("beta-channel.json")))
{
    QFile file(preferencesPath);
    if (file.open(QIODevice::ReadOnly) && file.size() < 16384) {
        const auto data = QJsonDocument::fromJson(file.readAll()).object();
        token = data["token"].toString();
        campaign = data["campaign"].toString();
        device = data["device"].toString();
    }
    if (device.isEmpty()) device = QUuid::createUuid().toString(QUuid::WithoutBraces);
}

BetaChannel::~BetaChannel()
{
    disconnect(this, nullptr, nullptr, nullptr);
    cancelPending();
}

void BetaChannel::cancelPending()
{
    for (auto* reply : network.findChildren<QNetworkReply*>()) {
        if (reply->isFinished()) continue;
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    const bool changed = pending;
    pending = false;
    if (changed) emit busyChanged();
}

bool BetaChannel::save()
{
    QDir().mkpath(QFileInfo(preferencesPath).absolutePath());
    QSaveFile file(preferencesPath);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const auto data = QJsonDocument(QJsonObject{{"token", token}, {"device", device}, {"campaign", campaign}}).toJson();
    return file.write(data) == data.size() && file.commit();
}

void BetaChannel::join(const QString& code)
{
    if (pending) return;
    const QString trimmed = code.trimmed();
    static const QRegularExpression format(QStringLiteral("^[0-9]{8}$"));
    if (!format.match(trimmed).hasMatch()) { emit error(tr("请输入8位数字内测码。")); return; }
    if (!save()) { emit error(tr("无法保存客户端标识，请检查配置目录权限。")); return; }
    discover(QStringLiteral("join"), trimmed);
}

void BetaChannel::leave()
{
    if (pending) return;
    const auto previous = token;
    const auto previousName = campaign;
    token.clear(); campaign.clear(); service.clear();
    if (!save()) {
        token = previous; campaign = previousName;
        emit error(tr("无法保存通道设置，请检查配置目录权限。"));
        return;
    }
    emit stateChanged();
}

void BetaChannel::fetchManifest()
{
    if (pending || !enabled()) { emit unavailable(); return; }
    discover(QStringLiteral("manifest"));
}

void BetaChannel::discover(const QString& action, const QString& code)
{
    pending = true;
    network.setProxy(settings.getProxy());
    QNetworkRequest req(QUrl(QStringLiteral("https://tox.ccwu.cc/beta-service.json")));
    NetworkRequestPolicy::applyCompatibilityPolicy(req);
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    auto* reply = network.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, action, code] {
        QByteArray verified;
        const bool valid = reply->error() == QNetworkReply::NoError && reply->bytesAvailable() < 65536
            && verifyUpdateManifest(reply->readAll(), &verified);
        const QUrl endpoint(QJsonDocument::fromJson(verified).object()["serviceUrl"].toString());
        reply->deleteLater();
        if (!valid || endpoint.scheme() != QStringLiteral("https") || endpoint.host().isEmpty()
            || !endpoint.userInfo().isEmpty() || endpoint.hasQuery() || endpoint.hasFragment()) {
            pending = false;
            if (action == QStringLiteral("join")) emit error(tr("内测服务暂不可用，请稍后重试。"));
            else emit unavailable();
            return;
        }
        service = endpoint;
        request(action, code);
    });
}

void BetaChannel::request(const QString& action, const QString& code)
{
    QNetworkRequest req(service.resolved(QUrl(QLatin1Char('/') + action)));
    NetworkRequestPolicy::applyCompatibilityPolicy(req);
    req.setTransferTimeout(20000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setRawHeader("Cache-Control", "no-store");
    QNetworkReply* reply;
    const bool joining = action == QStringLiteral("join");
    if (joining) {
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = network.post(req, QJsonDocument(QJsonObject{{"code", code}, {"device", device}}).toJson());
    } else {
        req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        reply = network.get(req);
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply, joining] {
        pending = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool success = reply->error() == QNetworkReply::NoError && status == 200 && reply->bytesAvailable() <= 1048576;
        qtoxDiagnosticEvent("更新通道", joining ? "验证内测资格返回" : "读取内测清单返回",
            QStringLiteral("HTTP=%1 成功=%2").arg(status).arg(success), 5000, !success);
        const auto bytes = reply->readAll();
        reply->deleteLater();
        if (!success) {
            if (!joining && (status == 401 || status == 403)) leave();
            if (joining) {
                const QString serverErr = QJsonDocument::fromJson(bytes).object()[QStringLiteral("error")].toString();
                QString msg;
                if (status == 429) {
                    msg = tr("尝试过于频繁，请稍后重试。");
                } else if (status == 403) {
                    if (serverErr == QStringLiteral("campaign_full")) {
                        msg = tr("该内测轮次名额已满。");
                    } else if (serverErr == QStringLiteral("campaign_inactive")) {
                        msg = tr("该内测轮次已结束。");
                    } else if (serverErr == QStringLiteral("invalid_code")) {
                        msg = tr("内测码无效，请核对后重试。");
                    } else {
                        msg = tr("内测码无效、已结束或名额已满。");
                    }
                } else {
                    msg = tr("连接内测服务失败，请稍后重试。");
                }
                emit error(msg);
            } else {
                emit unavailable();
            }
            return;
        }
        if (!joining) { emit manifestReady(bytes); return; }
        const auto object = QJsonDocument::fromJson(bytes).object();
        const QString nextToken = object["token"].toString();
        if (!QRegularExpression(QStringLiteral("^[a-f0-9]{64}$")).match(nextToken).hasMatch()) {
            emit error(tr("内测服务返回无效凭据。")); return;
        }
        const auto old = token, oldName = campaign;
        token = nextToken; campaign = object["campaign"].toString().left(100);
        if (!save()) {
            token = old; campaign = oldName;
            emit error(tr("无法保存内测资格，请检查配置目录权限。")); return;
        }
        emit stateChanged();
        emit joined();
    });
}
