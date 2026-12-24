/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QSize>

#include <cstdint>

// 统一管控直连音视频及远程桌面共享码率与帧率策略：
// 摄像头模式偏向连续流畅画面；远程桌面模式则按“清晰文字+静止降帧省流量+交互瞬时提帧”策略收敛。
class CallQualityController final
{
public:
    struct VideoProfile
    {
        uint32_t bitrate = 2500;
        QSize maximumFrame;
        int frameIntervalMs = 42;
    };

    void setScreenShareMode(uint32_t friendId, bool screenSharing);
    bool isScreenShareMode(uint32_t friendId) const;
    void notifyInputActivity(uint32_t friendId);

    uint32_t updateAudioBitrate(uint32_t friendId, uint32_t recommendation);
    VideoProfile updateVideoBitrate(uint32_t friendId, uint32_t recommendation);
    VideoProfile videoProfile(uint32_t friendId) const;
    bool shouldSendVideoFrame(uint32_t friendId, uint64_t contentSignature = 0);
    void remove(uint32_t friendId);

    // 远程桌面模式允许的紧凑带宽范围（kbps），防止无效全帧率空耗流量
    static constexpr uint32_t kScreenMinBitrateKbps = 160;
    static constexpr uint32_t kScreenDefaultBitrateKbps = 1800;
    static constexpr uint32_t kScreenMaxBitrateKbps = 3500;
    static constexpr int kScreenIdleKeepaliveMs = 1200;
    static constexpr int kScreenInputBoostWindowMs = 1500;

private:
    struct State
    {
        uint32_t audioBitrate = 64;
        VideoProfile video;
        bool screenSharing = false;
        uint64_t lastSentSignature = 0;
        QElapsedTimer lastVideoFrame;
        QElapsedTimer lastInputActivity;
    };

    static uint32_t settleBitrate(uint32_t previous, uint32_t recommendation, uint32_t minimum,
                                  uint32_t maximum);
    static VideoProfile profileFor(uint32_t bitrate, bool screenSharing);

    mutable QMutex mutex;
    QHash<uint32_t, State> calls;
};
