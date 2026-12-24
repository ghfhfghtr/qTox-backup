/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/voicerecorder.h"
#include "audio/iaudiocontrol.h"
#include "audio/iaudiosource.h"
#include "audio/iaudiosink.h"
#include <QTest>
#include <QTemporaryDir>
#include <QDir>
#include <QSignalSpy>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstring>
#include <cmath>
#include "test/audio/voicecapturefixture.h"
using TestAudio=VoiceTestAudio;
class TestVoiceRecorder:public QObject {
    Q_OBJECT
private slots:

    void modelFailureNeverWritesRawAudio() {
        QTemporaryDir dir;TestAudio audio;VoiceRecorder recorder(dir.path());
        VoiceChange::Options o;o.enabled=true;o.useModel=true;o.modelDirectory=dir.filePath("missing").toStdString();
        recorder.setVoiceOptions(o);QSignalSpy failed(&recorder,&VoiceRecorder::failed);
        QSignalSpy finished(&recorder,&VoiceRecorder::finished);
        QVERIFY(recorder.start(audio));audio.frame(QByteArray(1920,3),960);QCoreApplication::processEvents();
        QVERIFY(recorder.stop().isEmpty());QTRY_COMPARE(failed.count(),1);
        QCOMPARE(finished.count(),0);QVERIFY(recorder.takePcm().isEmpty());
        QVERIFY(!recorder.isProcessing());QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
    }
    void localModelThroughRecorder() {
        const auto config=qEnvironmentVariable("QTOX_VOICE_MODEL_TEST");
        if(config.isEmpty())QSKIP("本地模型集成验证需要显式提供路径");
        QFile file(config);QVERIFY(file.open(QIODevice::ReadOnly));
        const auto json=QJsonDocument::fromJson(file.readAll()).object();
        VoiceChange::Options o;o.enabled=true;o.useModel=true;
        o.modelDirectory=json.value("modelDirectory").toString().toStdString();
        o.referenceAudio=json.value("referenceAudio").toString().toStdString();
        o.pythonExecutable=json.value("pythonExecutable").toString().toStdString();
        QFile source(json.value("sourceWav").toString());QVERIFY(source.open(QIODevice::ReadOnly));
        const auto wave=source.readAll();const auto data=wave.indexOf("data");QVERIFY(data>=0);
        const auto pcm16=wave.mid(data+8,16000*4*2);QVERIFY(pcm16.size()>=16000*2);
        QByteArray pcm;pcm.reserve(pcm16.size()*3);
        for(qsizetype i=0;i+1<pcm16.size();i+=2)for(int n=0;n<3;++n)pcm.append(pcm16.constData()+i,2);
        QTemporaryDir dir;TestAudio audio;VoiceRecorder recorder(dir.path());recorder.setVoiceOptions(o);
        QSignalSpy failed(&recorder,&VoiceRecorder::failed),finished(&recorder,&VoiceRecorder::finished);
        QVERIFY(recorder.start(audio));
        for(qsizetype i=0;i<pcm.size();i+=1920){const auto block=pcm.mid(i,1920);audio.frame(block,block.size()/2);QCoreApplication::processEvents();}
        QVERIFY(recorder.stop().isEmpty());QVERIFY(recorder.isProcessing());
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty() || !failed.isEmpty(),300000);
        QVERIFY2(failed.isEmpty(),failed.isEmpty()?"":qPrintable(failed.first().first().toString()));
        QCOMPARE(finished.count(),1);QVERIFY(!recorder.isProcessing());
        const auto path=finished.first().first().toString();QVERIFY(QFileInfo(path).size()>100);
        int rate=0,channels=0;const auto converted=VoiceRecorder::decodeOggOpus(path,rate,channels);
        QCOMPARE(rate,48000);QCOMPARE(channels,1);QVERIFY(converted.size()>pcm.size()-2000);
        QVERIFY(converted!=pcm);
    }
    void queuedOwnershipAndMemoryPreview(){
        QTemporaryDir dir;TestAudio audio;VoiceRecorder recorder(dir.path());
        QVERIFY(recorder.start(audio));QByteArray bytes(1920,0);
        std::vector<int16_t> values(960,1234);std::memcpy(bytes.data(),values.data(),bytes.size());
        audio.frame(bytes,960);bytes.fill(0);QCoreApplication::processEvents();
        recorder.stop(false);auto out=recorder.takePcm();
        QCOMPARE(out.size(),qsizetype(1920));QVERIFY(std::memcmp(out.data(),values.data(),1920)==0);
        QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
    }
    void cancelledFramesCannotEnterNextRecording(){
        QTemporaryDir dir;TestAudio audio;VoiceRecorder recorder(dir.path());
        QVERIFY(recorder.start(audio));audio.frame(QByteArray(1920,5),960);recorder.cancel();
        QVERIFY(recorder.start(audio));QCoreApplication::processEvents();recorder.stop(false);
        QVERIFY(recorder.takePcm().isEmpty());QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
    }
    void invalidInputFailsClosed(){
        QTemporaryDir dir;TestAudio audio;VoiceRecorder recorder(dir.path());
        VoiceChange::Options o;o.enabled=true;recorder.setVoiceOptions(o);
        QSignalSpy failed(&recorder,&VoiceRecorder::failed);
        QVERIFY(recorder.start(audio));audio.frame(QByteArray(1920,0),960,44100);QCoreApplication::processEvents();
        QCOMPARE(failed.count(),1);QVERIFY(!recorder.isRecording());QVERIFY(recorder.stop().isEmpty());
        QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
    }
    void processedRecordingUsesOpus(){
        QTemporaryDir dir;TestAudio audio;VoiceRecorder recorder(dir.path());
        auto options=VoiceChange::Options::forPreset(VoiceChange::Mode::Quality,VoiceChange::Preset::High);
        options.enabled=true;recorder.setVoiceOptions(options);QVERIFY(recorder.start(audio));
        for(int block=0;block<50;++block){
            std::vector<int16_t> pcm(960);
            for(int j=0;j<960;++j)pcm[j]=int16_t(7000*std::sin(2*3.141592653589793*200*(block*960+j)/48000));
            audio.frame(QByteArray(reinterpret_cast<const char*>(pcm.data()),1920),960);
            QCoreApplication::processEvents();
        }
        const auto file=recorder.stop();QVERIFY(!file.isEmpty());
        int rate=0,channels=0;auto pcm=VoiceRecorder::decodeOggOpus(file,rate,channels);
        QCOMPARE(rate,48000);QCOMPARE(channels,1);QVERIFY(pcm.size()>90000);
        std::vector<int16_t> output(pcm.size()/2);std::memcpy(output.data(),pcm.constData(),pcm.size());
        int count=0;for(size_t i=4801;i<output.size()-4800;++i)if(output[i-1]<=0 && output[i]>0)++count;
        const double hz=count*48000.0/(output.size()-9600);QVERIFY2(hz>240,qPrintable(QString::number(hz)));
    }
};
QTEST_GUILESS_MAIN(TestVoiceRecorder)
#include "voicerecorder_test.moc"
