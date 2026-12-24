/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "groupvoicecall.h"

#include <opus/opus.h>

#include <array>

namespace Group {
namespace { constexpr int Rate = 48000; constexpr int FrameSamples = 960; }

VoiceCall::VoiceCall(uint32_t groupId_, quint32 callId_, IAudioControl& audio, QObject* parent)
    : QObject(parent), groupId(groupId_), callId(callId_), source(audio.makeSource()), sharedSink(audio.makeSink())
{
    int error = OPUS_OK;
    encoder = opus_encoder_create(Rate, 1, OPUS_APPLICATION_VOIP, &error);
    if (error != OPUS_OK) { opus_encoder_destroy(encoder); encoder = nullptr; return; }
    opus_encoder_ctl(encoder, OPUS_SET_BITRATE(32000));
    opus_encoder_ctl(encoder, OPUS_SET_INBAND_FEC(1));
    opus_encoder_ctl(encoder, OPUS_SET_PACKET_LOSS_PERC(10));
    opus_encoder_ctl(encoder, OPUS_SET_DTX(1));
    if (!source || !sharedSink) return;
    connect(source.get(), &IAudioSource::frameAvailable, this,
        [this](const int16_t* pcm, size_t samples, uint8_t channels, uint32_t rate) {
        if (muted || channels != 1 || rate != Rate || samples != FrameSamples) return;
        QByteArray encoded(VoicePacket::MaxAudioBytes, Qt::Uninitialized);
        quint16 seq = 0;
        int length = 0;
        {
            const QMutexLocker locker(&encoderMutex);
            if (!encoder) return;
            length = opus_encode(encoder, pcm, FrameSamples,
                reinterpret_cast<unsigned char*>(encoded.data()), encoded.size());
            if (length <= 0) return;
            seq = nextSequence++;
        }
        encoded.resize(length);
        const auto packet = VoicePacket::encode(VoicePacket::Type::Audio, callId, seq, encoded);
        if (!packet.isEmpty()) emit packetReady(groupId, packet);
    }, Qt::DirectConnection);
}

VoiceCall::~VoiceCall()
{
    // 先释放音频源，确保音频采集线程不再触发 frameAvailable 回调后再销毁编码器
    source.reset();
    sharedSink.reset();
    const QMutexLocker locker(&encoderMutex);
    if (encoder) {
        opus_encoder_destroy(encoder);
        encoder = nullptr;
    }
    for (auto* decoder : decoders) opus_decoder_destroy(decoder);
}

bool VoiceCall::isUsable() const { return encoder && source && sharedSink; }

void VoiceCall::setInputMuted(bool value) { muted = value; }
bool VoiceCall::inputMuted() const { return muted; }
void VoiceCall::setOutputMuted(bool value) { outputMuted_ = value; }
bool VoiceCall::outputMuted() const { return outputMuted_; }

void VoiceCall::handleAudio(const QByteArray& sender, const VoicePacket& packet)
{
    if (!sharedSink || packet.type != VoicePacket::Type::Audio || packet.callId != callId || packet.payload.isEmpty()) return;
    auto*& decoder = decoders[sender];
    if (!decoder) {
        int error = OPUS_OK;
        decoder = opus_decoder_create(Rate, 1, &error);
        if (error != OPUS_OK) { opus_decoder_destroy(decoder); decoder = nullptr; return; }
    }
    std::array<int16_t, FrameSamples> pcm{};
    const auto previous = lastSequences.constFind(sender);
    if (previous != lastSequences.cend() && quint16(packet.sequence - previous.value()) > 1) {
        const int concealed = opus_decode(decoder, nullptr, 0, pcm.data(), FrameSamples, 0);
        if (!outputMuted_ && concealed > 0) sharedSink->playAudioBuffer(pcm.data(), concealed, 1, Rate);
    }
    lastSequences.insert(sender, packet.sequence);
    const int count = opus_decode(decoder, reinterpret_cast<const unsigned char*>(packet.payload.constData()),
        packet.payload.size(), pcm.data(), FrameSamples, 0);
    if (!outputMuted_ && count > 0) sharedSink->playAudioBuffer(pcm.data(), count, 1, Rate);
}
}
