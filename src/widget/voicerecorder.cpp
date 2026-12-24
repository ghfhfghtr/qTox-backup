/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "voicerecorder.h"
#include "src/audio/voicechanger/modeljob.h"

#include "audio/iaudiocontrol.h"
#include "audio/iaudiosource.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include <ogg/ogg.h>
#include <opus/opus.h>

namespace {

// Opus 48kHz 下 20ms 帧的采样数
constexpr int FRAME_SIZE = 960;
constexpr int PRE_SKIP = 312;  // Opus 编码器前跳采样数

bool writeOggPage(QFile& file, ogg_stream_state& os)
{
    ogg_page page;
    while (ogg_stream_flush(&os, &page)) {
        if (file.write(reinterpret_cast<const char*>(page.header), page.header_len) < 0) {
            return false;
        }
        if (file.write(reinterpret_cast<const char*>(page.body), page.body_len) < 0) {
            return false;
        }
    }
    return true;
}

} // namespace

VoiceRecorder::VoiceRecorder(const QString& saveDir)
    : m_saveDir(saveDir)
{
}

VoiceRecorder::~VoiceRecorder()
{
    cancel();
}

/* 【录音诊断】统一前缀，便于一次筛出全部录音相关日志 */
static QString voiceTag(const char* stage)
{
    return QStringLiteral("[VoiceRec][%1]").arg(QString::fromLatin1(stage));
}

bool VoiceRecorder::start(IAudioControl& audio)
{
    if (m_recording || m_processing) {
        qWarning() << "VoiceRecorder: already recording";
        return false;
    }

    m_pcmData.clear();
    m_processor.reset(); m_skip = 0; m_inputSamples = 0;
    m_frameCallbackCount = 0;
    const auto session = ++m_session;
    m_channels = 0;
    m_sampleRate = 0;
    qInfo().noquote() << voiceTag("开始录音")
                     << "线程Id=" << QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()))
                     << "保存目录=" << m_saveDir;
    m_recording = true;

    m_source = audio.makeSource();
    if (!m_source || !static_cast<bool>(*m_source)) {
        qWarning() << "VoiceRecorder: failed to create audio source";
        m_recording = false;
        return false;
    }

    // 绕过 VAD 门控：即使麦克风静音也继续接收音频帧
    m_source->setBypassVad(true);

    // OpenAL 在发射信号前复制字节，队列中不保留已被复用的麦克风指针。
    connect(m_source.get(), &IAudioSource::recordingFrameAvailable, this,
            [this, session](QByteArray pcm, size_t samples, uint8_t channels, uint32_t rate) {
                if (m_recording && session == m_session) onFrameAvailable(pcm, samples, channels, rate);
            }, Qt::QueuedConnection);
    connect(m_source.get(), &IAudioSource::invalidated, this, [this, session] {
        if (m_recording && session == m_session) { cancel(); emit failed(); }
    }, Qt::QueuedConnection);

    if (!m_noFrameTimer) {
        m_noFrameTimer = new QTimer(this);
        m_noFrameTimer->setSingleShot(true);
        connect(m_noFrameTimer, &QTimer::timeout, this, &VoiceRecorder::onTimeout);
    }
    m_noFrameTimer->start(3000);

    return true;
}

QString VoiceRecorder::stop(bool saveFile)
{
    if (!m_recording) {
        return {};
    }

    qInfo().noquote() << voiceTag("停止-进入")
                     << "已收回调次数=" << m_frameCallbackCount
                     << "已收字节=" << m_pcmData.size()
                     << "声道=" << m_channels << "采样率=" << m_sampleRate;
    m_recording = false;

    if (m_noFrameTimer) {
        m_noFrameTimer->stop();
    }

    if (m_source) {
        qInfo().noquote() << voiceTag("停止-断开音频源") << static_cast<void*>(m_source.get());
        disconnect(m_source.get(), nullptr, this, nullptr);
        m_source.reset();
        qInfo().noquote() << voiceTag("停止-音频源已释放");
    }

    if (m_pcmData.isEmpty() || m_channels == 0 || m_sampleRate == 0) {
        qWarning() << "VoiceRecorder: no audio data";
        emit failed(tr("没有录到有效声音，请重新录制。"));
        return {};
    }

    if (m_options.enabled && m_options.useModel) {
        beginModelConversion(saveFile);
        return {};
    }
    if (m_processor) {
        appendProcessed(m_processor->finish());
        m_processor.reset();
    }
    if (m_options.mode == VoiceChange::Mode::Quality)
        m_pcmData.truncate(static_cast<qsizetype>(m_inputSamples * sizeof(int16_t)));
    if (!saveFile) { emit pcmReady(); return {}; }
    return savePcm();
}

