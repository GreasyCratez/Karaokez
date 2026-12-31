// Karaokez - the cheap echo chip from a karaoke machine, pushed much too far. The sound is made in kk_engine.h; this
// file is the front panel: parameters, value texts, the tempo and the programs.
//
//   in -> Input drive (+ feedback) -> 1-bit chip, 44 000 bits of memory, clocked by Time -> filter -> Mix (+ dry) -> Level
//
// Nothing here is random that is not seeded: the chip's noise and every bend start from fixed seeds when the plugin loads.
// MIT, (c) 2026 GreasyCratez.
#include "mpc_plugin.h"
#include "gc_preset_report.h"
#include "kk_engine.h"

#include <cstdio>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace {
// Order and ids are permanent once released.
enum P {
    pLevel, pTime, pFeedback, pMix, pInput, pMush, pClock, pFault, pHavoc,
    pCutoff, pPeak, pPlace, pHiss, pRate, pDepth, pShape, pTarget,
    pWave, pTimeSync, pLfoSync, pStereo, pPingPong, pDuck, pLowKeep, pGate1, pGate2, pGate3,
    bPin, bStarve, bAddr, bVref, bLatch, bHum, bBend, kCount
};

struct Div { float beats; const char* name; };
const Div kDivs[] = {{.0625f, "1/64"}, {.08333f, "1/32 T"}, {.125f, "1/32"}, {.16667f, "1/16 T"}, {.25f, "1/16"}, {.33333f, "1/8 T"},
                     {.375f, "1/16 D"}, {.5f, "1/8"}, {.66667f, "1/4 T"}, {.75f, "1/8 D"}, {1, "1/4"}, {1.33333f, "1/2 T"},
                     {1.5f, "1/4 D"}, {2, "1/2"}, {3, "1/2 D"}, {4, "1 Bar"}};
constexpr int kDivCount = 16;
const Div kLfoDivs[] = {{32, "8 Bars"}, {16, "4 Bars"}, {8, "2 Bars"}, {4, "1 Bar"}, {2, "1/2"}, {1, "1/4"}, {.66667f, "1/4 T"},
                        {.5f, "1/8"}, {.33333f, "1/8 T"}, {.25f, "1/16"}, {.125f, "1/32"}, {.0625f, "1/64"}};
constexpr int kLfoCount = 12;

inline int divOf(float v, int count) { return std::max(0, std::min(count - 1, int(v * .01f * float(count - 1) + .5f))); }
// Time, free: 30 ms fully left, about 380 ms at noon (still clean), 2 s fully right.
inline float timeSec(float v)
{
    const float x = kk::clampf(v * .01f, 0, 1);
    return .03f * std::exp(5.956f * x - 1.756f * x * x);
}
inline float timeKnob(float ms)                  // the knob position of a time, for the programs
{
    const float l = std::log(kk::clampf(ms * .001f, .03f, 2.f) / .03f);
    return 100.f * (5.956f - std::sqrt(5.956f * 5.956f - 4.f * 1.756f * l)) / (2.f * 1.756f);
}
inline float rateHz(float v) { return .05f * std::pow(4000.f, kk::clampf(v * .01f, 0, 1)); }
inline float rateKnob(float hz) { return 100.f * std::log(hz / .05f) / std::log(4000.f); }
inline float cutoffHz(float v) { return 80.f * std::pow(150.f, kk::clampf(v * .01f, 0, 1)); }
inline float peakQ(float v) { return .6f * std::pow(18.f, kk::clampf(v * .01f, 0, 1)); }
inline float inputGain(float v) { const float x = v * .02f; return v <= 50 ? x * x : std::pow(10.f, (v - 50.f) * .0072f); }
}  // namespace

class Karaokez : public mpc::Plugin
{
    static mpc::PluginInfo infoForHost()
    {
        mpc::PluginInfo i;
        i.name = "Karaokez"; i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('K', 'r', 'o', 'k');
        i.version = 1000; i.isInstrument = false;
        i.numInputs = i.numOutputs = 2; i.tailSamples = 44100 * 12;
        return i;
    }

public:
    kk::Engine engine;                  // public: the tests look at what it did
    float bpm = 120;

