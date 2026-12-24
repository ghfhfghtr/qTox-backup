/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "callqualitycontroller.h"

#include <QtGlobal>

uint32_t CallQualityController::settleBitrate(uint32_t previous, uint32_t recommendation,
                                               uint32_t minimum, uint32_t maximum)
{
    const uint32_t bounded = qBound(minimum, recommendation, maximum);
    // 拥塞降码率立即生效；带宽恢复缓慢爬升，防止码率反复震荡卡顿。
    if (bounded <= previous) return bounded;
    return qMin(bounded, previous + qMax<uint32_t>(8, previous / 5));
}

CallQualityController::VideoProfile CallQualityController::profileFor(uint32_t bitrate,
                                                                      bool screenSharing)
{
    VideoProfile profile;
    if (screenSharing) {
        // 桌面文字对清晰度更敏感、对超高帧率不敏感：码率收敛在紧凑区间，保证弱网不糊、好网不费流量。
        profile.bitrate = qBound(kScreenMinBitrateKbps, bitrate, kScreenMaxBitrateKbps);
        if (profile.bitrate <= 220) {
            profile.maximumFrame = QSize(960, 540);
            profile.frameIntervalMs = 125; // 弱网仍保证约 8fps 清晰小字，静止时退回 1200ms 保活
        } else if (profile.bitrate <= 520) {
            profile.maximumFrame = QSize(1280, 720);
            profile.frameIntervalMs = 83;  // 一般网络约 12fps + 720p 清晰桌面
        } else if (profile.bitrate <= 1000) {
            profile.maximumFrame = QSize(1600, 900);
            profile.frameIntervalMs = 67;  // 良好网络约 15fps + 900p 清晰操作体验
        } else if (profile.bitrate <= 1600) {
            profile.maximumFrame = QSize(1920, 1080);
            profile.frameIntervalMs = 50;  // 优质网络 1080p 原生清晰文字
        } else {
            profile.maximumFrame = QSize(2560, 1440);
            profile.frameIntervalMs = 42;  // 高带宽不降采样，保持 2K 级桌面锐利细节
        }
        return profile;
    }

    profile.bitrate = qBound(96u, bitrate, 2500u);
    if (profile.bitrate <= 180) {
        profile.maximumFrame = QSize(320, 180);
        profile.frameIntervalMs = 125;
    } else if (profile.bitrate <= 400) {
        profile.maximumFrame = QSize(480, 270);
        profile.frameIntervalMs = 83;
    } else if (profile.bitrate <= 800) {
        profile.maximumFrame = QSize(640, 360);
        profile.frameIntervalMs = 56;
    } else {
        profile.maximumFrame = QSize(960, 540);
        profile.frameIntervalMs = 42;
    }
    return profile;
}

void CallQualityController::setScreenShareMode(uint32_t friendId, bool screenSharing)
{
    QMutexLocker locker(&mutex);
    State& state = calls[friendId];
    if (state.screenSharing == screenSharing) {
        return;
    }
    state.screenSharing = screenSharing;
    state.lastSentSignature = 0;
    state.lastVideoFrame.invalidate();
    const uint32_t targetBitrate = screenSharing ? qMax(state.video.bitrate, kScreenDefaultBitrateKbps)
                                                 : state.video.bitrate;
    state.video = profileFor(targetBitrate, screenSharing);
}

bool CallQualityController::isScreenShareMode(uint32_t friendId) const
{
    QMutexLocker locker(&mutex);
    return calls.value(friendId).screenSharing;
}

void CallQualityController::notifyInputActivity(uint32_t friendId)
{
    QMutexLocker locker(&mutex);
    State& state = calls[friendId];
    state.lastInputActivity.restart();
}

uint32_t CallQualityController::updateAudioBitrate(uint32_t friendId, uint32_t recommendation)
{
    QMutexLocker locker(&mutex);
    State& state = calls[friendId];
    state.audioBitrate = settleBitrate(state.audioBitrate, recommendation, 12, 128);
    return state.audioBitrate;
}

CallQualityController::VideoProfile CallQualityController::updateVideoBitrate(uint32_t friendId,
                                                                                uint32_t recommendation)
{
    QMutexLocker locker(&mutex);
    State& state = calls[friendId];
    const uint32_t minRate = state.screenSharing ? kScreenMinBitrateKbps : 96u;
    const uint32_t maxRate = state.screenSharing ? kScreenMaxBitrateKbps : 2500u;
    const uint32_t settled = settleBitrate(state.video.bitrate, recommendation, minRate, maxRate);
    state.video = profileFor(settled, state.screenSharing);
    return state.video;
}

CallQualityController::VideoProfile CallQualityController::videoProfile(uint32_t friendId) const
{
    QMutexLocker locker(&mutex);
    const auto it = calls.constFind(friendId);
    if (it == calls.constEnd()) {
        return {};
    }
    return it->video;
}

bool CallQualityController::shouldSendVideoFrame(uint32_t friendId, uint64_t contentSignature)
{
    QMutexLocker locker(&mutex);
    State& state = calls[friendId];
    const qint64 elapsed = state.lastVideoFrame.isValid() ? state.lastVideoFrame.elapsed() : 1000000;

    if (state.screenSharing && contentSignature != 0 && state.lastSentSignature != 0) {
        const bool contentChanged = (contentSignature != state.lastSentSignature);
        const bool inputActive = state.lastInputActivity.isValid()
            && state.lastInputActivity.elapsed() <= kScreenInputBoostWindowMs;
        if (!contentChanged && !inputActive) {
            // 屏幕完全静止时降为低频保活帧，极大减少上行带宽消耗
            if (elapsed < kScreenIdleKeepaliveMs) {
                return false;
            }
        }
        const int effectiveIntervalMs = inputActive
            ? qMin(state.video.frameIntervalMs, 40)
            : state.video.frameIntervalMs;
        if (state.lastVideoFrame.isValid() && elapsed < effectiveIntervalMs) {
            return false;
        }
        state.lastVideoFrame.restart();
        state.lastSentSignature = contentSignature;
        return true;
    }

    if (state.lastVideoFrame.isValid() && elapsed < state.video.frameIntervalMs) {
        return false;
    }
    state.lastVideoFrame.restart();
    if (contentSignature != 0) {
        state.lastSentSignature = contentSignature;
    }
    return true;
}

void CallQualityController::remove(uint32_t friendId)
{
    QMutexLocker locker(&mutex);
    calls.remove(friendId);
}
