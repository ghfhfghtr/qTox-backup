/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <string>

namespace VoiceChange {
enum class Mode { Quality, Privacy };
enum class Preset { Robot, Deep, High, Muffled, Custom };

// 录音、试听与设置共用同一份参数，不改动通话音频。
struct Options {
    bool enabled = false;
    bool useModel = false, quantized = true;
    bool managedModel = false;
    std::string referenceId = "male-1";
    std::string modelDirectory, referenceAudio, pythonExecutable;
    Mode mode = Mode::Quality;
    Preset preset = Preset::Robot;
    int intensity = 50, pitch = 0, formant = 50;
    int jitter = 30, speed = 20, noise = 0;
    Options normalized() const;
    static Options forPreset(Mode mode, Preset preset);
    bool operator==(const Options&) const = default;
};

class Processor {
public:
    Processor(Options options, unsigned sampleRate);
    ~Processor();
    Processor(const Processor&) = delete;
    Processor& operator=(const Processor&) = delete;
    std::vector<int16_t> process(const int16_t* pcm, size_t count);
    // 输出尾部，并在调用方移除 latency() 个起始延迟采样。
    std::vector<int16_t> finish();
    size_t latency() const;
private:
    struct State;
    std::unique_ptr<State> state;
    Options options;
    bool validRate = true;
};
}