QString VoiceRecorder::savePcm()
{
    // 保存目录
    QString dir = m_saveDir;
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/voice";
    }
    QDir().mkpath(dir);
    const QString fileName = QString("voice_%1.opus")
                                 .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz") + "_" + QUuid::createUuid().toString(QUuid::WithoutBraces));
    const QString filePath = dir + "/" + fileName;

    const int16_t* pcm = reinterpret_cast<const int16_t*>(m_pcmData.constData());
    size_t totalSamples = m_pcmData.size() / sizeof(int16_t);

    qInfo().noquote() << voiceTag("停止-准备写文件") << filePath << "总采样=" << totalSamples;
    if (!writeOggOpus(filePath, pcm, totalSamples, m_channels, m_sampleRate)) {
        QFile::remove(filePath);
        qWarning() << "VoiceRecorder: failed to write Ogg Opus file";
        emit failed(tr("录音保存失败，没有生成待发送文件。"));
        return {};
    }

    qInfo().noquote() << voiceTag("停止-已保存") << filePath;
    emit finished(filePath);
    return filePath;
}

void VoiceRecorder::appendProcessed(const std::vector<int16_t>& samples)
{
    const auto skip = std::min(m_skip, samples.size());
    m_skip -= skip;
    if (samples.size() > skip)
        m_pcmData.append(reinterpret_cast<const char*>(samples.data()+skip),
                         (samples.size()-skip)*sizeof(int16_t));
}

void VoiceRecorder::onFrameAvailable(const QByteArray& bytes, size_t count,
                                     uint8_t channels, uint32_t rate)
{
    if (!m_recording) return;
    // 当前 Ogg/Opus 编码链固定使用 48kHz；异常输入不得回退发送未处理原声。
    if (rate != 48000 || (channels != 1 && channels != 2) || !count || count > 48000
        || bytes.size() != static_cast<qsizetype>(count*channels*sizeof(int16_t))
        || (m_sampleRate && (m_sampleRate != rate))) {
        qWarning() << "[VoiceRec] 无效音频格式，已取消录音";
        cancel(); emit failed(); return;
    }
    ++m_frameCallbackCount;
    m_channels = 1; m_sampleRate = rate;
    if (m_inputSamples + count > rate*180u) {
        qWarning() << "[VoiceRec] 达到三分钟录音上限，已取消以限制内存";
        cancel(); emit failed(); return;
    }
    std::vector<int16_t> input(count*channels);
    std::memcpy(input.data(), bytes.constData(), bytes.size());
    std::vector<int16_t> mono(count);
    for (size_t i=0; i<count; ++i)
        mono[i] = channels == 1 ? input[i]
            : static_cast<int16_t>((int32_t(input[i*2])+input[i*2+1])/2);
    if (!m_inputSamples && m_options.enabled && !m_options.useModel) {
        m_processor = std::make_unique<VoiceChange::Processor>(m_options, rate);
        m_skip = m_processor->latency();
        qInfo() << "[VoiceRec] 变声参数快照" << int(m_options.mode) << int(m_options.preset);
    }
    m_inputSamples += count;
    if (m_processor) appendProcessed(m_processor->process(mono.data(), mono.size()));
    else appendProcessed(mono);
    if (m_noFrameTimer) m_noFrameTimer->stop();
}

void VoiceRecorder::cancel()
{
    m_recording = false;
    m_processing = false;
    ++m_session;
    if (m_modelJob) {
        auto* job=m_modelJob; m_modelJob=nullptr;
        disconnect(job,nullptr,this,nullptr);job->cancel();job->deleteLater();
    }
    if (m_noFrameTimer) m_noFrameTimer->stop();
    if (m_source) { disconnect(m_source.get(), nullptr, this, nullptr); m_source.reset(); }
    m_processor.reset();
    m_pcmData.fill(0); m_pcmData.clear(); m_pcmData.squeeze();
    m_skip = 0; m_inputSamples = 0;
}

void VoiceRecorder::onTimeout()
{
    if (!m_recording) {
        return;
    }

    qWarning() << "VoiceRecorder: no audio frames received, microphone may be unavailable";
    cancel();

    emit failed();
}

