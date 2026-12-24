/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "voicechanger.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <random>

namespace VoiceChange {
namespace {
constexpr double pi = 3.14159265358979323846;
constexpr double peakLimit = 0.89125; // -1 dBFS ceiling to prevent clipping

double unit(int value) {
    return std::clamp(value, 0, 100) / 100.0;
}

double coeffForMs(double ms, unsigned rate) {
    if (ms <= 0.0 || rate == 0) {
        return 1.0;
    }
    return 1.0 - std::exp(-1.0 / (ms * 0.001 * rate));
}

int16_t sample(double value) {
    return static_cast<int16_t>(std::lround(std::clamp(value, -peakLimit, peakLimit) * 32767.0));
}

struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    void setHighPass(double freq, unsigned rate, double q = 0.70710678) {
        const double w0 = 2.0 * pi * std::clamp(freq, 10.0, rate * 0.45) / rate;
        const double cosW = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = ((1.0 + cosW) * 0.5) / a0;
        b1 = (-(1.0 + cosW)) / a0;
        b2 = b0;
        a1 = (-2.0 * cosW) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void setBandPass(double freq, unsigned rate, double q) {
        const double w0 = 2.0 * pi * std::clamp(freq, 10.0, rate * 0.45) / rate;
        const double cosW = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = alpha / a0;
        b1 = 0.0;
        b2 = -alpha / a0;
        a1 = (-2.0 * cosW) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void setNotch(double freq, unsigned rate, double q) {
        const double w0 = 2.0 * pi * std::clamp(freq, 10.0, rate * 0.45) / rate;
        const double cosW = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = 1.0 / a0;
        b1 = (-2.0 * cosW) / a0;
        b2 = 1.0 / a0;
        a1 = (-2.0 * cosW) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void setPeaking(double freq, unsigned rate, double q, double gainDb) {
        const double w0 = 2.0 * pi * std::clamp(freq, 10.0, rate * 0.45) / rate;
        const double cosW = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * q);
        const double amp = std::pow(10.0, gainDb / 40.0);
        const double a0 = 1.0 + alpha / amp;
        b0 = (1.0 + alpha * amp) / a0;
        b1 = (-2.0 * cosW) / a0;
        b2 = (1.0 - alpha * amp) / a0;
        a1 = (-2.0 * cosW) / a0;
        a2 = (1.0 - alpha / amp) / a0;
    }

    double process(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// Detects steady 50 Hz or 60 Hz mains hum and engages harmonic notches only when verified.
struct HumCleaner {
    Biquad probe50, probe60, probeRef;
    std::array<Biquad, 3> notch50, notch60;
    double env50 = 0.0, env60 = 0.0, envRef = 0.0;
    double depth50 = 0.0, depth60 = 0.0;
    double fastC = 0.0, slowC = 0.0;

    void init(unsigned rate) {
        probe50.setBandPass(50.0, rate, 12.0);
        probe60.setBandPass(60.0, rate, 12.0);
        probeRef.setBandPass(76.0, rate, 8.0);
        for (size_t h = 0; h < 3; ++h) {
            notch50[h].setNotch(50.0 * (h + 1), rate, 12.0);
            notch60[h].setNotch(60.0 * (h + 1), rate, 12.0);
        }
        fastC = coeffForMs(40.0, rate);
        slowC = coeffForMs(220.0, rate);
    }

    double process(double x) {
        const double p50 = std::abs(probe50.process(x));
        const double p60 = std::abs(probe60.process(x));
        const double pRef = std::abs(probeRef.process(x));
        env50 += fastC * (p50 - env50);
        env60 += fastC * (p60 - env60);
        envRef += fastC * (pRef - envRef);

        // Require both minimum hum level and clear narrowband dominance over adjacent 76 Hz.
        const bool hum50 = env50 > 0.0005 && env50 > envRef * 3.2 && env50 > env60 * 1.25;
        const bool hum60 = env60 > 0.0005 && env60 > envRef * 3.2 && env60 > env50 * 1.25;
        depth50 += slowC * ((hum50 ? 1.0 : 0.0) - depth50);
        depth60 += slowC * ((hum60 ? 1.0 : 0.0) - depth60);

        double y = x;
        if (depth50 > 0.01) {
            double n = y;
            for (auto& f : notch50) {
                n = f.process(n);
            }
            y += depth50 * (n - y);
        }
        if (depth60 > 0.01) {
            double n = y;
            for (auto& f : notch60) {
                n = f.process(n);
            }
            y += depth60 * (n - y);
        }
        return y;
    }
};

// 6-band soft spectral noise suppressor: attenuates steady noise bands without watery hard-gating.
struct BandNoiseSuppressor {
    static constexpr size_t kBands = 6;
    std::array<Biquad, kBands> filters;
    std::array<double, kBands> env{};
    std::array<double, kBands> noiseFloor{};
    std::array<double, kBands> gain{};
    double fastUp = 0.0, fastDown = 0.0;
    double floorDown = 0.0, floorUpQuiet = 0.0, floorUpSpeech = 0.0;
    double gainAtk = 0.0, gainRel = 0.0;
    double broadEnv = 0.0;

    void init(unsigned rate) {
        constexpr std::array<double, kBands> centers{140.0, 360.0, 1000.0, 2400.0, 5200.0, 9500.0};
        constexpr std::array<double, kBands> qs{0.9, 1.0, 1.0, 1.0, 1.1, 1.2};
        for (size_t i = 0; i < kBands; ++i) {
            filters[i].setBandPass(centers[i], rate, qs[i]);
            noiseFloor[i] = 1e-5;
            gain[i] = 1.0;
        }
        fastUp = coeffForMs(4.0, rate);
        fastDown = coeffForMs(35.0, rate);
        floorDown = coeffForMs(45.0, rate);
        floorUpQuiet = coeffForMs(900.0, rate);
        floorUpSpeech = coeffForMs(4500.0, rate);
        gainAtk = coeffForMs(6.0, rate);
        gainRel = coeffForMs(95.0, rate);
    }

    double process(double x) {
        constexpr std::array<double, kBands> minGain{0.25, 0.25, 0.28, 0.25, 0.16, 0.14};
        broadEnv += ((std::abs(x) > broadEnv) ? fastUp : fastDown) * (std::abs(x) - broadEnv);
        const bool speechLikely = broadEnv > 0.015;

        double sum = 0.0;
        for (size_t i = 0; i < kBands; ++i) {
            const double band = filters[i].process(x);
            const double mag = std::abs(band);
            env[i] += ((mag > env[i]) ? fastUp : fastDown) * (mag - env[i]);

            // Never treat the very first spoken words as noise; raise floor slowly during speech.
            const double upRate = speechLikely ? floorUpSpeech : floorUpQuiet;
            noiseFloor[i] += ((env[i] < noiseFloor[i]) ? floorDown : upRate) * (env[i] - noiseFloor[i]);

            const double floorSafe = std::max(noiseFloor[i], 1e-6);
            const double snr = env[i] / floorSafe;
            const double t = std::clamp((snr - 1.25) / 2.75, 0.0, 1.0);
            const double targetGain = minGain[i] + (1.0 - minGain[i]) * (t * t * (3.0 - 2.0 * t));

            gain[i] += ((targetGain > gain[i]) ? gainAtk : gainRel) * (targetGain - gain[i]);
            sum += band * gain[i];
        }
        // Blend mildly with residual ultra-low/high path to preserve naturalness while suppressing hiss.
        return sum * 0.85 + x * 0.15 * gain[2];
    }
};

// Soft downward expander: reduces noise during pauses without clipping consonants or word tails.
struct SoftExpander {
    Biquad consonantProbe;
    double env = 0.0, noiseEst = 1e-4, gateGain = 1.0;
    size_t holdSamples = 0, holdCounter = 0;
    double atkC = 0.0, relC = 0.0, gateAtk = 0.0, gateRel = 0.0;
    double estDown = 0.0, estUp = 0.0;

    void init(unsigned rate) {
        consonantProbe.setBandPass(2800.0, rate, 1.0);
        atkC = coeffForMs(6.0, rate);
        relC = coeffForMs(130.0, rate);
        gateAtk = coeffForMs(6.0, rate);
        gateRel = coeffForMs(140.0, rate);
        estDown = coeffForMs(60.0, rate);
        estUp = coeffForMs(1400.0, rate);
        holdSamples = std::max<size_t>(1, rate * 45 / 1000);
    }

    double process(double x) {
        const double mag = std::max(std::abs(x), std::abs(consonantProbe.process(x)) * 1.4);
        env += ((mag > env) ? atkC : relC) * (mag - env);
        noiseEst += ((env < noiseEst) ? estDown : estUp) * (env - noiseEst);

        const double openThresh = std::max(0.0012, noiseEst * 2.4);
        double target = 1.0;
        if (env >= openThresh) {
            holdCounter = holdSamples;
            target = 1.0;
        } else if (holdCounter > 0) {
            --holdCounter;
            target = 1.0;
        } else {
            const double ratio = std::clamp(env / openThresh, 0.0, 1.0);
            // Soft 2.5:1-like downward expansion down to -16 dB floor.
            target = 0.16 + 0.84 * std::pow(ratio, 1.5);
        }
        gateGain += ((target > gateGain) ? gateAtk : gateRel) * (target - gateGain);
        return x * gateGain;
    }
};

// Post-effect clarity EQ, dynamic 5-8 kHz de-esser, speech-gated compressor, and -1 dBFS limiter.
struct OutputShaper {
    Biquad presenceEq;
    Biquad sibilanceProbe;
    Biquad sibilanceCut;
    double sibEnv = 0.0, broadEnv = 0.0, sibDepth = 0.0;
    double sibFast = 0.0, sibRel = 0.0;
    double power = 0.0, gain = 1.0;
    double pwrC = 0.0, compAtk = 0.0, compRel = 0.0;

    void init(unsigned rate) {
        presenceEq.setPeaking(2800.0, rate, 1.0, 2.0);
        sibilanceProbe.setBandPass(6400.0, rate, 1.8);
        sibilanceCut.setPeaking(6400.0, rate, 1.4, -6.0);
        sibFast = coeffForMs(3.0, rate);
        sibRel = coeffForMs(65.0, rate);
        pwrC = coeffForMs(25.0, rate);
        compAtk = coeffForMs(10.0, rate);
        compRel = coeffForMs(190.0, rate);
    }

    double process(double x) {
        double y = presenceEq.process(x);

        const double sib = std::abs(sibilanceProbe.process(y));
        const double broad = std::abs(y);
        sibEnv += sibFast * (sib - sibEnv);
        broadEnv += sibFast * (broad - broadEnv);

        const bool harsh = sibEnv > 0.008 && sibEnv > broadEnv * 0.55;
        sibDepth += (harsh ? sibFast : sibRel) * ((harsh ? 1.0 : 0.0) - sibDepth);
        if (sibDepth > 0.01) {
            const double cut = sibilanceCut.process(y);
            y += sibDepth * (cut - y);
        } else {
            // Keep filter state warm to avoid transients when engaging.
            sibilanceCut.process(y);
        }

        power += pwrC * (y * y - power);
        // Only boost/compress active speech (> -44 dBFS) so pauses never pump up noise floor.
        const double target = power > 0.00004
            ? std::clamp(0.16 / std::sqrt(power), 0.55, 1.65)
            : 1.0;
        gain += (target < gain ? compAtk : compRel) * (target - gain);
        y *= gain;

        // Soft knee limiter into -1 dBFS ceiling.
        const double absY = std::abs(y);
        if (absY > peakLimit * 0.85) {
            const double knee = peakLimit * 0.85;
            const double excess = absY - knee;
            const double compressed = knee + (peakLimit - knee) * std::tanh(excess / (peakLimit - knee));
            y = std::copysign(compressed, y);
        }
        return std::clamp(y, -peakLimit, peakLimit);
    }
};
} // namespace

Options Options::normalized() const {
    auto o = *this;
    if (o.mode != Mode::Privacy) {
        o.mode = Mode::Quality;
    }
    if (static_cast<int>(o.preset) < 0 || static_cast<int>(o.preset) > 4) {
        o.preset = Preset::Robot;
    }
    o.intensity = std::clamp(o.intensity, 0, 100);
    o.pitch = std::clamp(o.pitch, -12, 12);
    o.formant = std::clamp(o.formant, 0, 100);
    o.jitter = std::clamp(o.jitter, 0, 100);
    o.speed = std::clamp(o.speed, 0, 100);
    o.noise = std::clamp(o.noise, 0, 100);
    return o;
}

Options Options::forPreset(Mode mode, Preset preset) {
    Options o;
    o.mode = mode;
    o.preset = preset;
    const bool privacy = mode == Mode::Privacy;
    switch (preset) {
    case Preset::Robot:
        o.pitch = privacy ? -2 : -1;
        o.formant = 30;
        o.intensity = 85;
        o.jitter = 0;
        o.noise = 0;
        break;
    case Preset::Deep:
        o.pitch = privacy ? -4 : -3;
        o.formant = 45;
        o.intensity = 75;
        o.jitter = 0;
        o.noise = 0;
        break;
    case Preset::High:
        o.pitch = privacy ? 7 : 6;
        o.formant = privacy ? 48 : 40;
        o.intensity = privacy ? 65 : 60;
        o.jitter = 0;
        o.noise = 0;
        break;
    case Preset::Muffled:
        o.pitch = -2;
        o.formant = 45;
        o.intensity = 70;
        o.jitter = 0;
        o.noise = 0;
        break;
    case Preset::Custom:
        o.noise = 0;
        break;
    }
    return o.normalized();
}

struct Processor::State {
    unsigned rate;
    size_t hop, grain, searchRadius, hopPos = 0, clock = 0;
    uint64_t writeCount = 0;
    std::vector<double> ring;
    Biquad inputHp;
    HumCleaner humCleaner;
    BandNoiseSuppressor noiseSuppressor;
    SoftExpander softExpander;
    OutputShaper outputShaper;
    double readCursorA = 0.0, readCursorB = 0.0;
    double jitter = 0, jitterTarget = 0, speed = 1, speedTarget = 1, resamplePosition = 0;
    double low = 0, low2 = 0, body = 0, hissLP = 0, previous = 0, envelope = 0;
    std::mt19937 random{static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count())};

    State(unsigned r, Preset preset)
        : rate(r),
          hop(std::max<size_t>(120, r / (preset == Preset::High ? 110 : 85))),
          grain(hop * 2),
          searchRadius(std::max<size_t>(48, r / 180)),
          ring(grain * 4 + searchRadius * 2 + 32, 0.0) {
        inputHp.setHighPass(80.0, r);
        humCleaner.init(r);
        noiseSuppressor.init(r);
        softExpander.init(r);
        outputShaper.init(r);
        const double initialDelay = static_cast<double>(grain + searchRadius + 16);
        readCursorA = -initialDelay;
        readCursorB = -initialDelay;
    }

    double randomUnit() {
        return std::uniform_real_distribution<double>(-1.0, 1.0)(random);
    }

    // 4 点三次 Hermite（Catmull-Rom）插值读取，消除线性插值的高频毛刺与擦擦声
    double readAt(double absIndex) const {
        const size_t n = ring.size();
        const double minAllowed = static_cast<double>(writeCount) - static_cast<double>(n - 4);
        const double maxAllowed = static_cast<double>(writeCount) - 2.0;
        double index = std::clamp(absIndex, minAllowed, maxAllowed);
        while (index < 0.0) {
            index += static_cast<double>(n);
        }
        const double base = std::floor(index);
        const double t = index - base;
        const auto i1 = static_cast<size_t>(base) % n;
        const size_t i0 = (i1 + n - 1) % n;
        const size_t i2 = (i1 + 1) % n;
        const size_t i3 = (i2 + 1) % n;
        const double y0 = ring[i0], y1 = ring[i1], y2 = ring[i2], y3 = ring[i3];
        const double c0 = y1;
        const double c1 = 0.5 * (y2 - y0);
        const double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
        const double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + c0;
    }

    // WSOLA 波形相似性对齐：在重定位读取指针时搜索最佳相位偏移，彻底消除 OLA 颗粒颤音
    double findBestAlignedCursor(double refCursor, double candidateCenter) const {
        const size_t n = ring.size();
        const size_t corrLen = std::min<size_t>(hop, std::max<size_t>(48, rate / 200));
        const double minAllowed = static_cast<double>(writeCount) - static_cast<double>(n - corrLen - 8);
        const double maxAllowed = static_cast<double>(writeCount) - static_cast<double>(corrLen + 8);
        const int radius = static_cast<int>(searchRadius);
        const int step = rate >= 32000 ? 2 : 1;

        double bestCursor = std::clamp(candidateCenter, minAllowed, maxAllowed);
        double bestScore = -1e30;
        for (int delta = -radius; delta <= radius; delta += step) {
            const double cand = candidateCenter + delta;
            if (cand < minAllowed || cand > maxAllowed) {
                continue;
            }
            double dot = 0.0, normA = 1e-12, normB = 1e-12;
            for (size_t k = 0; k < corrLen; k += step) {
                const double a = readAt(refCursor + k);
                const double b = readAt(cand + k);
                dot += a * b;
                normA += a * a;
                normB += b * b;
            }
            const double score = dot / std::sqrt(normA * normB);
            if (score > bestScore) {
                bestScore = score;
                bestCursor = cand;
            }
        }
        return bestCursor;
    }

    double shifted(double x, double ratio) {
        const size_t n = ring.size();
        ring[writeCount % n] = x;
        ++writeCount;

        if (std::abs(ratio - 1.0) < 1e-5) {
            const double directDelay = static_cast<double>(6 + grain / 2);
            readCursorA = static_cast<double>(writeCount) - directDelay;
            readCursorB = readCursorA;
            hopPos = 0;
            return readAt(readCursorA);
        }

        if (hopPos == 0) {
            // A 继承上一段正在淡入的 B，保持连续无跳变
            readCursorA = readCursorB;
            const double minDelay = static_cast<double>(searchRadius + 16);
            const double maxDelay = static_cast<double>(n - grain - searchRadius - 16);
            const double delayA = static_cast<double>(writeCount) - readCursorA;

            // 若读指针追上写指针（升调）或落后太远（降调），用 WSOLA 波形对齐后平滑跳回安全区间
            double targetB = readCursorA;
            bool needSplice = false;
            if (delayA < minDelay + hop * ratio) {
                targetB = readCursorA - static_cast<double>(grain);
                needSplice = true;
            } else if (delayA > maxDelay - hop) {
                targetB = readCursorA + static_cast<double>(grain);
                needSplice = true;
            }
            if (needSplice) {
                readCursorB = findBestAlignedCursor(readCursorA, targetB);
            } else {
                readCursorB = readCursorA;
            }
        }

        const double w = 0.5 * (1.0 + std::cos(pi * static_cast<double>(hopPos) / static_cast<double>(hop)));
        const double yA = readAt(readCursorA);
        const double yB = (std::abs(readCursorA - readCursorB) < 0.25) ? yA : readAt(readCursorB);
        const double y = w * yA + (1.0 - w) * yB;

        readCursorA += ratio;
        readCursorB += ratio;
        hopPos = (hopPos + 1) % hop;
        return y;
    }
};

Processor::Processor(Options requested, unsigned rate) : options(requested.normalized()) {
    validRate = rate >= 8000 && rate <= 96000;
    if (!validRate) {
        return;
    }
    if (options.enabled && options.intensity != 0) {
        state = std::make_unique<State>(rate, options.preset);
    }
}

Processor::~Processor() = default;

size_t Processor::latency() const {
    return state ? 6 + state->grain / 2 : 0;
}

std::vector<int16_t> Processor::process(const int16_t* pcm, size_t count) {
    if (!validRate || !pcm || !count) {
        return {};
    }
    if (!state) {
        return {pcm, pcm + count};
    }
    auto& s = *state;
    const double strength = unit(options.intensity);
    const double color = unit(options.formant);
    const bool privacy = options.mode == Mode::Privacy;
    const double hissCoeff = 1.0 - std::exp(-2.0 * pi * 280.0 / s.rate);
    const double cutoff = options.preset == Preset::Muffled ? 1350.0 - color * 450.0
                                                           : 1050.0 + color * 2100.0;
    const double lowCoeff = 1.0 - std::exp(-2.0 * pi * cutoff / s.rate);
    const double bodyCoeff = 1.0 - std::exp(-2.0 * pi * (180.0 + color * 420.0) / s.rate);
    const double pitchRatio = std::pow(2.0, options.pitch / 12.0);

    std::vector<int16_t> out;
    out.reserve(count + count / 8 + 4);
    for (size_t i = 0; i < count; ++i) {
        // 1. Pre-effect input cleanup: DC/high-pass -> adaptive hum notch -> soft noise suppressor -> soft expander.
        double cleanIn = s.inputHp.process(pcm[i] / 32768.0);
        cleanIn = s.humCleaner.process(cleanIn);
        cleanIn = s.noiseSuppressor.process(cleanIn);
        cleanIn = s.softExpander.process(cleanIn);

        // 2. 平滑音高/语速调制；默认 jitter=0 与非必要不变速，避免产生任何“颤音”
        if (s.clock % std::max(1u, s.rate / 16) == 0) {
            s.jitterTarget = (privacy && options.jitter > 0)
                ? s.randomUnit() * unit(options.jitter) * 0.006
                : 0.0;
        }
        if (s.clock % std::max(1u, s.rate / 2) == 0) {
            s.speedTarget = (privacy && options.jitter > 0 && options.speed > 0)
                ? 1.0 + s.randomUnit() * unit(options.speed) * 0.03
                : 1.0;
        }
        s.jitter += 0.002 * (s.jitterTarget - s.jitter);
        s.speed += 0.0008 * (s.speedTarget - s.speed);

        const double ratio = pitchRatio * (1.0 + s.jitter);
        double y = s.shifted(cleanIn, ratio);

        // 3. Clarity-first preset coloration without harsh saturation or mud.
        s.low += lowCoeff * (y - s.low);
        s.low2 += lowCoeff * (s.low - s.low2);
        s.body += bodyCoeff * (y - s.body);
        double colored = y + color * (s.body * 0.18 - (y - s.low) * 0.12);

        if (options.preset == Preset::Robot) {
            // 适度 110 Hz 环形调制并保留 35% 原声基频，去掉过重低频浑浊感以保持语音清晰
            const double carrier = std::cos(2.0 * pi * 110.0 * s.clock / s.rate);
            const double soft = std::tanh(colored * 1.05) / 1.05;
            colored = soft * (0.35 + 0.65 * carrier);
        } else if (options.preset == Preset::Deep) {
            // 控制低沉厚度，保留中高频辅音清晰度
            colored = std::tanh((y * 0.85 + 0.25 * s.body) * 1.05) / 1.05;
        } else if (options.preset == Preset::Muffled) {
            // 保留 35% 清晰辅音成分，避免纯低通导致听不清说话内容
            colored = y * 0.35 + s.body * 0.45 + s.low2 * 0.20;
        }

        y = y * (1.0 - strength) + colored * strength;
        s.envelope = std::max(std::abs(y), s.envelope * 0.999);

        // Optional user-requested noise texture (defaults to 0 in all presets).
        if (privacy && options.noise > 0 && s.envelope > 0.004) {
            s.hissLP += hissCoeff * (s.randomUnit() - s.hissLP);
            y += s.hissLP * s.envelope * std::pow(10.0, -(56.0 - unit(options.noise) * 8.0) / 20.0)
                * strength;
        }

        // 4. Post-effect clarity EQ, dynamic de-esser, speech-gated compressor, and -1 dBFS limiter.
        y = s.outputShaper.process(y);

        // 语速微调使用连续分数位置，跨帧不重置；清晰模式下 1:1 等长输出。
        while (s.resamplePosition < 1.0) {
            out.push_back(sample(s.previous + (y - s.previous) * s.resamplePosition));
            s.resamplePosition += s.speed;
        }
        s.resamplePosition -= 1.0;
        s.previous = y;
        ++s.clock;
    }
    return out;
}

std::vector<int16_t> Processor::finish() {
    if (!state) {
        return {};
    }
    std::vector<int16_t> zeros(latency(), 0);
    auto tail = process(zeros.data(), zeros.size());
    state.reset();
    return tail;
}
}