    Karaokez() : mpc::Plugin(infoForHost())
    {
        addParam(mpc::floatParam("level", "Level", -24, 12, 0, "", 1));            // harmless when the host nudges it
        addParam(mpc::floatParam("time", "Time", 0, 100, timeKnob(300), "", 1));
        addParam(mpc::intParam("feedback", "Feedback", 0, 110, 35, ""));
        addParam(mpc::intParam("mix", "Mix", 0, 100, 38, ""));
        addParam(mpc::intParam("input", "Input", 0, 100, 50, ""));
        addParam(mpc::boolParam("mush", "Crush Mush", false));
        addParam(mpc::boolParam("clock", "Crush Clock", false));
        addParam(mpc::boolParam("fault", "Crush Memory", false));
        addParam(mpc::boolParam("havoc", "Havoc", false));
        addParam(mpc::floatParam("cutoff", "Cutoff", 0, 100, 85, "", 1));
        addParam(mpc::intParam("peak", "Peak", 0, 100, 18, ""));
        addParam(mpc::choiceParam("place", "Place", {"In Loop", "After", "Off"}, 1));
        addParam(mpc::intParam("hiss", "Hiss", 0, 100, 100, ""));
        addParam(mpc::floatParam("rate", "Rate", 0, 100, rateKnob(.8f), "", 1));
        addParam(mpc::intParam("depth", "Depth", 0, 100, 0, ""));
        addParam(mpc::intParam("shape", "Shape", 0, 100, 50, ""));
        addParam(mpc::choiceParam("target", "Target", {"Time", "Filter", "Both"}, 0));
        addParam(mpc::choiceParam("wave", "Wave", {"Triangle", "Square"}, 0));
        addParam(mpc::choiceParam("time_sync", "Time Sync", {"Free", "Tempo"}, 0));
        addParam(mpc::choiceParam("lfo_sync", "LFO Sync", {"Free", "Tempo"}, 0));
        addParam(mpc::intParam("stereo", "Stereo", 0, 100, 0, ""));
        addParam(mpc::boolParam("pingpong", "Ping-Pong", false));
        addParam(mpc::intParam("duck", "Duck", 0, 100, 0, ""));
        addParam(mpc::intParam("low_keep", "Low Keep", 0, 100, 0, ""));
        static const std::vector<std::string> gates = {"Off", "1/4", "1/8", "Off-Beat", "1/16", "Tresillo"};
        addParam(mpc::choiceParam("gate1", "Gate Mush", gates, 0));
        addParam(mpc::choiceParam("gate2", "Gate Clock", gates, 0));
        addParam(mpc::choiceParam("gate3", "Gate Memory", gates, 0));
        addParam(mpc::intParam("b_pin", "Pin Short", 0, 100, 0, ""));
        addParam(mpc::intParam("b_starve", "Starve", 0, 100, 0, ""));
        addParam(mpc::intParam("b_addr", "Address", 0, 100, 0, ""));
        addParam(mpc::intParam("b_vref", "Ref Sag", 0, 100, 0, ""));
        addParam(mpc::intParam("b_latch", "Latch Up", 0, 100, 0, ""));
        addParam(mpc::intParam("b_hum", "Hum", 0, 100, 0, ""));
        addParam(mpc::boolParam("b_bend", "Bend", false));
        programs();
    }

    void prepare(double rate, int) override { engine.prepare(float(rate)); fs = rate > 1000 ? rate : 44100; beat = 0; }
    // reset() is deliberately not overridden: the framework calls it after every preset pick, and emptying the memory
    // there would click. prepare() starts from empty.

    // the delay asked for, in seconds; a note too long for the chip is halved until it fits
    float askedTime() const
    {
        if (getInt(pTimeSync) != 1) return timeSec(get(pTime));
        float t = kDivs[divOf(get(pTime), kDivCount)].beats * 60.f / bpm;
        while (t > kk::kMaxT) t *= .5f;
        while (t < kk::kMinT) t *= 2.f;
        return t;
    }

