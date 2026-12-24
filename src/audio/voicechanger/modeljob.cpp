/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "modeljob.h"
#include "modelassets.h"
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QDebug>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
namespace VoiceChange {
ModelJob::ModelJob(QObject* parent):QObject(parent),process(new QProcess(this)),timeout(new QTimer(this)) {
    timeout->setSingleShot(true);
#ifdef Q_OS_WIN
    process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){ args->flags |= CREATE_NO_WINDOW; });
#endif
    connect(timeout,&QTimer::timeout,this,[this]{fail(tr("模型处理超时，已取消转换。"));});
    connect(process,&QProcess::readyReadStandardOutput,this,&ModelJob::readOutput);
    connect(process,&QProcess::readyReadStandardError,this,[this]{
        constexpr qsizetype maxErrorOutput=8192;
        errorOutput+=process->readAllStandardError();
        if(errorOutput.size()>maxErrorOutput)
            errorOutput.remove(0,errorOutput.size()-maxErrorOutput);
    });
    connect(process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        qWarning().noquote()<<"[VoiceModel] QProcess error="<<static_cast<int>(error)
                            <<process->errorString();
        if(error==QProcess::FailedToStart)
            fail(tr("模型运行程序启动失败，请检查运行环境。"));
    });
    connect(process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int exitCode,QProcess::ExitStatus exitStatus){
        readOutput();
        if (!done) {
            qWarning()<<"[VoiceModel] process exited with code"<<exitCode
                      <<"status"<<static_cast<int>(exitStatus);
            fail(tr("模型进程异常结束，没有生成可用音频。"));
        }
    });
}
ModelJob::~ModelJob(){cancel();}
QString ModelJob::defaultPython() {
#ifdef Q_OS_WIN
    return QStandardPaths::findExecutable(QStringLiteral("python.exe"));
#else
    return QStandardPaths::findExecutable(QStringLiteral("python3"));
#endif
}
QString ModelJob::validate(const Options& input) {
    const auto o=ModelAssets::managedOptions(input);
    if(o.managedModel && o.pythonExecutable.empty())return tr("请先下载模型");
    const QDir root(QString::fromStdString(o.modelDirectory));
    if (o.modelDirectory.empty() || !root.exists()) return tr("请选择本地模型目录。");
    const QString suffix=o.quantized ? QStringLiteral("_q8.onnx") : QStringLiteral(".onnx");
    for(const auto& stem:{QStringLiteral("wavlm_layer6"),QStringLiteral("hifigan_knnvc")})
        if(!QFileInfo::exists(root.filePath(stem+suffix))) return tr("模型目录缺少 %1。").arg(stem+suffix);
    if(!QFileInfo(QString::fromStdString(o.referenceAudio)).isFile()) return tr("请选择参考声线 WAV 音频。");
    const auto python=o.pythonExecutable.empty() ? defaultPython() : QString::fromStdString(o.pythonExecutable);
    if(!QFileInfo(python).isExecutable()) return tr("本地推理运行环境不可用，请选择已安装 ONNX Runtime 的 Python。");
    return {};
}
void ModelJob::start(const Options& input,const QByteArray& pcm,unsigned rate,bool probe) {
    output.clear();
    errorOutput.clear();
    done=false;
    const auto options=ModelAssets::managedOptions(input);
    const auto error=validate(options);
    if(!error.isEmpty()) { QTimer::singleShot(0,this,[this,error]{fail(error);});return; }
    if(!probe && (rate!=48000 || pcm.isEmpty() || pcm.size()%2 || pcm.size()>48000*180*2)) {
        QTimer::singleShot(0,this,[this]{fail(tr("录音数据格式无效，已阻止转换。"));});return;
    }
    QFile resource(QStringLiteral(":/voice/model_worker.py"));
    if(!resource.open(QIODevice::ReadOnly)){fail(tr("缺少模型处理组件。"));return;}
    const auto script=resource.readAll();
    const auto folder=QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+QStringLiteral("/voice-runtime");
    if(!QDir().mkpath(folder)){fail(tr("无法创建本地模型运行目录。"));return;}
    const auto target=folder+QStringLiteral("/model_worker.py");
    QSaveFile file(target);
    if(!file.open(QIODevice::WriteOnly) || file.write(script)!=script.size() || !file.commit()){
        fail(tr("无法准备模型处理组件。"));return;
    }
    QJsonObject request{{"modelDirectory",QString::fromStdString(options.modelDirectory)},
        {"referenceAudio",QString::fromStdString(options.referenceAudio)},
        {"quantized",options.quantized},{"probe",probe},{"rate",static_cast<int>(rate)},
        {"pcm",QString::fromLatin1(pcm.toBase64())}};
    auto env=QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("HF_HUB_OFFLINE"),QStringLiteral("1"));
    env.insert(QStringLiteral("OMP_NUM_THREADS"),QStringLiteral("2"));
    env.insert(QStringLiteral("OPENBLAS_NUM_THREADS"),QStringLiteral("2"));
