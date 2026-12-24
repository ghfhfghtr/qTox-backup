/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "modelassets.h"
#include "src/net/networkrequestpolicy.h"
#include "src/net/updateverify.h"
#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include <QLockFile>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QUuid>
#include <QSet>
#include <QDateTime>
#include <QDebug>
#include <QTimer>
#include <algorithm>
#include <QtEndian>
namespace VoiceChange {
namespace {
constexpr qint64 MaxFile=256LL*1024*1024,MaxExpanded=512LL*1024*1024;
bool safeName(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_./+-]*$"));
    return name.size()<240 && pattern.match(name).hasMatch() && !name.split('/').contains(QStringLiteral(".."))
        && !name.split('/').contains(QStringLiteral(".")) && !name.contains(QStringLiteral("//"));
}
QByteArray digest(const QString& path) {
    QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while(!file.atEnd()){
        if(QThread::currentThread()->isInterruptionRequested())return {};
        const auto bytes=file.read(1024*1024);if(bytes.isEmpty() && !file.atEnd())return {};
        hash.addData(bytes);
    }
    return hash.result().toHex();
}
bool writeJson(const QString& path,const QJsonObject& data) {
    QSaveFile file(path);const auto bytes=QJsonDocument(data).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
}
QJsonObject readJson(const QString& path) {
    QFile file(path);if(!file.open(QIODevice::ReadOnly) || file.size()>1024*1024)return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
bool trustedPayload(const QByteArray& envelope,QJsonObject* object) {
    QByteArray bytes;if(envelope.size()>1024*1024 || !verifyUpdateManifest(envelope,&bytes))return false;
    *object=QJsonDocument::fromJson(bytes).object();
    return object->value("schema").toString()==QStringLiteral("qtox-voice-assets-v1")
        && object->value("revision").toString()==QStringLiteral("v1");
}

void prepareAssetRequest(QNetworkRequest& request, int timeoutMs)
{
    request.setTransferTimeout(timeoutMs);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::SameOriginRedirectPolicy);
    // Keep model downloads on the same conservative transport path as updates.
    // This avoids Debian 12/13 Qt TLS sessions being closed by some proxies when
    // HTTP/2 connection reuse is negotiated.
    NetworkRequestPolicy::applyCompatibilityPolicy(request);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setRawHeader("User-Agent", "qTox voice-assets");
}

bool isTransientNetworkError(QNetworkReply::NetworkError error)
{
    switch (error) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::TimeoutError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::ProxyConnectionRefusedError:
    case QNetworkReply::ProxyConnectionClosedError:
    case QNetworkReply::ProxyNotFoundError:
    case QNetworkReply::ProxyTimeoutError:
    case QNetworkReply::UnknownNetworkError:
    case QNetworkReply::SslHandshakeFailedError:
        return true;
    default:
        return false;
    }
}
}
ModelAssets::ModelAssets(QObject* parent,const QString& customRoot,const QUrl& manifest)
    :QObject(parent),root(customRoot.isEmpty()?directory():customRoot),manifestUrl(manifest) {
    setProxy(QNetworkProxy::applicationProxy());
    QFile cached(root+QStringLiteral("/manifest.json"));
    if(cached.open(QIODevice::ReadOnly))parseManifest(cached.read(1024*1024+1));
}
void ModelAssets::setProxy(const QNetworkProxy& proxy) {
    configuredProxy = proxy;
    const bool loopback = manifestUrl.host() == QStringLiteral("127.0.0.1")
                          || manifestUrl.host() == QStringLiteral("localhost");
    if (loopback) {
        network.setProxy(QNetworkProxy::NoProxy);
    } else if (proxy.type() != QNetworkProxy::DefaultProxy && proxy.type() != QNetworkProxy::NoProxy) {
        network.setProxy(proxy);
    } else {
        QNetworkProxy effective = proxy;
        auto value = qEnvironmentVariable("HTTPS_PROXY");
        if (value.isEmpty()) value = qEnvironmentVariable("https_proxy");
        const QUrl envProxy(value);
        if (envProxy.isValid() && !envProxy.host().isEmpty() && envProxy.scheme() == QStringLiteral("http")) {
            effective = QNetworkProxy(QNetworkProxy::HttpProxy, envProxy.host(), envProxy.port(80),
                                      envProxy.userName(), envProxy.password());
        }
        network.setProxy(effective);
    }
    network.clearAccessCache();
    network.clearConnectionCache();
}
ModelAssets::~ModelAssets(){stopReply();if(verifier){auto* thread=verifier.data();thread->requestInterruption();thread->wait();delete thread;verifier=nullptr;}if(downloadLock)downloadLock->unlock();}
ModelAssets& ModelAssets::instance(){static auto* assets=new ModelAssets(QCoreApplication::instance());return *assets;}
QString ModelAssets::directory(){
#ifdef Q_OS_WIN
    const auto base=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+QStringLiteral("/qTox");
#else
    const auto base=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+QStringLiteral("/qTox");
#endif
    return base+QStringLiteral("/models/voice-changer/v1");
}
QString ModelAssets::platform(){
#ifdef Q_OS_WIN
    return QStringLiteral("windows-x64");
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
    return QStringLiteral("linux-x64");
#else
    return {};
#endif
}
QString ModelAssets::runtimeExecutable(const QString& path,const QString& hash){
#ifdef Q_OS_WIN
    return path+QStringLiteral("/runtimes/")+hash+QStringLiteral("/python.exe");
#else
    return path+QStringLiteral("/runtimes/")+hash+QStringLiteral("/bin/python3");
#endif
}
Options ModelAssets::managedOptions(Options options){
    if(!options.managedModel)return options;
    const QString path=directory();
    QFile file(path+QStringLiteral("/manifest.json"));QJsonObject data;
    if(file.open(QIODevice::ReadOnly))trustedPayload(file.read(1024*1024+1),&data);
    const auto runtime=data.value("runtimes").toObject().value(platform()).toObject();
    options.modelDirectory=path.toStdString();options.quantized=true;
    const auto ref=QString::fromStdString(options.referenceId);
    const QStringList allowed{QStringLiteral("male-1"),QStringLiteral("male-2"),QStringLiteral("female-1"),
        QStringLiteral("female-2"),QStringLiteral("neutral-1"),QStringLiteral("neutral-2")};
    options.referenceAudio=allowed.contains(ref)?(path+QStringLiteral("/reference/")+ref+QStringLiteral(".wav")).toStdString():std::string{};
    options.pythonExecutable=runtimeExecutable(path,runtime.value("sha256").toString()).toStdString();
    // 缺少可信安装凭据时不允许使用旧的手动路径或系统 Python 回退。
    ModelAssets assets(nullptr,path);
    if(!assets.ready(ref))options.pythonExecutable.clear();
    return options;
}
void ModelAssets::setState(State s,const QString& text){
    if(downloadLock && (s==State::Ready || s==State::Error || s==State::Paused))downloadLock->unlock();
    currentState=s;currentMessage=text;emit changed();
}
QString ModelAssets::assetPath(const Asset& a)const{return root+'/'+a.name;}
QString ModelAssets::receiptPath(const Asset& a)const{return root+QStringLiteral("/receipts/")+a.hash+QStringLiteral(".json");}
bool ModelAssets::parseManifest(const QByteArray& envelope){
    QJsonObject data;if(!trustedPayload(envelope,&data))return false;
    auto objects=data.value("assets").toArray();
    for(const auto& v:data.value("runtimes").toObject())objects.append(v);
    QSet<QString> names,ids;
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{64}$"));
    for(const auto& v:objects){
        const auto a=v.toObject();const QString name=a.value("name").toString(),id=a.value("id").toString();
        const auto size=a.value("size").toInteger();const QUrl url(a.value("url").toString());
        const bool localTest=manifestUrl.scheme()==QStringLiteral("http") &&
            (manifestUrl.host()==QStringLiteral("127.0.0.1") || manifestUrl.host()==QStringLiteral("localhost"));
        if(!safeName(name) || !safeName(id) || names.contains(name) || ids.contains(id) ||
            !hex.match(a.value("sha256").toString()).hasMatch() || size<=0 || size>MaxFile ||
            !url.isValid() || url.host()!=manifestUrl.host() || url.port()!=manifestUrl.port() ||
            url.scheme()!=manifestUrl.scheme() || (!localTest && url.scheme()!=QStringLiteral("https")) ||
            !url.userInfo().isEmpty() || !url.fragment().isEmpty())return false;
        names.insert(name);ids.insert(id);
    }
    catalog=data;
    if(required(QStringLiteral("male-1")).isEmpty()){catalog={};return false;}
    return true;
}
QList<ModelAssets::Asset> ModelAssets::required(const QString& ref)const{
    if(catalog.isEmpty())return {};
    QList<Asset> result;
    const auto runtime=catalog.value("runtimes").toObject().value(platform()).toObject();
    if(runtime.isEmpty())return {};
    auto add=[&](const QJsonObject& a,bool isRuntime){
        result.append({a.value("id").toString(),a.value("name").toString(),a.value("sha256").toString(),
            QUrl(a.value("url").toString()),a.value("size").toInteger(),a.value("unpackedSize").toInteger(),isRuntime});
    };
    const auto unpacked=runtime.value("unpackedSize").toInteger();
    if(unpacked<=0 || unpacked>MaxExpanded)return {};
    add(runtime,true);
    for(const auto& v:catalog.value("assets").toArray()){
        const auto a=v.toObject();const auto id=a.value("id").toString();
        if(id==QStringLiteral("encoder-q8") || id==QStringLiteral("vocoder-q8") || id==ref)add(a,false);
    }
    return result.size()==4?result:QList<Asset>{};
}
bool ModelAssets::validReceipt(const Asset& a)const{
    const auto receipt=readJson(receiptPath(a));
    if(receipt.value("sha256").toString()!=a.hash)return false;
    if(a.runtime)return QFileInfo(runtimeExecutable(root,a.hash)).isExecutable()
        && readJson(root+QStringLiteral("/runtimes/")+a.hash+QStringLiteral("/installed.json")).value("sha256").toString()==a.hash;
    const QFileInfo info(assetPath(a));
    return info.isFile() && info.size()==a.size && receipt.value("size").toInteger()==info.size()
        && receipt.value("modified").toInteger()==info.lastModified().toMSecsSinceEpoch();
}
bool ModelAssets::ready(const QString& ref)const{
    const auto items=required(ref);if(items.isEmpty())return false;
    for(const auto& item:items)if(!validReceipt(item))return false;
    return true;
}
qint64 ModelAssets::requiredBytes(const QString& ref)const{
    qint64 bytes=0;for(const auto& a:required(ref))if(!validReceipt(a))bytes+=a.size;
    return bytes;
}
void ModelAssets::inspect(const QString& ref){
    if(reply || verifier)return;
    voice=ref;
    if(ready(ref)){setState(State::Ready,tr("已就绪"));return;}
    manifestRetries=0;
    network.clearAccessCache();
    network.clearConnectionCache();
    fetchManifest(false);
}
void ModelAssets::download(const QString& ref){
    if(reply || verifier)return;
    voice=ref;
    if(!QDir().mkpath(root)){fail(tr("无法创建模型目录"));return;}
    if(!downloadLock){downloadLock=std::make_unique<QLockFile>(root+QStringLiteral("/download.lock"));downloadLock->setStaleLockTime(0);}
    if(!downloadLock->tryLock(0)){fail(tr("其他窗口正在下载"));return;}
    manifestRetries=0;
    downloadRetries=0;
    network.clearAccessCache();
    network.clearConnectionCache();
    fetchManifest(true);
}
void ModelAssets::fetchManifest(bool consent){
    if(!QDir().mkpath(root)){fail(tr("无法创建模型目录"));return;}
    setState(State::Checking,tr("正在检查"));
    QNetworkRequest request(manifestUrl);
    prepareAssetRequest(request, 30000);
    reply=network.get(request);manifestRequest=true;
    connect(reply,&QIODevice::readyRead,this,[this]{if(reply && reply->bytesAvailable()>1024*1024){stopReply();fail(tr("模型清单过大"));}});
    connect(reply,&QNetworkReply::finished,this,[this,consent]{
        if(!reply)return;auto* current=reply.data();reply=nullptr;current->deleteLater();manifestRequest=false;
        const auto raw=current->read(1024*1024+1);
        const auto netErr=current->error();
        const int httpCode=current->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(netErr!=QNetworkReply::NoError || httpCode!=200 || !parseManifest(raw)){
            qWarning().noquote()<<"[VoiceAssets] catalog http="<<httpCode<<"network="<<netErr<<current->errorString()<<"bytes="<<raw.size()<<"retry="<<manifestRetries;
            if(isTransientNetworkError(netErr) && manifestRetries<2){
                ++manifestRetries;
                network.clearAccessCache();
                network.clearConnectionCache();
                if(manifestRetries==2 && configuredProxy.type()!=QNetworkProxy::Socks5Proxy
                   && configuredProxy.type()!=QNetworkProxy::HttpProxy
                   && network.proxy().type()!=QNetworkProxy::NoProxy
                   && manifestUrl.host()!=QStringLiteral("127.0.0.1")
                   && manifestUrl.host()!=QStringLiteral("localhost")){
                    network.setProxy(QNetworkProxy::NoProxy);
                }
                QTimer::singleShot(800*manifestRetries,this,[this,consent]{
                    if(currentState==State::Checking && !reply)fetchManifest(consent);
                });
                return;
            }
            // 断网时可继续使用此前验签通过的清单，不接受未签名或损坏的内容。
            if(catalog.isEmpty()){fail(tr("检查失败，请重试"));return;}
        }else{
            manifestRetries=0;
            QSaveFile cache(root+QStringLiteral("/manifest.json"));
            if(!cache.open(QIODevice::WriteOnly) || cache.write(raw)!=raw.size() || !cache.commit()){fail(tr("无法保存模型清单"));return;}
        }
        if(ready(voice)){setState(State::Ready,tr("已就绪"));return;}
        if(!consent){setState(State::Idle,tr("未下载"));return;}
        queue=required(voice);if(queue.isEmpty()){fail(tr("暂无适用模型"));return;}
        totalBytes=0;completedBytes=0;qint64 space=0;
        for(const auto& a:queue){totalBytes+=a.size;if(!validReceipt(a))space+=a.size+(a.runtime?a.unpacked:0);}
        QStorageInfo storage(root);
        if(storage.isValid() && storage.bytesAvailable()>=0 && storage.bytesAvailable()<space+32*1024*1024){fail(tr("可用空间不足"));return;}
        transferClock.start();sessionBytes=0;next();
    });
}
void ModelAssets::next(){
    while(!queue.isEmpty() && validReceipt(queue.first()))completedBytes+=queue.takeFirst().size;
    if(queue.isEmpty()){setState(State::Ready,tr("已就绪"));return;}
    const auto a=queue.first();const auto path=assetPath(a);
    if(!QDir().mkpath(QFileInfo(path).absolutePath())){fail(tr("无法创建下载目录"));return;}
    if(QFileInfo(path).size()==a.size){verify(a,path,false);return;}
    partialFile.setFileName(path+QStringLiteral(".part"));offset=QFileInfo(partialFile).size();
    if(offset>a.size){if(!partialFile.remove()){fail(tr("无法重置下载"));return;}offset=0;}
    if(offset==a.size){verify(a,partialFile.fileName(),true);return;}
    if(!partialFile.open(QIODevice::WriteOnly|QIODevice::Append)){fail(tr("无法写入下载文件"));return;}
    QNetworkRequest request(a.url);
    prepareAssetRequest(request, 30000);
    if(offset)request.setRawHeader("Range","bytes="+QByteArray::number(offset)+'-');
    headersAccepted=false;manifestRequest=false;reply=network.get(request);
    connect(reply,&QIODevice::readyRead,this,&ModelAssets::receive);
    connect(reply,&QNetworkReply::finished,this,&ModelAssets::finished);
    setState(State::Downloading,tr("正在下载"));
    emit progress(completedBytes+offset,totalBytes,0);
}
void ModelAssets::receive(){
    if(!reply || queue.isEmpty())return;
    const auto a=queue.first();
    if(!headersAccepted){
        const int status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(!status)return;
        if(status==200){
            if(offset){partialFile.close();if(!partialFile.open(QIODevice::WriteOnly|QIODevice::Truncate)){fail(tr("无法重新下载"));return;}offset=0;}
        }else if(status==206){
            const QRegularExpression range(QStringLiteral("^bytes (\\d+)-(\\d+)/(\\d+)$"));
            const auto match=range.match(QString::fromLatin1(reply->rawHeader("Content-Range")));
            if(!match.hasMatch() || match.captured(1).toLongLong()!=offset || match.captured(2).toLongLong()!=a.size-1 ||
                match.captured(3).toLongLong()!=a.size){fail(tr("续传响应无效，请重试"));return;}
        }else{fail(tr("下载失败，请重试"));return;}
        const auto length=reply->header(QNetworkRequest::ContentLengthHeader);
        if(length.isValid() && length.toLongLong()!=a.size-offset){fail(tr("下载长度不匹配"));return;}
        headersAccepted=true;
    }
    while(reply && reply->bytesAvailable()){
        const auto bytes=reply->read(256*1024);
        if(partialFile.size()+bytes.size()>a.size || partialFile.write(bytes)!=bytes.size()){fail(tr("下载写入失败"));return;}
        sessionBytes+=bytes.size();
        downloadRetries=0;
    }
    emit progress(completedBytes+partialFile.size(),totalBytes,sessionBytes*1000/std::max<qint64>(1,transferClock.elapsed()));
}
void ModelAssets::finished(){
    if(!reply)return;receive();if(!reply)return;
    const auto error=reply->error();stopReply();partialFile.close();
    if(error!=QNetworkReply::NoError && isTransientNetworkError(error) && downloadRetries<2 && !queue.isEmpty()){
        ++downloadRetries;
        network.clearAccessCache();
        network.clearConnectionCache();
        QTimer::singleShot(1000*downloadRetries,this,[this]{
            if(currentState==State::Downloading && !reply && !queue.isEmpty())next();
        });
        return;
    }
    if(error!=QNetworkReply::NoError || queue.isEmpty() || QFileInfo(partialFile).size()!=queue.first().size){fail(tr("下载中断，可继续"));return;}
    downloadRetries=0;
    verify(queue.first(),partialFile.fileName(),true);
}
void ModelAssets::verify(const Asset& a,const QString& path,bool partial){
    setState(State::Verifying,a.runtime?tr("正在准备组件"):tr("正在校验"));
    auto* worker=QThread::create([this,a,path,partial]{
        QString reason;bool success=digest(path)==a.hash.toLatin1();
        if(!success)reason=tr("校验失败，请重试");
        if(success && a.runtime){
            const auto target=root+QStringLiteral("/runtimes/")+a.hash;
            if(!QFileInfo(runtimeExecutable(root,a.hash)).isExecutable() || readJson(target+QStringLiteral("/installed.json")).value("sha256").toString()!=a.hash){
                const auto staging=target+QStringLiteral(".staging-")+QUuid::createUuid().toString(QUuid::WithoutBraces);
                success=unpackRuntime(path,staging,&reason);
                if(success){
                    success=writeJson(staging+QStringLiteral("/installed.json"),{{"sha256",a.hash}});
                    if(!success)reason=tr("无法保存组件安装记录");
                }
                if(success){
                    if(QFileInfo(target).isSymLink()){success=false;reason=tr("组件目录无效");}
                    else {
                        if(QFileInfo::exists(target))success=QDir(target).removeRecursively();
                        if(success){
                            success=false;
                            // 系统扫描可能短暂占用刚展开的 DLL；在工作线程中等待，不阻塞界面。
                            for(int attempt=0;attempt<30 && !QThread::currentThread()->isInterruptionRequested();++attempt){
                                if(QDir().rename(staging,target)){success=true;break;}
                                QThread::msleep(100);
                            }
                        }
                        if(!success){
                            reason=tr("组件被占用，请重试");
                            qWarning()<<"[VoiceAssets] runtime activation failed"
                                <<"staging="<<QFileInfo::exists(staging)<<"target="<<QFileInfo::exists(target);
                        }
                    }
                }
                if(!success)QDir(staging).removeRecursively();
            }
        }else if(success && partial){
            if(QFile::exists(assetPath(a)))success=QFile::remove(assetPath(a));
            if(success)success=QFile::rename(path,assetPath(a));
        }
        QMetaObject::invokeMethod(this,[this,a,path,success,reason]{
            if(verifier){verifier->wait();verifier->deleteLater();verifier=nullptr;}
            if(!success){QFile::remove(path);fail(reason.isEmpty()?tr("组件准备失败，请重试"):reason);return;}
            QDir().mkpath(root+QStringLiteral("/receipts"));
            const QFileInfo info(assetPath(a));
            if(!writeJson(receiptPath(a),{{"sha256",a.hash},{"size",a.size},{"modified",info.lastModified().toMSecsSinceEpoch()}})){fail(tr("无法保存校验结果"));return;}
            if(a.runtime)QFile::remove(path); // 展开成功后清理运行组件压缩缓存。
            completedBytes+=a.size;queue.removeFirst();next();
        },Qt::QueuedConnection);
    });
    verifier=worker;worker->start();
}
void ModelAssets::stopReply(){
    if(reply){auto* current=reply.data();reply=nullptr;disconnect(current,nullptr,this,nullptr);current->abort();current->deleteLater();}
    partialFile.close();manifestRequest=false;
}
void ModelAssets::pause(){
    if(currentState!=State::Downloading && currentState!=State::Checking)return;
    stopReply();setState(State::Paused,tr("已暂停"));
}
void ModelAssets::fail(const QString& text){qWarning().noquote()<<"[VoiceAssets]"<<text<<"asset="<<(queue.isEmpty()?QString():queue.first().id);stopReply();setState(State::Error,text);}
bool ModelAssets::unpackRuntime(const QString& bundle,const QString& target,QString* error){
    const auto invalid=[&]{if(error)*error=tr("运行组件格式无效");return false;};
    QFile file(bundle);if(!file.open(QIODevice::ReadOnly) || file.read(6)!=QByteArray("QTVR1\n"))return invalid();
    const auto len=file.read(4);if(len.size()!=4)return invalid();
    const auto size=qFromBigEndian<quint32>(len.constData());if(!size || size>2*1024*1024)return invalid();
    const auto header=file.read(size);if(header.size()!=size)return invalid();
    const auto entries=QJsonDocument::fromJson(header).array();if(entries.isEmpty() || entries.size()>12000)return invalid();
    qint64 expanded=0;QSet<QString> names;
    for(const auto& entry:entries){
        const auto o=entry.toObject();const auto name=o.value("path").toString();const auto bytes=o.value("size").toInteger();
        if(!safeName(name) || names.contains(name) || bytes<0 || bytes>MaxFile || (expanded+=bytes)>MaxExpanded)return invalid();
        names.insert(name);
    }
    if(!QDir().mkpath(target))return invalid();
    for(const auto& entry:entries){
        if(QThread::currentThread()->isInterruptionRequested())return invalid();
        const auto o=entry.toObject();const auto compressed=o.value("compressed").toInteger();const auto expected=o.value("size").toInteger();
        if(compressed<4 || compressed>MaxFile)return invalid();
        const auto bytes=file.read(compressed);
        if(bytes.size()!=compressed || qFromBigEndian<quint32>(bytes.constData())!=expected)return invalid();
        const auto data=qUncompress(bytes);if(data.size()!=expected)return invalid();
        const auto name=target+'/'+o.value("path").toString();
        if(!QDir().mkpath(QFileInfo(name).absolutePath()))return invalid();
        QSaveFile output(name);
        if(!output.open(QIODevice::WriteOnly) || output.write(data)!=data.size() || !output.commit())return invalid();
        auto permissions=QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ReadGroup|QFileDevice::ReadOther;
        if(o.value("executable").toBool())permissions|=QFileDevice::ExeOwner|QFileDevice::ExeGroup|QFileDevice::ExeOther;
        if(!QFile::setPermissions(name,permissions))return invalid();
    }
    return file.atEnd() || invalid();
}
}