QByteArray VoiceRecorder::decodeOggOpus(const QString& path, int& outSampleRate, int& outChannels)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "VoiceRecorder::decodeOggOpus: cannot open file" << path;
        return {};
    }
    const QByteArray fileData = file.readAll();
    if (fileData.isEmpty()) {
        return {};
    }

    ogg_sync_state syncState;
    ogg_sync_init(&syncState);

    ogg_stream_state streamState;
    bool streamInit = false;

    OpusDecoder* dec = nullptr;
    QByteArray pcmOut;
    int sampleRate = 48000;
    int channels = 1;

    constexpr size_t BUF_SIZE = 4096;
    bool headersRead = false;
    bool done = false;

    size_t dataPos = 0;
    while (!done && dataPos < static_cast<size_t>(fileData.size())) {
        // Feed data to sync layer
        const size_t chunkSize = std::min(BUF_SIZE, static_cast<size_t>(fileData.size() - dataPos));
        char* buf = ogg_sync_buffer(&syncState, chunkSize);
        if (!buf) break;
        std::memcpy(buf, fileData.constData() + dataPos, chunkSize);
        ogg_sync_wrote(&syncState, chunkSize);
        dataPos += chunkSize;

        // Get pages
        ogg_page page;
        while (ogg_sync_pageout(&syncState, &page) == 1) {
            if (!streamInit) {
                ogg_stream_init(&streamState, ogg_page_serialno(&page));
                streamInit = true;
            }

            ogg_stream_pagein(&streamState, &page);

            ogg_packet pkt;
            while (ogg_stream_packetout(&streamState, &pkt) == 1) {
                if (!headersRead) {
                    // OpusHead
                    if (pkt.bytes >= 19 && std::memcmp(pkt.packet, "OpusHead", 8) == 0) {
                        channels = pkt.packet[9];
                        int opusErr = 0;
                        dec = opus_decoder_create(sampleRate, channels, &opusErr);
                        if (!dec) {
                            qWarning() << "VoiceRecorder: opus_decoder_create failed:" << opusErr;
                            done = true;
                            break;
                        }
                    }
                    // OpusTags - skip
                    if (pkt.bytes >= 8 && std::memcmp(pkt.packet, "OpusTags", 8) == 0) {
                        headersRead = true;
                    }
                    continue;
                }

                // Audio data packet
                if (!dec) continue;

                const int frameSamples = 960; // 20ms @ 48kHz
                std::vector<int16_t> pcmFrame(frameSamples * channels);
                int decodedSamples = opus_decode(dec, pkt.packet, pkt.bytes,
                                                  pcmFrame.data(), frameSamples, 0);
                if (decodedSamples > 0) {
                    pcmOut.append(reinterpret_cast<const char*>(pcmFrame.data()),
                                  decodedSamples * channels * sizeof(int16_t));
                }
            }
        }
    }

    ogg_sync_clear(&syncState);
    if (streamInit) {
        ogg_stream_clear(&streamState);
    }
    if (dec) {
        opus_decoder_destroy(dec);
    }

    outSampleRate = sampleRate;
    outChannels = channels;
    return pcmOut;
}

