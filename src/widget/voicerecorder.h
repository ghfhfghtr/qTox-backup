/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>

#include <memory>
#include "src/audio/voicechanger/voicechanger.h"

class IAudioControl;
class IAudioSource;
class QTimer;
namespace VoiceChange { class ModelJob; }

class VoiceRecorder : public QObject
{
    Q_OBJECT
public:
    explicit VoiceRecorder(const QString& saveDir = QString());
    ~VoiceRecorder() override;

    void setSaveDir(const QString& dir) { m_saveDir = dir; }
    bool start(IAudioControl& audio);
    QString stop(bool saveFile = true);
    void cancel();
    void setVoiceOptions(VoiceChange::Options options) { if (!m_recording && !m_processing) m_options = options.normalized(); }
    QByteArray takePcm() { auto pcm = std::move(m_pcmData); m_pcmData = {}; return pcm; }
    unsigned sampleRate() const { return m_sampleRate; }

    static QByteArray decodeOggOpus(const QString& path, int& outSampleRate, int& outChannels);

    bool isRecording() const { return m_recording; }
    bool isProcessing() const { return m_processing; }
    quint64 sessionId() const { return m_session; }

signals:
    void finished(const QString& filePath);
    void failed(const QString& reason = QString());
    void pcmReady();
    void processingProgress(const QString& stage);

private slots:
    void onFrameAvailable(const QByteArray& pcm, size_t sample_count, uint8_t channels,
                          uint32_t sampling_rate);
    void onTimeout();

private:
    QString savePcm();
    void beginModelConversion(bool saveFile);
    VoiceChange::ModelJob* m_modelJob = nullptr;
    bool m_processing = false;
    bool writeOggOpus(const QString& path, const int16_t* pcm, size_t totalSamples,
                      uint8_t channels, uint32_t sampleRate);

    void appendProcessed(const std::vector<int16_t>& samples);
    VoiceChange::Options m_options;
    std::unique_ptr<VoiceChange::Processor> m_processor;
    quint64 m_session = 0;
    size_t m_skip = 0, m_inputSamples = 0;
    std::unique_ptr<IAudioSource> m_source;
    QByteArray m_pcmData;
    uint8_t m_channels = 0;
    uint32_t m_sampleRate = 0;
    bool m_recording = false;

    /* 【录音诊断】音频回调次数：停止时统一输出。
     * 用于判断崩溃瞬间音频源是否仍在跨线程推送数据。 */
    quint64 m_frameCallbackCount = 0;
    QString m_saveDir;
    QTimer* m_noFrameTimer = nullptr;
};
