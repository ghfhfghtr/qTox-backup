/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "voicechanger.h"
#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QPointer>
#include <QFile>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QUrl>
#include <QThread>
#include <memory>
class QLockFile;
namespace VoiceChange {
// 模型、参考声线和推理运行组件共用的下载、续传、校验与持久化入口。
class ModelAssets final : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Checking, Downloading, Verifying, Paused, Ready, Error };
    Q_ENUM(State)
    explicit ModelAssets(QObject* parent=nullptr, const QString& root={},
                         const QUrl& manifest=QUrl(QStringLiteral("https://tox.ccwu.cc/models/voice-changer/manifest-v1.json")));
    ~ModelAssets() override;
    static ModelAssets& instance();
    static QString directory();
    static QString platform();
    static QString runtimeExecutable(const QString& root,const QString& digest);
    static Options managedOptions(Options options);
    static bool unpackRuntime(const QString& bundle,const QString& destination,QString* error);
    State state() const { return currentState; }
    QString message() const { return currentMessage; }
    QString selectedVoice() const { return voice; }
    bool ready(const QString& reference) const;
    qint64 requiredBytes(const QString& reference) const;
    void inspect(const QString& reference); // 只取小清单，不下载模型。
    void download(const QString& reference); // 仅用户点击后调用。
    void pause();
    void setProxy(const QNetworkProxy& proxy);
signals:
    void changed();
    void progress(qint64 received,qint64 total,qint64 bytesPerSecond);
private:
    struct Asset { QString id,name,hash; QUrl url; qint64 size=0,unpacked=0; bool runtime=false; };
    void setState(State state,const QString& text);
    bool parseManifest(const QByteArray& envelope);
    void fetchManifest(bool consent);
    QList<Asset> required(const QString& reference) const;
    bool validReceipt(const Asset& asset) const;
    void next();
    void receive();
    void finished();
    void verify(const Asset& asset,const QString& path,bool partial);
    void fail(const QString& text);
    void stopReply();
    QString assetPath(const Asset& a) const;
    QString receiptPath(const Asset& a) const;
    QString root,voice=QStringLiteral("male-1"),currentMessage;
    QUrl manifestUrl;
    QNetworkAccessManager network;
    QPointer<QNetworkReply> reply;
    QPointer<QThread> verifier;
    std::unique_ptr<QLockFile> downloadLock;
    QJsonObject catalog;
    QList<Asset> queue;
    State currentState=State::Idle;
    QFile partialFile;
    QElapsedTimer transferClock;
    qint64 completedBytes=0,totalBytes=0,offset=0,sessionBytes=0;
    bool headersAccepted=false,manifestRequest=false;
    int manifestRetries=0,downloadRetries=0;
    QNetworkProxy configuredProxy{QNetworkProxy::DefaultProxy};
};
}
