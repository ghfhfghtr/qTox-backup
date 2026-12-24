/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QObject>
#include <QByteArray>
#include <atomic>

/**
 * @fn void Audio::frameAvailable(const int16_t *pcm, size_t sample_count, uint8_t channels,
 * uint32_t sampling_rate);
 *
 * When there are input subscribers, we regularly emit captured audio frames with this signal
 * Always connect with a blocking queued connection lambda, else the behaviour is undefined
 */

class IAudioSource : public QObject
{
    Q_OBJECT
public:
    ~IAudioSource() override = default;

    virtual explicit operator bool() const = 0;

    // 设置是否绕过 VAD（语音活动检测）门控
    // 录音时设为 true，确保 frameAvailable 无音频时也能发射
    void setBypassVad(bool bypass)
    {
        m_bypassVad = bypass;
    }

    bool isBypassVad() const
    {
        return m_bypassVad.load(std::memory_order_relaxed);
    }

signals:
    void frameAvailable(const int16_t* pcm, size_t sample_count, uint8_t channels,
                        uint32_t sampling_rate);
    // 队列安全的录音帧：字节由信号持有，不能跨线程传递采集缓冲指针。
    void recordingFrameAvailable(QByteArray pcm, size_t samples, uint8_t channels, uint32_t rate);
    void volumeAvailable(qreal value);
    void invalidated();

private:
    std::atomic_bool m_bypassVad{false}; // <-- 绕过 VAD 标记，给 VoiceRecorder 专用
};