#ifndef Q_OS_WIN
    if(options.managedModel){
        const auto runtime=QFileInfo(QString::fromStdString(options.pythonExecutable)).absoluteDir();
        env.insert(QStringLiteral("LD_LIBRARY_PATH"),runtime.absoluteFilePath(QStringLiteral("../lib")));
    }
#endif
    process->setProcessEnvironment(env);
    const auto payload=QJsonDocument(request).toJson(QJsonDocument::Compact)+'\n';
    connect(process,&QProcess::started,this,[this,payload]{
        process->write(payload);process->closeWriteChannel();
    });
    emit progress(tr("正在启动本地模型"));
    process->start(options.pythonExecutable.empty() ? defaultPython() : QString::fromStdString(options.pythonExecutable),
        {QStringLiteral("-I"),QStringLiteral("-B"),QStringLiteral("-u"),target},QIODevice::ReadWrite);
    timeout->start(300000);
}
void ModelJob::readOutput(){
    output+=process->readAllStandardOutput();
    if(output.size()>64*1024*1024){fail(tr("模型输出超过安全限制。"));return;}
    for(auto pos=output.indexOf('\n');pos>=0;pos=output.indexOf('\n')){
        const auto line=output.left(pos);output.remove(0,pos+1);
        QJsonParseError error;
        const auto document=QJsonDocument::fromJson(line,&error);
        if(error.error!=QJsonParseError::NoError || !document.isObject()){
            fail(tr("模型返回了无效数据。"));return;
        }
        if(done)continue;
        const auto event=document.object();const auto type=event.value("type").toString();
        if(type==QStringLiteral("progress")) emit progress(event.value("stage").toString());
        else if(type==QStringLiteral("error")){fail(tr("模型转换失败：%1").arg(event.value("message").toString()));return;}
        else if(type==QStringLiteral("ready")){
            done=true;timeout->stop();emit checked();
        }else if(type==QStringLiteral("done")){
            const auto pcm=QByteArray::fromBase64(event.value("pcm").toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
            if(event.value("rate").toInt()!=48000 || pcm.isEmpty() || pcm.size()%2 || pcm.size()>48000*180*2){
                fail(tr("模型返回的音频无效，未使用原声。"));return;
            }
            done=true;timeout->stop();emit completed(pcm,48000);
        }else {fail(tr("模型返回了未知事件。"));return;}
    }
}
void ModelJob::fail(const QString& reason){
    if(done)return;
    done=true;timeout->stop();
    qWarning().noquote()<<"[VoiceModel]"<<reason;
    if(!errorOutput.trimmed().isEmpty())
        qWarning().noquote()<<"[VoiceModel] child stderr:"<<QString::fromLocal8Bit(errorOutput).trimmed();
    if(process->state()!=QProcess::NotRunning) process->kill();
    emit failed(reason);
}
void ModelJob::cancel(){
    done=true;timeout->stop();
    disconnect(process,nullptr,this,nullptr);
    if(process->state()!=QProcess::NotRunning){process->kill();process->waitForFinished(1000);}
    output.fill(0);output.clear();
}
}