bool VoiceRecorder::writeOggOpus(const QString& path, const int16_t* pcm,
                                 size_t totalSamples, uint8_t channels, uint32_t sampleRate)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }

    // 创建 Opus 编码器（单声道、48kHz、面向语音）
    int opusErr = 0;
    OpusEncoder* enc = opus_encoder_create(sampleRate, 1, OPUS_APPLICATION_VOIP, &opusErr);
    if (!enc) {
        qWarning() << "VoiceRecorder: opus_encoder_create failed:" << opusErr;
        return false;
    }


    // 编码用帧数
    const int frameSize = FRAME_SIZE; // 960 samples = 20ms @ 48kHz
    const size_t totalFrames = (totalSamples + frameSize - 1) / frameSize;

    // 准备好 PCM（如果立体声已完成下混，否则对多声道平均）
    std::vector<int16_t> monoPcm;
    if (channels == 1) {
        monoPcm.assign(pcm, pcm + totalSamples);
    } else {
        // 已经是单声道数据（onFrameAvailable 已做下混）
        monoPcm.assign(pcm, pcm + totalSamples);
    }

    // 初始化 Ogg 流
    ogg_stream_state oggStream;
    ogg_stream_init(&oggStream, 0x12345678);

    // ---- OpusHead 包 ----
    uint8_t head[19];
    std::memcpy(head, "OpusHead", 8);
    head[8] = 1;                     // 版本
    head[9] = 1;                     // 声道数（单声道）
    head[10] = PRE_SKIP & 0xFF;      // pre_skip 低字节
    head[11] = (PRE_SKIP >> 8) & 0xFF; // pre_skip 高字节
    std::memcpy(head + 12, "\x80\xBB\x00\x00", 4); // 48kHz LE
    std::memcpy(head + 16, "\x00\x00", 2);          // output_gain = 0
    head[18] = 0;                    // channel mapping family = 0

    ogg_packet opusHeadPkt;
    opusHeadPkt.packet = head;
    opusHeadPkt.bytes = 19;
    opusHeadPkt.b_o_s = 1;
    opusHeadPkt.e_o_s = 0;
    opusHeadPkt.granulepos = 0;
    opusHeadPkt.packetno = 0;
    ogg_stream_packetin(&oggStream, &opusHeadPkt);

    // ---- OpusTags 包 ----
    uint8_t tags[8 + 4 + 0 + 4 + 0]; // OpusTags + vendor_length(0) + comment_list_length(0)
    std::memcpy(tags, "OpusTags", 8);
    std::memset(tags + 8, 0, 8);      // 空标签
    ogg_packet opusTagsPkt;
    opusTagsPkt.packet = tags;
    opusTagsPkt.bytes = sizeof(tags);
    opusTagsPkt.b_o_s = 0;
    opusTagsPkt.e_o_s = 0;
    opusTagsPkt.granulepos = 0;
    opusTagsPkt.packetno = 1;
    ogg_stream_packetin(&oggStream, &opusTagsPkt);

    // 写入头页
    if (!writeOggPage(file, oggStream)) {
        opus_encoder_destroy(enc);
        return false;
    }

    // ---- 音频数据页 ----
    std::vector<uint8_t> opusBuf(4000); // Opus 帧最大约 4KB
    ogg_int64_t granulePos = PRE_SKIP;

    for (size_t f = 0; f < totalFrames; ++f) {
        const size_t offset = f * frameSize;
        const int samplesInFrame = std::min(frameSize,
                                            static_cast<int>(monoPcm.size() - offset));
        if (samplesInFrame <= 0) {
            break;
        }

        // 最后一帧不足 960 时补零
        std::vector<int16_t> frameBuf(frameSize, 0);
        std::memcpy(frameBuf.data(), monoPcm.data() + offset,
                    samplesInFrame * sizeof(int16_t));

        // Opus 编码
        const int encodedLen = opus_encode(enc, frameBuf.data(), frameSize,
                                           opusBuf.data(), opusBuf.size());
        if (encodedLen <= 0) {
            qWarning() << "VoiceRecorder: opus_encode failed:" << encodedLen;
            continue;
        }

        granulePos += frameSize;

        // 构建 Ogg 包
        ogg_packet pkt;
        pkt.packet = opusBuf.data();
        pkt.bytes = encodedLen;
        pkt.b_o_s = 0;
        pkt.e_o_s = (f == totalFrames - 1) ? 1 : 0;
        pkt.granulepos = granulePos;
        pkt.packetno = 2 + f;

        ogg_stream_packetin(&oggStream, &pkt);

        // 每 10 帧刷新一次页面
        if (f % 10 == 0 || f == totalFrames - 1) {
            if (!writeOggPage(file, oggStream)) {
                opus_encoder_destroy(enc);
                return false;
            }
        }
    }

    // 清空残留页
    ogg_page page;
    while (ogg_stream_flush(&oggStream, &page)) {
        if (file.write(reinterpret_cast<const char*>(page.header), page.header_len) < 0) {
            opus_encoder_destroy(enc);
            return false;
        }
        if (file.write(reinterpret_cast<const char*>(page.body), page.body_len) < 0) {
            opus_encoder_destroy(enc);
            return false;
        }
    }

    ogg_stream_clear(&oggStream);
    opus_encoder_destroy(enc);
    return true;
}

void VoiceRecorder::beginModelConversion(bool saveFile)
{
    const auto session=m_session;
    m_processing=true;
    auto* job=new VoiceChange::ModelJob(this);
    m_modelJob=job;
    connect(job,&VoiceChange::ModelJob::progress,this,&VoiceRecorder::processingProgress);
    connect(job,&VoiceChange::ModelJob::completed,this,[this,job,session,saveFile](const QByteArray& pcm,unsigned rate){
        if (session!=m_session || !m_processing) return;
        m_modelJob=nullptr;job->deleteLater();m_processing=false;
        m_pcmData=pcm;m_sampleRate=rate;m_channels=1;
        if (saveFile) savePcm(); else emit pcmReady();
    });
    connect(job,&VoiceChange::ModelJob::failed,this,[this,job,session](const QString& reason){
        if (session!=m_session) return;
        m_modelJob=nullptr;job->deleteLater();m_processing=false;
        m_pcmData.fill(0);m_pcmData.clear();m_pcmData.squeeze();
        emit failed(reason);
    });
    job->start(m_options,m_pcmData,m_sampleRate);
    m_pcmData.fill(0);m_pcmData.clear();m_pcmData.squeeze();
}