    bool formatValue(int i, float v, std::string& out) override
    {
        char s[40];
        const int n = int(std::floor(v + .5f));
        if (i == pLevel) std::snprintf(s, sizeof s, v > .04f ? "+%.1f dB" : v < -.04f ? "%.1f dB" : "0.0 dB", double(v));
        else if (i == pTime) {
            if (getInt(pTimeSync) == 1) std::snprintf(s, sizeof s, "%s", kDivs[divOf(v, kDivCount)].name);
            else { const float t = timeSec(v); if (t < .9995f) std::snprintf(s, sizeof s, "%.0f ms", double(t * 1000)); else std::snprintf(s, sizeof s, "%.2f s", double(t)); }
        }
        else if (i == pInput) { const float g = inputGain(v); if (g <= 1e-4f) std::snprintf(s, sizeof s, "Closed"); else std::snprintf(s, sizeof s, "%+.1f dB", double(20 * std::log10(g))); }
        else if (i == pCutoff) { const float hz = cutoffHz(v); if (hz < 999.5f) std::snprintf(s, sizeof s, "%.0f Hz", double(hz)); else std::snprintf(s, sizeof s, "%.1f kHz", double(hz / 1000)); }
        else if (i == pRate) {
            if (getInt(pLfoSync) == 1) std::snprintf(s, sizeof s, "%s", kLfoDivs[divOf(v, kLfoCount)].name);
            else { const float hz = rateHz(v); std::snprintf(s, sizeof s, hz < 10 ? "%.2f Hz" : "%.0f Hz", double(hz)); }
        }
        else if (i == pMush || i == pClock || i == pFault || i == pHavoc || i == pPlace || i == pTarget || i == pWave || i == pTimeSync
                 || i == pLfoSync || i == pPingPong || (i >= pGate1 && i <= pGate3) || i == bBend) return false;
        else std::snprintf(s, sizeof s, "%d %%", n);
        out = s;
        return true;
    }

