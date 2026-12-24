/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "groupvoicepackets.h"
#include "audio/iaudiocontrol.h"
#include "audio/iaudiosink.h"
#include "audio/iaudiosource.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <memory>

struct OpusEncoder;
struct OpusDecoder;

namespace Group {
class VoiceCall final : public QObject
{
    Q_OBJECT
public:
    VoiceCall(uint32_t groupId, quint32 callId, IAudioControl& audio, QObject* parent = nullptr);
    ~VoiceCall() override;
    bool isUsable() const;
    void setInputMuted(bool muted);
    bool inputMuted() const;
    void setOutputMuted(bool muted);
    bool outputMuted() const;
    void handleAudio(const QByteArray& sender, const VoicePacket& packet);

signals:
    void packetReady(uint32_t groupId, QByteArray packet);

private:
    uint32_t groupId;
    quint32 callId;
    quint16 nextSequence = 0;
    std::unique_ptr<IAudioSource> source;
    std::unique_ptr<IAudioSink> sharedSink;
    OpusEncoder* encoder = nullptr;
    QHash<QByteArray, OpusDecoder*> decoders;
    QHash<QByteArray, quint16> lastSequences;
    QMutex encoderMutex;
    bool muted = false;
    bool outputMuted_ = false;
};
}
