/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/toxcall.h"

#include "audio/audio.h"
#include "src/core/coreav.h"
#include "src/model/conference.h"
#include "src/video/camerasource.h"
#include "src/video/corevideosource.h"

#include <QTimer>
#include <QtConcurrent/QtConcurrent>

/**
 * @var uint32_t ToxCall::callId
 * @brief Could be a friendNum or conferenceNum, must uniquely identify the call. Do not modify!
 *
 * @var bool ToxCall::inactive
 * @brief True while we're not participating. (stopped conference call, ringing but hasn't started yet,
 * ...)
 *
 * @var bool ToxFriendCall::videoEnabled
 * @brief True if our user asked for a video call, sending and receiving.
 *
 * @var bool ToxFriendCall::nullVideoBitrate
 * @brief True if our video bitrate is zero, i.e. if the device is closed.
 *
 * @var TOXAV_FRIEND_CALL_STATE ToxFriendCall::state
 * @brief State of the peer (not ours!)
 *
 * @brief Keeps sources for users in conference calls.
 */

ToxCall::ToxCall(bool VideoEnabled_, CoreAV& av_, IAudioControl& audio_, bool deferInput)
    : av{&av_}
    , audio(audio_)
    , videoEnabled{VideoEnabled_}
    , audioSource(deferInput ? nullptr : audio_.makeSource())
{
}

ToxCall::~ToxCall()
{
    if (videoEnabled) {
        QObject::disconnect(videoInConn);
    }
}

bool ToxCall::isActive() const
{
    return active;
}

void ToxCall::setActive(bool value)
{
    active = value;
}

bool ToxCall::getMuteVol() const
{
    return muteVol;
}

void ToxCall::setMuteVol(bool value)
{
    muteVol = value;
}

bool ToxCall::getMuteMic() const
{
    return muteMic;
}

void ToxCall::setMuteMic(bool value)
{
    muteMic = value;
}

bool ToxCall::getVideoEnabled() const
{
    return videoEnabled;
}

void ToxCall::setVideoEnabled(bool value)
{
    videoEnabled = value;
}

bool ToxCall::getNullVideoBitrate() const
{
    return nullVideoBitrate;
}

void ToxCall::setNullVideoBitrate(bool value)
{
    nullVideoBitrate = value;
}

CoreVideoSource* ToxCall::getVideoSource() const
{
    return videoSource;
}

ToxFriendCall::ToxFriendCall(uint32_t friendNum, bool VideoEnabled, CoreAV& av_,
                             IAudioControl& audio_, CameraSource& cameraSource_, bool deferDevices)
    : ToxCall(VideoEnabled, av_, audio_, deferDevices)
    , friendId{friendNum}
    , cameraSource{cameraSource_}
{
    if (videoEnabled) videoSource = new CoreVideoSource();
    if (!deferDevices) startMedia();
}

bool ToxFriendCall::startMedia()
{
    if (!audioSource) audioSource = audio.makeSource();
    if (!audioSource) {
        qWarning() << "Failed to open the microphone for call";
        return false;
    }
    if (!audioSourceInvalid) {
        connect(audioSource.get(), &IAudioSource::frameAvailable, av,
                [target = av, friendNumber = friendId](const int16_t* pcm, size_t samples, uint8_t chans, uint32_t rate) {
                    target->sendCallAudio(friendNumber, pcm, samples, chans, rate);
                });
        audioSourceInvalid = connect(audioSource.get(), &IAudioSource::invalidated, this,
                                     &ToxFriendCall::onAudioSourceInvalidated);
    }
    if (!sink) {
        sink = audio.makeSink();
        if (sink) audioSinkInvalid = sink->connectTo_invalidated(this, [this]() { onAudioSinkInvalidated(); });
    }
    if (videoEnabled && !cameraSubscribed) {
        if (cameraSource.isNone()) cameraSource.setupDefault();
        cameraSource.subscribe();
        cameraSubscribed = true;
        videoInConn = QObject::connect(&cameraSource, &VideoSource::frameAvailable, av,
                                       [target = av, friendNumber = friendId](std::shared_ptr<VideoFrame> frame) {
                                           target->sendCallVideo(friendNumber, frame);
                                       });
    }
    return true;
}

ToxFriendCall::~ToxFriendCall()
{
    if (cameraSubscribed) cameraSource.unsubscribe();
    QObject::disconnect(audioSinkInvalid);
    QObject::disconnect(audioSourceInvalid);
}

void ToxFriendCall::onAudioSourceInvalidated()
{
    auto newSrc = audio.makeSource();
    if (newSrc == nullptr) {
        qWarning() << "Failed to create a new audio source";
        return;
    }
    connect(newSrc.get(), &IAudioSource::frameAvailable, this,
            [this](const int16_t* pcm, size_t samples, uint8_t chans, uint32_t rate) {
                av->sendCallAudio(friendId, pcm, samples, chans, rate);
            });
    audioSource = std::move(newSrc);

    connect(audioSource.get(), &IAudioSource::invalidated, this,
            &ToxFriendCall::onAudioSourceInvalidated);
}

void ToxFriendCall::onAudioSinkInvalidated()
{
    auto newSink = audio.makeSink();

    if (newSink) {
        audioSinkInvalid =
            newSink->connectTo_invalidated(this, [this]() { onAudioSinkInvalidated(); });
    }

    sink = std::move(newSink);
}

TOXAV_FRIEND_CALL_STATE ToxFriendCall::getState() const
{
    return state;
}

void ToxFriendCall::setState(const TOXAV_FRIEND_CALL_STATE& value)
{
    state = value;
}

void ToxFriendCall::playAudioBuffer(const int16_t* data, int samples, unsigned channels,
                                    int sampleRate) const
{
    if (sink) {
        sink->playAudioBuffer(data, samples, channels, sampleRate);
    }
}
