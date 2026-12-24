/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/audio/voicechanger/modelassets.h"
#include <QTest>
#include <QStandardPaths>
#include <qscopeguard.h>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QJsonDocument>
#include <QJsonArray>
#include <QtEndian>
#include <QProcess>
#include <QProcessEnvironment>
#include <QJsonObject>
#include <QNetworkProxy>
using VoiceChange::ModelAssets;
class TestModelAssets: public QObject {
    Q_OBJECT
    QUrl endpoint(const QString& name)const{return QUrl(qEnvironmentVariable("QTOX_MODEL_TEST_URL")+'/'+name);}
    bool online()const{return qEnvironmentVariableIsSet("QTOX_MODEL_TEST_URL");}
private slots:
    void initTestCase(){
        const QUrl proxy(qEnvironmentVariable("QTOX_MODEL_TEST_PROXY"));
        if(!proxy.isEmpty())QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy,
            proxy.host(),proxy.port(8080),proxy.userName(),proxy.password()));
    }

    void portableRuntimeRealInference(){
        const auto bundle=qEnvironmentVariable("QTOX_RUNTIME_BUNDLE");
        if(bundle.isEmpty())QSKIP("显式本地运行组件验证未配置");
        QTemporaryDir dir;QString error;
        QVERIFY2(ModelAssets::unpackRuntime(bundle,dir.path(),&error),qPrintable(error));
#ifdef Q_OS_WIN
        const auto executable=dir.filePath("python.exe");
#else
        const auto executable=dir.filePath("bin/python3");
#endif
        const auto worker=qEnvironmentVariable("QTOX_MODEL_WORKER");
        const auto runtimePathConfig=dir.filePath(
#ifdef Q_OS_WIN
            "python313._pth"
#else
            "bin/python3._pth"
#endif
        );
        QFile pathConfig(runtimePathConfig);
        QVERIFY(pathConfig.open(QIODevice::ReadOnly));
        const auto originalPaths=pathConfig.readAll();
        pathConfig.close();
        QVERIFY(pathConfig.open(QIODevice::WriteOnly|QIODevice::Truncate));
#ifdef Q_OS_WIN
        const QByteArray stdlibPaths="python313.zip\nDLLs\n";
#else
        const QByteArray stdlibPaths="../lib/python3.11\n../lib/python3.11/lib-dynload\n";
#endif
        QCOMPARE(pathConfig.write(stdlibPaths),qint64(stdlibPaths.size()));
        pathConfig.close();
        QProcess withoutInferenceModules;
        auto isolatedEnv=QProcessEnvironment::systemEnvironment();
        isolatedEnv.remove("PYTHONHOME");isolatedEnv.remove("PYTHONPATH");
#ifndef Q_OS_WIN
        isolatedEnv.insert("LD_LIBRARY_PATH",dir.filePath("lib"));
#else
        withoutInferenceModules.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=0x08000000;});
