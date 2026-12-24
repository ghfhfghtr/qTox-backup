/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/audio/voicechanger/voicechanger.h"
#include <QTest>
#include <QElapsedTimer>
#include <algorithm>
#include <cmath>
using namespace VoiceChange;
static std::vector<int16_t> tone(size_t n) {
    std::vector<int16_t> p(n);
    for(size_t i=0;i<n;++i)p[i]=int16_t(7000*std::sin(2*3.141592653589793*200*i/48000));
    return p;
}
static std::vector<int16_t> render(Options o,const std::vector<int16_t>& in,size_t block=960) {
    Processor p(o,48000);const auto skip=p.latency();std::vector<int16_t> result;
    for(size_t pos=0;pos<in.size();pos+=block) {
        auto next=p.process(in.data()+pos,std::min(block,in.size()-pos));
        result.insert(result.end(),next.begin(),next.end());
    }
    auto tail=p.finish();result.insert(result.end(),tail.begin(),tail.end());
    result.erase(result.begin(),result.begin()+std::min(skip,result.size()));
    if(o.mode==Mode::Quality && result.size()>in.size())result.resize(in.size());
    return result;
}
static double frequency(const std::vector<int16_t>& p) {
    size_t crossings=0;size_t from=4800,to=p.size()-4800;
    for(size_t i=from+1;i<to;++i)if(p[i-1]<=0 && p[i]>0)++crossings;
    return crossings*48000.0/(to-from);
}
class TestVoiceChanger:public QObject {
    Q_OBJECT
private slots:
    void bypassIsExact() {
        const auto in=tone(96000);QCOMPARE(render({},in),in);
        Options o;o.enabled=true;o.intensity=0;QCOMPARE(render(o,in),in);
    }
    void pitchAndDuration() {
        const auto in=tone(96000);
        for(int semitones:{-12,-4,6,12}) {
            Options o;o.enabled=true;o.preset=Preset::Custom;o.intensity=100;o.formant=0;o.pitch=semitones;
            auto out=render(o,in);QCOMPARE(out.size(),in.size());
            const double expected=200*std::pow(2.0,semitones/12.0);
            QVERIFY2(std::abs(frequency(out)-expected)<expected*.12,qPrintable(QString::number(frequency(out))));
        }
    }
    void frameBoundaries() {
        auto in=tone(12000);auto o=Options::forPreset(Mode::Quality,Preset::Deep);o.enabled=true;
        QCOMPARE(render(o,in,127),render(o,in,960));
    }
    void presetsAndSilence() {
        QElapsedTimer clock;clock.start();const auto in=tone(48000);
        for(auto mode:{Mode::Quality,Mode::Privacy})
            for(auto preset:{Preset::Robot,Preset::Deep,Preset::High,Preset::Muffled,Preset::Custom}) {
                auto o=Options::forPreset(mode,preset);o.enabled=true;auto out=render(o,in);
                QVERIFY(out!=in);QVERIFY(out.size()>in.size()*.8 && out.size()<in.size()*1.2);
                for(auto s:out)QVERIFY(std::abs(int(s))<=32113);
                auto silence=render(o,std::vector<int16_t>(9600,0));
                QVERIFY(std::all_of(silence.begin(),silence.end(),[](auto s){return s==0;}));
            }
        qInfo()<<"十种模式合成音频处理耗时(ms)"<<clock.elapsed();
    }
    void distinctPresetSpectra() {
        auto amplitude=[](const std::vector<int16_t>& signal, double hz) {
            double re=0, im=0;
            for(size_t i=9600;i<signal.size();++i) {
                const double angle=2*3.141592653589793*hz*i/48000;
                re+=signal[i]*std::cos(angle); im+=signal[i]*std::sin(angle);
            }
            return std::hypot(re,im)/(signal.size()-9600);
        };
        Options robot=Options::forPreset(Mode::Quality,Preset::Robot);
        robot.enabled=true;robot.pitch=0;
        const auto metallic=render(robot,tone(96000));
        QVERIFY(amplitude(metallic,110)>amplitude(metallic,200)*2);
        auto deep=Options::forPreset(Mode::Quality,Preset::Deep);deep.enabled=true;
        QVERIFY(frequency(render(deep,tone(96000)))<145);
        auto muffled=Options::forPreset(Mode::Quality,Preset::Muffled);
        muffled.enabled=true;muffled.pitch=0;
        auto mixed=tone(96000);
        for(size_t i=0;i<mixed.size();++i)
            mixed[i]=int16_t(mixed[i]+7000*std::sin(2*3.141592653589793*4000*i/48000));
        const auto filtered=render(muffled,mixed);
        QVERIFY(amplitude(filtered,4000)<amplitude(filtered,200)*.12);
    }
    void invalidRateNeverReturnsRawAudio() {
        Options o;o.enabled=true;Processor p(o,0);const auto in=tone(960);
        QVERIFY(p.process(in.data(),in.size()).empty());
    }
    void badParameters() {
        Options o;o.mode=static_cast<Mode>(99);o.preset=static_cast<Preset>(99);o.pitch=999;o.noise=-5;
        o=o.normalized();QCOMPARE(o.mode,Mode::Quality);QCOMPARE(o.preset,Preset::Robot);
        QCOMPARE(o.pitch,12);QCOMPARE(o.noise,0);
    }
    void presetsDisableArtificialNoiseByDefault() {
        Options defaults;
        QCOMPARE(defaults.noise, 0);
        for (auto mode : {Mode::Quality, Mode::Privacy}) {
            for (auto preset : {Preset::Robot, Preset::Deep, Preset::High, Preset::Muffled, Preset::Custom}) {
                QCOMPARE(Options::forPreset(mode, preset).noise, 0);
            }
        }
    }
    void noiseSuppressionReducesHissWithoutClipping() {
        // 0.5s speech burst -> 1.5s steady hiss -> 0.5s speech burst (48 kHz)
        constexpr size_t rate = 48000;
        std::vector<int16_t> in(rate * 2 + rate / 2, 0);
        uint32_t rng = 0x12345678u;
        auto nextNoise = [&]() {
            rng = rng * 1664525u + 1013904223u;
            return ((rng >> 16) / 32768.0 - 1.0) * 900.0;
        };
        for (size_t i = 0; i < in.size(); ++i) {
            double v = nextNoise();
            const bool inSpeech = (i < rate / 2) || (i >= rate * 2);
            if (inSpeech) {
                v += 7500.0 * std::sin(2.0 * 3.141592653589793 * 240.0 * i / rate)
                   + 2500.0 * std::sin(2.0 * 3.141592653589793 * 2400.0 * i / rate);
            }
            in[i] = static_cast<int16_t>(std::lround(std::clamp(v, -32767.0, 32767.0)));
        }
        auto rms = [](const std::vector<int16_t>& buf, size_t from, size_t to) {
            double sum = 0.0;
            for (size_t i = from; i < to; ++i) {
                sum += static_cast<double>(buf[i]) * buf[i];
            }
            return std::sqrt(sum / std::max<size_t>(1, to - from));
        };
        auto o = Options::forPreset(Mode::Quality, Preset::Robot);
        o.enabled = true;
        const auto out = render(o, in);
        const double inHissRms = rms(in, rate + rate / 2, rate * 2);
        const double outHissRms = rms(out, rate + rate / 2, rate * 2);
        const double outSpeechRms = rms(out, rate * 2 + 2400, out.size() - 2400);
        QVERIFY2(outHissRms < inHissRms * 0.35,
                 qPrintable(QString("inHiss=%1 outHiss=%2").arg(inHissRms).arg(outHissRms)));
        QVERIFY2(outSpeechRms > outHissRms * 8.0,
                 qPrintable(QString("outSpeech=%1 outHiss=%2").arg(outSpeechRms).arg(outHissRms)));
        for (auto s : out) {
            QVERIFY(std::abs(int(s)) <= 29210); // -1 dBFS ceiling
        }
    }
    void humNotchSuppressesSteady50HzHum() {
        constexpr size_t rate = 48000;
        std::vector<int16_t> in(rate * 2, 0);
        for (size_t i = 0; i < in.size(); ++i) {
            const double v = 1800.0 * std::sin(2.0 * 3.141592653589793 * 50.0 * i / rate)
                           + 5500.0 * std::sin(2.0 * 3.141592653589793 * 250.0 * i / rate);
            in[i] = static_cast<int16_t>(std::lround(v));
        }
        Options o = Options::forPreset(Mode::Quality, Preset::Custom);
        o.enabled = true;
        o.intensity = 100;
        o.pitch = 0;
        o.formant = 0;
        const auto out = render(o, in);
        auto amp = [&](const std::vector<int16_t>& sig, double hz) {
            double re = 0.0, im = 0.0;
            for (size_t i = rate; i < sig.size(); ++i) {
                const double a = 2.0 * 3.141592653589793 * hz * i / rate;
                re += sig[i] * std::cos(a);
                im += sig[i] * std::sin(a);
            }
            return std::hypot(re, im) / (sig.size() - rate);
        };
        const double in50 = amp(in, 50.0);
        const double out50 = amp(out, 50.0);
        const double out250 = amp(out, 250.0);
        QVERIFY2(out50 < in50 * 0.25, qPrintable(QString("in50=%1 out50=%2").arg(in50).arg(out50)));
        QVERIFY2(out250 > out50 * 10.0, qPrintable(QString("out250=%1 out50=%2").arg(out250).arg(out50)));
    }
    void noTremoloOnSteadyVoiceTone() {
        constexpr size_t rate = 48000;
        std::vector<int16_t> in(rate + rate / 2, 0);
        for (size_t i = 0; i < in.size(); ++i) {
            in[i] = static_cast<int16_t>(7500.0 * std::sin(2.0 * 3.141592653589793 * 220.0 * i / rate));
        }
        for (auto preset : {Preset::Deep, Preset::High, Preset::Muffled}) {
            auto o = Options::forPreset(Mode::Quality, preset);
            o.enabled = true;
            QCOMPARE(o.jitter, 0);
            const auto out = render(o, in);
            // Check 20ms RMS stability after initial convergence (0.4s..1.4s)
            double minRms = 1e9, maxRms = 0.0, sumRms = 0.0;
            int windows = 0;
            for (size_t start = rate * 4 / 10; start + 960 <= out.size() - 4800; start += 960) {
                double sq = 0.0;
                for (size_t k = 0; k < 960; ++k) {
                    sq += static_cast<double>(out[start + k]) * out[start + k];
                }
                const double wRms = std::sqrt(sq / 960.0);
                minRms = std::min(minRms, wRms);
                maxRms = std::max(maxRms, wRms);
                sumRms += wRms;
                ++windows;
            }
            QVERIFY(windows > 10);
            const double meanRms = sumRms / windows;
            const double ripple = (maxRms - minRms) / std::max(1.0, meanRms);
            QVERIFY2(ripple < 0.20,
                     qPrintable(QString("preset=%1 ripple=%2").arg(int(preset)).arg(ripple)));
        }
    }
};
QTEST_GUILESS_MAIN(TestVoiceChanger)
#include "voicechanger_test.moc"