    kk::Settings settings(const mpc::ProcessContext& ctx)
    {
        const float sr = float(ctx.sampleRate > 1000 ? ctx.sampleRate : 44100);
        const bool tempo = ctx.transport.valid && ctx.transport.tempoValid && ctx.transport.bpm >= 20 && ctx.transport.bpm <= 400;
        bpm = tempo ? float(ctx.transport.bpm) : 120.f;
        const bool song = tempo && ctx.transport.playing && ctx.transport.ppqValid && ctx.transport.ppqPos >= 0;
        kk::Settings s;
        s.beatsPerSample = bpm / 60.0 / sr;
        if (song) beat = ctx.transport.ppqPos;
        s.beat = beat;
        beat += s.beatsPerSample * ctx.numFrames;

        s.time = askedTime();
        s.feedback = get(pFeedback) * .01f;
        s.mix = get(pMix) * .01f;
        s.input = inputGain(get(pInput));
        s.level = std::pow(10.f, get(pLevel) * .05f);
        s.mush = getBool(pMush); s.clock = getBool(pClock); s.fault = getBool(pFault); s.havoc = getBool(pHavoc);
        s.cutoff = cutoffHz(get(pCutoff)); s.q = peakQ(get(pPeak));
        s.place = getInt(pPlace);
        s.hiss = get(pHiss) * .01f;
        if (getInt(pLfoSync) == 1) {
            const float beats = kLfoDivs[divOf(get(pRate), kLfoCount)].beats;
            s.lfoHz = bpm / 60.f / beats;
            if (song) { const double p = ctx.transport.ppqPos / beats; s.lfoAt = p - std::floor(p); }
        }
        else s.lfoHz = rateHz(get(pRate));
        s.depth = get(pDepth) * .01f;
        s.shape = get(pShape) * .01f;
        s.wave = getInt(pWave); s.target = getInt(pTarget);
        s.stereo = get(pStereo) * .01f; s.pingpong = getBool(pPingPong);
        s.duck = get(pDuck) * .01f; s.lowKeep = get(pLowKeep) * .01f;
        for (int k = 0; k < 3; k++) s.gate[k] = getInt(pGate1 + k);
        if (getBool(bBend)) {
            s.bPin = get(bPin) * .01f; s.bStarve = get(bStarve) * .01f; s.bAddr = get(bAddr) * .01f;
            s.bVref = get(bVref) * .01f; s.bLatch = get(bLatch) * .01f; s.bHum = get(bHum) * .01f;
        }
        return s;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const int n = ctx.numFrames;
        if (n <= 0 || ctx.numOutputs < 1 || !ctx.outputs) return;
        kk::Settings s = settings(ctx);

        // In-place buffers are fine: the engine reads a sample before it writes it.
        const float* in[2] = {nullptr, nullptr};
        for (int c = 0; c < 2; c++) if (ctx.inputs && ctx.numInputs > 0) in[c] = ctx.inputs[std::min(c, ctx.numInputs - 1)];
        float zero[64], spare[64];
        for (int at = 0; at < n;) {
            const int m = std::min(n - at, 64);
            if (!in[0] || !in[1]) std::fill(zero, zero + m, 0.f);
            engine.process(s, in[0] ? in[0] + at : zero, in[1] ? in[1] + at : zero, ctx.outputs[0] + at,
                           ctx.numOutputs > 1 && ctx.outputs[1] ? ctx.outputs[1] + at : spare, m);
            s.beat += s.beatsPerSample * m;
            if (s.lfoAt >= 0) { s.lfoAt += double(s.lfoHz) * m / fs; s.lfoAt -= std::floor(s.lfoAt); }
            at += m;
        }
    }

private:
    using Set = std::initializer_list<std::pair<int, float>>;
    void prog(const char* name, Set set)
    {
        std::vector<float> v((size_t)kCount, 0.f);
        for (int i = 0; i < kCount; i++) v[(size_t)i] = param(i).def;
        for (auto& p : set) v[(size_t)p.first] = p.second;
        addProgram(name, v);
    }
    void programs()
    {
        auto T = timeKnob;
        auto R = rateKnob;
        auto D = [](int i, int count) { return 100.f * float(i) / float(count - 1); };
        prog("Init", {});
        // short: the chip at its cleanest
        prog("Slapback Mic", {{pTime, T(90)}, {pFeedback, 20}, {pMix, 40}, {pPlace, 2}});
        prog("Tin Can Room", {{pTime, T(45)}, {pFeedback, 72}, {pMix, 35}, {pCutoff, 90}, {pPlace, 0}});
        prog("Pipe Flange", {{pTime, T(30)}, {pFeedback, 62}, {pMix, 34}, {pDepth, 18}, {pRate, R(.18f)}, {pPlace, 2}});
        prog("Cheap Chorus", {{pTime, T(34)}, {pFeedback, 0}, {pMix, 45}, {pDepth, 9}, {pRate, R(1.4f)}, {pStereo, 80}, {pPlace, 2}});
        // the karaoke range
        prog("Karaoke Night", {{pTime, T(220)}, {pFeedback, 48}, {pMix, 42}});
        prog("Warm Eighths", {{pTimeSync, 1}, {pTime, D(7, kDivCount)}, {pFeedback, 45}, {pCutoff, 72}, {pPlace, 0}, {pHiss, 70}});
        prog("Dotted Singer", {{pTimeSync, 1}, {pTime, D(9, kDivCount)}, {pFeedback, 52}, {pMix, 40}, {pDuck, 60}});
        prog("Quarter Ping", {{pTimeSync, 1}, {pTime, D(10, kDivCount)}, {pFeedback, 55}, {pPingPong, 1}, {pMix, 42}});
        prog("Wide Twin Chips", {{pTime, T(310)}, {pFeedback, 46}, {pStereo, 100}, {pMix, 40}, {pHiss, 80}});
        prog("Dub Throw", {{pTimeSync, 1}, {pTime, D(9, kDivCount)}, {pFeedback, 82}, {pCutoff, 52}, {pPeak, 55}, {pPlace, 0}, {pMix, 38}, {pLowKeep, 60}});
        // long: grit and words falling apart
        prog("Crushed Ballad", {{pTime, T(600)}, {pFeedback, 55}, {pMix, 42}});
        prog("Frog In A Well", {{pTime, T(950)}, {pFeedback, 68}, {pCutoff, 60}, {pPeak, 40}, {pPlace, 0}, {pHiss, 70}});
        prog("Two Second Ruin", {{pTime, T(2000)}, {pFeedback, 45}, {pMix, 29}, {pHiss, 40}});
        prog("Hiss Cathedral", {{pTime, T(1300)}, {pFeedback, 90}, {pMix, 40}, {pCutoff, 66}, {pStereo, 70}, {pHiss, 70}});
        // the filter and the LFO
        prog("Siren Steps", {{pTime, T(260)}, {pFeedback, 92}, {pDepth, 55}, {pRate, R(3.2f)}, {pWave, 1}, {pMix, 40}, {pCutoff, 70}, {pPeak, 45}, {pPlace, 0}});
        prog("Seasick Tape", {{pTime, T(420)}, {pFeedback, 56}, {pDepth, 14}, {pRate, R(.35f)}});
        prog("Squelch Repeats", {{pTime, T(180)}, {pFeedback, 68}, {pCutoff, 45}, {pPeak, 78}, {pPlace, 0}, {pDepth, 60}, {pTarget, 1}, {pRate, R(2.2f)}, {pMix, 45}});
        prog("Synced Wah Echo", {{pTimeSync, 1}, {pTime, D(7, kDivCount)}, {pLfoSync, 1}, {pRate, D(3, kLfoCount)}, {pDepth, 70}, {pTarget, 1}, {pCutoff, 55}, {pPeak, 62}});
        prog("Ring Around", {{pTime, T(75)}, {pFeedback, 70}, {pDepth, 40}, {pRate, R(90)}, {pShape, 50}, {pMix, 30}, {pPlace, 2}});
        prog("Swoop Down", {{pTime, T(340)}, {pFeedback, 62}, {pDepth, 75}, {pRate, R(.12f)}, {pShape, 88}, {pTarget, 2}, {pMix, 30}});
        // crush
        prog("Mush Mouth", {{pTime, T(330)}, {pFeedback, 55}, {pMush, 1}, {pMix, 45}});
        prog("Half Clock Choir", {{pTime, T(480)}, {pFeedback, 62}, {pClock, 1}, {pStereo, 60}});
        prog("Broken Words", {{pTimeSync, 1}, {pTime, D(10, kDivCount)}, {pFeedback, 45}, {pFault, 1}, {pMix, 30}});
        prog("Gated Damage", {{pTimeSync, 1}, {pTime, D(7, kDivCount)}, {pFeedback, 50}, {pMix, 34}, {pMush, 1}, {pClock, 1}, {pFault, 1}, {pGate1, 1}, {pGate2, 3}, {pGate3, 5}});
        // on its own
        prog("Empty Stage Drone", {{pTime, T(140)}, {pFeedback, 106}, {pHavoc, 1}, {pCutoff, 48}, {pPeak, 62}, {pPlace, 0}, {pMix, 30}, {pHiss, 70}});
        prog("Havoc Machine", {{pTime, T(280)}, {pHavoc, 1}, {pDepth, 30}, {pRate, R(.25f)}, {pMix, 30}});
        // bent
        prog("Bent: Shorted Pin", {{bBend, 1}, {bPin, 70}, {pTime, T(360)}, {pFeedback, 45}, {pMix, 24}});
        prog("Bent: Flat Battery", {{bBend, 1}, {bStarve, 65}, {bVref, 55}, {pTime, T(300)}, {pFeedback, 62}});
        prog("Bent: Lost Address", {{bBend, 1}, {bAddr, 80}, {pTime, T(520)}, {pFeedback, 58}, {pMix, 45}});
        prog("Bent: Latched Up", {{bBend, 1}, {bLatch, 75}, {bHum, 30}, {pTime, T(230)}, {pFeedback, 72}});
    }

    double fs = 44100, beat = 0;
};
#ifndef KARAOKEZ_NO_ENTRY
GC_PLUGIN_ENTRY(Karaokez)
#endif