#endif
        withoutInferenceModules.setProcessEnvironment(isolatedEnv);
        withoutInferenceModules.start(executable,{"-I","-S","-B","-u",worker});
        QVERIFY(withoutInferenceModules.waitForStarted(10000));
        const QJsonObject invalidRequest{{"modelDirectory",dir.filePath("missing-models")},
            {"referenceAudio",dir.filePath("missing-reference.wav")},{"quantized",true},
            {"probe",true},{"rate",48000},{"pcm",QString()}};
        withoutInferenceModules.write(QJsonDocument(invalidRequest).toJson(QJsonDocument::Compact)+'\n');
        withoutInferenceModules.closeWriteChannel();
        QVERIFY(withoutInferenceModules.waitForFinished(30000));
        QCOMPARE(withoutInferenceModules.exitCode(),1);
        const auto failureLines=withoutInferenceModules.readAllStandardOutput().split('\n',Qt::SkipEmptyParts);
        QVERIFY(!failureLines.isEmpty());
        const auto failure=QJsonDocument::fromJson(failureLines.first()).object();
        QCOMPARE(failure.value("type").toString(),QStringLiteral("error"));
        QVERIFY(failure.value("message").toString().contains(QStringLiteral("模型或参考音频文件不存在")));
        QVERIFY(pathConfig.open(QIODevice::WriteOnly|QIODevice::Truncate));
        QCOMPARE(pathConfig.write(originalPaths),qint64(originalPaths.size()));
        pathConfig.close();

        const auto models=qEnvironmentVariable("QTOX_LOCAL_MODELS");
        QFile input(models+QStringLiteral("/reference/base_zira.wav"));QVERIFY(input.open(QIODevice::ReadOnly));
        const auto wave=input.readAll();const auto start=wave.indexOf("data");QVERIFY(start>=0);
        const auto source=wave.mid(start+8,32000);QCOMPARE(source.size(),32000);
        QByteArray pcm;
        for(qsizetype i=0;i<source.size();i+=2)for(int repeat=0;repeat<3;++repeat)pcm.append(source.constData()+i,2);
        QJsonObject request{{"modelDirectory",models},{"referenceAudio",models+QStringLiteral("/reference/male-1.wav")},
            {"quantized",true},{"rate",48000},{"pcm",QString::fromLatin1(pcm.toBase64())}};
        QProcess process;auto env=QProcessEnvironment::systemEnvironment();
        env.remove("PYTHONHOME");env.remove("PYTHONPATH");
#ifndef Q_OS_WIN
        env.insert("LD_LIBRARY_PATH",dir.filePath("lib"));
#else
        process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=0x08000000;});
