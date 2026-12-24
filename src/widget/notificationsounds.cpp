/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "notificationsounds.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QSettings>
#include <memory>
#include <cstring>
#include <cerrno>
#include <cstdio>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
}

namespace {
QString configPath(const QString& dir) { return QDir(dir).filePath(QStringLiteral("notification-sounds.ini")); }
QString localPath(const QString& dir, NotificationSounds::Event e) {
    return QDir(dir).filePath(QStringLiteral("notification-sounds/") + NotificationSounds::eventKey(e) + QStringLiteral(".pcm"));
}
struct MemoryInput { QByteArray data; qint64 position = 0; };
int readInput(void* opaque, uint8_t* target, int size) {
    auto* input = static_cast<MemoryInput*>(opaque);
    const qint64 remaining = input->data.size() - input->position;
    if (remaining <= 0) return AVERROR_EOF;
    const int amount = int(qMin(qint64(size), remaining));
    memcpy(target, input->data.constData() + input->position, amount);
    input->position += amount;
    return amount;
}
int64_t seekInput(void* opaque, int64_t offset, int whence) {
    auto* input = static_cast<MemoryInput*>(opaque);
    if (whence == AVSEEK_SIZE) return input->data.size();
    whence &= ~AVSEEK_FORCE;
    qint64 pos = whence == SEEK_SET ? offset : whence == SEEK_CUR ? input->position + offset : whence == SEEK_END ? input->data.size() + offset : -1;
    if (pos < 0 || pos > input->data.size()) return AVERROR(EINVAL);
    return input->position = pos;
}
}
bool NotificationSounds::enabled(const QString& dir) {
    QSettings settings(configPath(dir), QSettings::IniFormat);
    return settings.value(QStringLiteral("enabled"), false).toBool();
}
void NotificationSounds::setEnabled(const QString& dir, bool enabled) {
    QDir().mkpath(dir);
    QSettings settings(configPath(dir), QSettings::IniFormat);
    settings.setValue(QStringLiteral("enabled"), enabled);
    settings.sync();
}
QString NotificationSounds::eventKey(Event event) {
    static const char* keys[] = {"send", "receive-active", "receive-inactive", "call-end", "call-outgoing", "call-incoming"};
    return event >= 0 && event < Count ? QString::fromLatin1(keys[event]) : QString();
}
QString NotificationSounds::eventTitle(Event event) {
    static const char* names[] = {"发送消息", "前台收到消息", "后台收到消息", "通话结束", "发起通话", "收到来电"};
    return event >= 0 && event < Count ? QCoreApplication::translate("NotificationSounds", names[event]) : QString();
}
int NotificationSounds::mode(const QString& dir, Event e) {
    QSettings settings(configPath(dir), QSettings::IniFormat);
    return qBound(0, settings.value(eventKey(e), 1).toInt(), 2);
}
void NotificationSounds::setMode(const QString& dir, Event e, int value) {
    QDir().mkpath(dir);
    QSettings settings(configPath(dir), QSettings::IniFormat);
    settings.setValue(eventKey(e), qBound(0, value, 2));
    settings.sync();
}
QString NotificationSounds::selectedPath(const QString& dir, Event e) {
    if (!enabled(dir)) return {};
    const int selected = mode(dir, e);
    if (selected == 1) return QStringLiteral(":/audio/custom-") + eventKey(e) + QStringLiteral(".s16le.pcm");
    if (selected == 2 && hasLocalSound(dir, e)) return localPath(dir, e);
    return {};
}
bool NotificationSounds::hasLocalSound(const QString& dir, Event e) {
    return QFile::exists(localPath(dir, e));
}
bool NotificationSounds::importFile(const QString& dir, Event event, const QString& path, QString* error) {
    auto fail = [error](const QString& text) { if (error) *error = text; return false; };
    QFile inputFile(path);
    if (!inputFile.open(QIODevice::ReadOnly) || inputFile.size() > 20 * 1024 * 1024)
        return fail(QCoreApplication::translate("NotificationSounds", "文件无法读取或大于 20 MB"));
    MemoryInput input{inputFile.readAll(), 0};
    auto* buffer = static_cast<unsigned char*>(av_malloc(32768));
    if (!buffer) return fail(QStringLiteral("内存不足"));
    AVIOContext* io = avio_alloc_context(buffer, 32768, 0, &input, readInput, nullptr, seekInput);
    if (!io) { av_free(buffer); return fail(QStringLiteral("内存不足")); }
    AVFormatContext* format = avformat_alloc_context();
    AVCodecContext* codec = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    SwrContext* resampler = nullptr;
    bool ok = false;
    QByteArray pcm;
    do {
        if (!format) break;
        format->pb = io;
        if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(format, nullptr) < 0) break;
        const int stream = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (stream < 0) break;
        const AVCodec* decoder = avcodec_find_decoder(format->streams[stream]->codecpar->codec_id);
        if (!decoder || !(codec = avcodec_alloc_context3(decoder))) break;
        if (avcodec_parameters_to_context(codec, format->streams[stream]->codecpar) < 0 || avcodec_open2(codec, decoder, nullptr) < 0) break;
        if (codec->sample_rate <= 0 || codec->ch_layout.nb_channels <= 0) break;
        AVChannelLayout mono = AV_CHANNEL_LAYOUT_MONO;
        if (swr_alloc_set_opts2(&resampler, &mono, AV_SAMPLE_FMT_S16, 48000, &codec->ch_layout, codec->sample_fmt, codec->sample_rate, 0, nullptr) < 0 || swr_init(resampler) < 0) break;
        packet = av_packet_alloc(); frame = av_frame_alloc();
        if (!packet || !frame) break;
        bool failed = false;
        auto receive = [&] {
            while (avcodec_receive_frame(codec, frame) >= 0) {
                const int count = swr_get_out_samples(resampler, frame->nb_samples);
                if (count <= 0 || count > 48000 * 30 || pcm.size() + qint64(count) * 2 > 48000 * 2 * 30) { failed = true; break; }
                QByteArray converted(count * 2, Qt::Uninitialized);
                uint8_t* output = reinterpret_cast<uint8_t*>(converted.data());
                const int produced = swr_convert(resampler, &output, count, const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
                if (produced < 0) { failed = true; break; }
                converted.resize(produced * 2); pcm.append(converted); av_frame_unref(frame);
            }
        };
        while (!failed && av_read_frame(format, packet) >= 0) {
            if (packet->stream_index == stream && avcodec_send_packet(codec, packet) >= 0) receive();
            av_packet_unref(packet);
        }
        if (!failed && avcodec_send_packet(codec, nullptr) >= 0) receive();
        while (!failed) {
            const int count = swr_get_out_samples(resampler, 0);
            if (count <= 0) break;
            QByteArray tail(count * 2, Qt::Uninitialized);
            uint8_t* output = reinterpret_cast<uint8_t*>(tail.data());
            const int produced = swr_convert(resampler, &output, count, nullptr, 0);
            if (produced < 0 || pcm.size() + qint64(produced) * 2 > 48000 * 2 * 30) {
                failed = true;
                break;
            }
            if (produced == 0) break;
            tail.resize(produced * 2);
            pcm.append(tail);
        }
        ok = !failed && !pcm.isEmpty();
    } while (false);
    swr_free(&resampler); av_frame_free(&frame); av_packet_free(&packet); avcodec_free_context(&codec);
    if (format) avformat_close_input(&format);
    av_freep(&io->buffer); avio_context_free(&io);
    if (!ok) return fail(QCoreApplication::translate("NotificationSounds", "无法读取声音文件，或声音超过 30 秒"));
    QDir().mkpath(QDir(dir).filePath(QStringLiteral("notification-sounds")));
    QSaveFile output(localPath(dir, event));
    if (!output.open(QIODevice::WriteOnly) || output.write(pcm) != pcm.size() || !output.commit())
        return fail(QCoreApplication::translate("NotificationSounds", "无法保存通知声音"));
    setMode(dir, event, 2);
    return true;
}
