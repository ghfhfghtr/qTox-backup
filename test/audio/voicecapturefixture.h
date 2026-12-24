/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "audio/iaudiocontrol.h"
#include "audio/iaudiosource.h"
#include "audio/iaudiosink.h"
class VoiceTestSource : public IAudioSource {
public: explicit operator bool() const override { return true; }
};
class VoiceTestSink : public IAudioSink {
public:
    VoiceTestSink(QByteArray& out,bool& ready): output(out),ready(ready) {}
    ~VoiceTestSink() override { ready=false; }
    void playAudioBuffer(const int16_t* data,int samples,unsigned channels,int) const override {
        output=QByteArray(reinterpret_cast<const char*>(data),samples*channels*sizeof(int16_t));
    }
    void playMono16Sound(const Sound&) override {}
    void startLoop() override {}
    void stopLoop() override {}
    explicit operator bool() const override { return true; }
    QMetaObject::Connection connectTo_finishedPlaying(QObject*,Slot_finishedPlaying) const override { return {}; }
    QMetaObject::Connection connectTo_invalidated(QObject*,Slot_invalidated) const override { return {}; }
private: QByteArray& output;bool& ready;
};
class VoiceTestAudio : public IAudioControl {
public:
    VoiceTestSource* source=nullptr;
    QByteArray lastPlayed;bool ready=false;
    void setOutputVolume(qreal) override {}
    qreal maxOutputVolume() const override { return 1; }
    qreal minOutputVolume() const override { return 0; }
    qreal minInputGain() const override { return -30; }
    qreal maxInputGain() const override { return 30; }
    qreal inputGain() const override { return 0; }
    void setInputGain(qreal) override {}
    qreal minInputThreshold() const override { return 0; }
    qreal maxInputThreshold() const override { return 1; }
    qreal getInputThreshold() const override { return 0; }
    void setInputThreshold(qreal) override {}
    void reinitInput(const QString&) override {}
    bool reinitOutput(const QString&) override { return true; }
    bool isOutputReady() const override { return ready; }
    QStringList outDeviceNames() override { return {}; }
    QStringList inDeviceNames() override { return {}; }
    std::unique_ptr<IAudioSink> makeSink() override {
        ready=true;return std::make_unique<VoiceTestSink>(lastPlayed,ready);
    }
    std::unique_ptr<IAudioSource> makeSource() override {
        auto next=std::make_unique<VoiceTestSource>();source=next.get();return next;
    }
    void frame(const QByteArray& bytes,size_t samples,unsigned rate=48000) {
        emit source->recordingFrameAvailable(bytes,samples,1,rate);
    }
};