#endif
        process.setProcessEnvironment(env);
        process.start(executable,{"-I","-u",qEnvironmentVariable("QTOX_MODEL_WORKER")});
        QVERIFY(process.waitForStarted(10000));
        process.write(QJsonDocument(request).toJson(QJsonDocument::Compact)+'\n');process.closeWriteChannel();
        QVERIFY(process.waitForFinished(300000));
        QVERIFY2(process.exitCode()==0,process.readAllStandardError().constData());
        bool found=false;
        for(const auto& line:process.readAllStandardOutput().split('\n')){
            const auto o=QJsonDocument::fromJson(line).object();
            if(o.value("type").toString()=="done"){
                const auto output=QByteArray::fromBase64(o.value("pcm").toString().toLatin1());
                QCOMPARE(output.size(),pcm.size());QVERIFY(output!=pcm);found=true;
            }
        }
        QVERIFY(found);
    }

    void onlineSelectedVoiceDownload(){
        const auto proof=qEnvironmentVariable("QTOX_VOICE_CATALOG_PROOF");
        const auto models=qEnvironmentVariable("QTOX_LOCAL_MODELS");
        const auto runtimeBundle=qEnvironmentVariable("QTOX_RUNTIME_BUNDLE");
        if(proof.isEmpty() || models.isEmpty())QSKIP("实际线上声线下载验收未配置");
        QFile evidence(proof);QVERIFY(evidence.open(QIODevice::ReadOnly));
        const auto payload=QJsonDocument::fromJson(evidence.readAll()).object().value("payload").toObject();
        QTemporaryDir dataHome;
        const auto oldDataHome=qgetenv("XDG_DATA_HOME");
        const auto restoreHome=qScopeGuard([oldDataHome]{
            if(oldDataHome.isNull())qunsetenv("XDG_DATA_HOME");else qputenv("XDG_DATA_HOME",oldDataHome);
        });
#ifdef Q_OS_LINUX
        qputenv("XDG_DATA_HOME",dataHome.path().toUtf8());
        const QString root=ModelAssets::directory();
        QCOMPARE(root,dataHome.path()+QStringLiteral("/qTox/models/voice-changer/v1"));
#else
        const QString root=dataHome.path();
#endif
        QVERIFY(QDir().mkpath(root));
        const QDir dir(root);
        // 本地已有大文件仅用于隔离验收，仍由真实下载组件逐个重新校验，不从线上重下大模型。
        for(const auto& value:payload.value("assets").toArray()){
            const auto asset=value.toObject();const auto id=asset.value("id").toString();
            if(id=="encoder-q8" || id=="vocoder-q8")
                QVERIFY(QFile::copy(models+'/'+asset.value("name").toString(),dir.filePath(asset.value("name").toString())));
        }
        const auto runtime=payload.value("runtimes").toObject().value(ModelAssets::platform()).toObject();
        QVERIFY(!runtime.isEmpty());
        const auto destination=dir.filePath(runtime.value("name").toString());
        if(!runtimeBundle.isEmpty()){
            QVERIFY(QDir().mkpath(QFileInfo(destination).absolutePath()));QVERIFY(QFile::copy(runtimeBundle,destination));
        }
        ModelAssets assets(nullptr,dir.path());
        assets.download("male-1");
        QTRY_VERIFY_WITH_TIMEOUT(assets.state()==ModelAssets::State::Ready || assets.state()==ModelAssets::State::Error,120000);
        QVERIFY2(assets.ready("male-1"),qPrintable(assets.message()));
        const auto reference=dir.filePath("reference/male-1.wav");
        QVERIFY(QFileInfo(reference).size()>300000);
        QVERIFY(!QFileInfo::exists(dir.filePath("reference/female-1.wav")));
        ModelAssets restarted(nullptr,dir.path());QVERIFY(restarted.ready("male-1"));
#ifdef Q_OS_LINUX
        ModelAssets defaultLocation;QVERIFY(defaultLocation.ready("male-1"));
        VoiceChange::Options options;options.managedModel=true;options.referenceId="male-1";
        const auto resolved=ModelAssets::managedOptions(options);
        QCOMPARE(QString::fromStdString(resolved.modelDirectory),root);
        QCOMPARE(QString::fromStdString(resolved.referenceAudio),reference);
        QVERIFY(QFileInfo(QString::fromStdString(resolved.pythonExecutable)).isExecutable());
#endif
    }
    void onlineCatalogRecognition(){
        if(!qEnvironmentVariableIsSet("QTOX_MODEL_LIVE_CHECK"))QSKIP("线上清单只读验收未配置");
        QTemporaryDir dir;ModelAssets assets(nullptr,dir.path());
        assets.inspect("male-1");
        QTRY_VERIFY_WITH_TIMEOUT(assets.state()==ModelAssets::State::Idle || assets.state()==ModelAssets::State::Error,60000);
        QCOMPARE(assets.state(),ModelAssets::State::Idle);
        QVERIFY2(assets.requiredBytes("male-1")>128485008,qPrintable(assets.message()));
        QVERIFY(!QFileInfo::exists(dir.filePath("wavlm_layer6_q8.onnx")));
    }
    void defaultDoesNotDownload(){
        QTemporaryDir dir;ModelAssets assets(nullptr,dir.path());
        QTest::qWait(20);QCOMPARE(assets.state(),ModelAssets::State::Idle);
        QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());QVERIFY(!assets.ready("male-1"));
    }
    void rejectsTraversalAndIncompleteArchive(){
        QTemporaryDir dir;
        QJsonArray array{QJsonObject{{"path","../outside"},{"size",1},{"compressed",5}}};
        const auto header=QJsonDocument(array).toJson(QJsonDocument::Compact);
        QByteArray bytes("QTVR1\n");char size[4];qToBigEndian<quint32>(header.size(),size);bytes.append(size,4);bytes+=header;
        QFile file(dir.filePath("bad.qvr"));QVERIFY(file.open(QIODevice::WriteOnly));file.write(bytes);file.close();
        QString error;QVERIFY(!ModelAssets::unpackRuntime(file.fileName(),dir.filePath("output"),&error));
        QVERIFY(!QFileInfo::exists(dir.filePath("outside")));QVERIFY(!error.isEmpty());
    }
    void signedDiscoveryNeedsExplicitDownload(){
        if(!online())QSKIP("显式签名测试服务未启动");
        QTemporaryDir dir;ModelAssets assets(nullptr,dir.path(),endpoint("manifest.json"));
        assets.inspect("male-1");QTRY_COMPARE_WITH_TIMEOUT(assets.state(),ModelAssets::State::Idle,15000);
        QVERIFY(assets.requiredBytes("male-1")>0);
        QVERIFY(!QFileInfo::exists(dir.filePath("wavlm_layer6_q8.onnx")));
        assets.download("male-1");QTRY_VERIFY_WITH_TIMEOUT(assets.state()==ModelAssets::State::Ready || assets.state()==ModelAssets::State::Error,30000);
        QVERIFY2(assets.ready("male-1"),qPrintable(assets.message()));
        QVERIFY(!assets.ready("female-1"));QVERIFY(!QFileInfo::exists(dir.filePath("reference/female-1.wav")));
        QVERIFY(!QFileInfo::exists(dir.filePath("runtime/windows.qvr")));
        ModelAssets reopened(nullptr,dir.path(),endpoint("manifest.json"));QVERIFY(reopened.ready("male-1"));
        assets.download("female-1");QTRY_VERIFY_WITH_TIMEOUT(assets.ready("female-1") || assets.state()==ModelAssets::State::Error,15000);
        QVERIFY2(assets.ready("female-1"),qPrintable(assets.message()));
    }

    void concurrentAccountsShareOneDownload(){
        if(!online())QSKIP("显式签名测试服务未启动");
        QTemporaryDir dir;
        ModelAssets first(nullptr,dir.path(),endpoint("manifest.json")),second(nullptr,dir.path(),endpoint("manifest.json"));
        first.download("male-1");second.download("male-1");
        QCOMPARE(second.state(),ModelAssets::State::Error);
        QTRY_VERIFY_WITH_TIMEOUT(first.state()==ModelAssets::State::Ready || first.state()==ModelAssets::State::Error,30000);
        QVERIFY2(first.ready("male-1"),qPrintable(first.message()));
        second.inspect("male-1");
        QTRY_COMPARE_WITH_TIMEOUT(second.state(),ModelAssets::State::Ready,15000);
        QVERIFY(second.ready("male-1"));
    }
    void interruptedDownloadResumes(){
        if(!online())QSKIP("显式签名测试服务未启动");
        QTemporaryDir dir;ModelAssets assets(nullptr,dir.path(),endpoint("manifest.json"));
        bool paused=false;
        connect(&assets,&ModelAssets::progress,this,[&](qint64,qint64,qint64){
            const QFileInfo part(dir.filePath("wavlm_layer6_q8.onnx.part"));
            if(!paused && part.size()>8192 && assets.state()==ModelAssets::State::Downloading){paused=true;assets.pause();}
        });
        assets.download("male-1");QTRY_VERIFY_WITH_TIMEOUT(paused || assets.state()==ModelAssets::State::Error,15000);
        QVERIFY2(paused,qPrintable(assets.message()));QCOMPARE(assets.state(),ModelAssets::State::Paused);
        const auto partial=QFileInfo(dir.filePath("wavlm_layer6_q8.onnx.part")).size();QVERIFY(partial>0);
        assets.download("male-1");QTRY_VERIFY_WITH_TIMEOUT(assets.state()==ModelAssets::State::Ready || assets.state()==ModelAssets::State::Error,30000);
        QVERIFY2(assets.ready("male-1"),qPrintable(assets.message()));
    }
    void corruptDownloadIsNotInstalled(){
        if(!online())QSKIP("显式签名测试服务未启动");
        QTemporaryDir dir;ModelAssets assets(nullptr,dir.path(),endpoint("bad-hash.json"));
        assets.download("male-1");QTRY_COMPARE_WITH_TIMEOUT(assets.state(),ModelAssets::State::Error,15000);
        QVERIFY(!assets.ready("male-1"));QVERIFY(!QFileInfo::exists(dir.filePath("wavlm_layer6_q8.onnx")));
    }
    void unsignedManifestIsRejected(){
        if(!online())QSKIP("显式签名测试服务未启动");
        QTemporaryDir dir;ModelAssets assets(nullptr,dir.path(),endpoint("unsigned.json"));
        assets.download("male-1");QTRY_COMPARE_WITH_TIMEOUT(assets.state(),ModelAssets::State::Error,15000);
        QVERIFY(!assets.ready("male-1"));
    }
};
QTEST_GUILESS_MAIN(TestModelAssets)
#include "modelassets_test.moc"
