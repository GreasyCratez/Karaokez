// kk_engine.h - the sound of Karaokez: a cheap echo chip built as what it is, a 1-bit converter and 44 000 bits of memory.
//
//   in -> drive + feedback -> 8 kHz low-pass -> [chip: delta modulator at 44000 / delay bits a second -> memory ->
//         integrator] -> output low-pass -> [filter, "In Loop"] -> feedback (limiter) ... -> [filter, "After"] -> wet
//
// Hiss, grit, lost treble, slope distortion and the pitch bend all come from that one converter. Nothing is crushed or
// bit-reduced elsewhere. Each output sample is the time average of the integrator over every chip clock inside it.
//
// MIT, (c) 2026 GreasyCratez.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace kk {

constexpr int kRamBits = 1 << 17;                 // ring: room for the chip's 44 000 and the address faults
constexpr int kChipBits = 44000;
constexpr float kSlew = 2800.f;                   // integrator slew, full scales a second (cap and current: fixed)
constexpr float kTau = .0016f;                    // integrator leak, seconds
constexpr float kMinT = .03f, kMaxT = 2.f;
constexpr float kPi = 3.14159265f;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float softclip(float x)                    // straight to 0.7, then bends, never above 1
{
    const float a = std::fabs(x);
    if (a <= .7f) return x;
    const float o = (a - .7f) / .3f;
    return std::copysign(.7f + .3f * o / (1.f + o), x);
}

// 2^x without the library: a polynomial for the fraction, the whole part straight into the exponent (error under 1e-6)
inline float exp2f_(float x)
{
    x = clampf(x, -120.f, 120.f);
    const int i = int(x + 128.f) - 128;
    const float f = x - float(i);
    union { uint32_t u; float v; } e;
    e.u = uint32_t(i + 127) << 23;
    return e.v * (1.f + f * (.693153f + f * (.2401536f + f * (.0558264f + f * (.0089893f + f * .0018775f)))));
}
// one cycle of a sine for x in 0..1, two parabolas with a correction (error about .001): for the supply hum
inline float sine01(float x)
{
    const float u = x < .5f ? 2.f * x : 2.f * x - 1.f, v = 4.f * u * (1.f - u), y = v * (.775f + .225f * v);
    return x < .5f ? y : -y;
}
constexpr int kCtl = 8;                            // the clock's slow parts are worked out this often and ramped

struct Rng {
    uint32_t s = 0x2399u;
    float uni() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float(s >> 8) * 5.9604645e-8f; }
    float bi() { return uni() * 2.f - 1.f; }
};
inline float hash01(uint32_t v) { v *= 2654435761u; v ^= v >> 15; v *= 2246822519u; v ^= v >> 13; return float(v >> 8) * 5.9604645e-8f; }

// trapezoidal state-variable low-pass (12 dB); clip > 0 adds the diode on the resonance
struct Svf {
    float g = .5f, k = 1.4f, a1 = 0, a2 = 0, a3 = 0, s1 = 0, s2 = 0;
    void set(float hz, float q, float fs)
    {
        g = std::tan(kPi * clampf(hz, 20.f, fs * .45f) / fs); k = 1.f / q;
        a1 = 1.f / (1.f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    void copy(const Svf& o) { g = o.g; k = o.k; a1 = o.a1; a2 = o.a2; a3 = o.a3; }
    float lp(float x, bool diode = false)
    {
        const float v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2.f * v1 - s1; s2 = 2.f * v2 - s2;
        if (diode) { const float a = std::fabs(s1); if (a > .5f) s1 = std::copysign(.5f + (a - .5f) / (1.f + 3.f * (a - .5f)), s1); }
        return v2;
    }
    void clear() { s1 = s2 = 0; }
};
struct OnePole {
    float a = 1, z = 0;
    void set(float hz, float fs) { a = 1.f - std::exp(-2.f * kPi * std::min(hz, fs * .45f) / fs); }
    float lp(float x) { z += a * (x - z); return z; }
    float hp(float x) { return x - lp(x); }
};

// What the two chips are told for one sample.
struct Clock {
    float fb = 100000;       // bits a second
    float n = 44000;         // bits between write and read
    float slew = kSlew;
    float noise = .0006f;    // noise at the comparator
    float offset = 0;        // comparator offset (bends: reference sag, hum)
    float fault = 0;         // 0..1 address faults
    float addr = 0;          // 0..1 one address line stuck (bend)
};

struct Chip {
    uint32_t ram[kRamBits / 32];
    float stepAt[kRamBits / 256];                 // the step each stretch of memory was written with
    uint32_t w = 0;
    float phase = 0, e = 0, y = 0, last = 0, heard = 0, idle = 0;
    Rng rng;

    void clear(uint32_t seed)
    {
        for (auto& v : ram) v = 0x55555555u;
        std::memset(stepAt, 0, sizeof stepAt);
        w = kRamBits / 2; phase = e = y = last = heard = 0; idle = .4f; rng.s = seed | 1u;
    }

    // one host sample: run every chip clock that falls inside it, and average the output over them
    float run(float x, const Clock& c, float invFs)
    {
        const float per = c.fb * invFs;                   // clocks in this sample
        heard = std::max(std::fabs(x), heard * .999f);     // with nothing coming in, the comparator's own noise rules
        idle = .4f * clampf(1.f - heard * 40.f, 0.f, 1.f);
        float left = per, acc = 0, at = 0;
        const float step = c.slew / c.fb;
        const uint32_t n = uint32_t(c.n);
        while (phase + left >= 1.f) {
            const float dt = 1.f - phase;
            acc += y * dt; left -= dt; at += dt; phase = 0;
            tick(last + (x - last) * (at / per), c, step, n);
        }
        acc += y * left; phase += left;
        last = x;
        return acc / per;
    }

    void tick(float in, const Clock& c, float step, uint32_t n)
    {
        constexpr float kLeak = 1.f / (kSlew * kTau);
        const uint32_t wi = w & (kRamBits - 1);
        // write: is the input above what has been sent so far?
        const bool bit = in + c.offset + ((c.noise + idle) * step + .0002f) * rng.bi() > e;
        if (bit) ram[wi >> 5] |= 1u << (wi & 31); else ram[wi >> 5] &= ~(1u << (wi & 31));
        if ((wi & 255u) == 0 || stepAt[wi >> 8] == 0.f) stepAt[wi >> 8] = step;
        const float sw = stepAt[wi >> 8];
        e = clampf(e - e * std::min(.5f, sw * kLeak) + (bit ? sw : -sw), -1.3f, 1.3f);
        // read: n bits ago, unless the address bus is broken
        uint32_t back = n;
        if (c.fault > 0 || c.addr > 0) {
            const uint32_t block = w >> 11;
            if (hash01(block / 3u + 7u) < c.fault * .6f) back = n / 4u * (1u + uint32_t(hash01(block / 3u) * 5.f)) + 1u;
            if (hash01(block / 5u + 91u) < c.addr * .85f) back |= 1u << (10 + int(hash01(block / 17u) * 5.f));
        }
        const uint32_t ri = (w - back) & (kRamBits - 1);
        bool rb = (ram[ri >> 5] >> (ri & 31)) & 1u;
        if (c.fault > 0 && rng.uni() < c.fault * .004f) rb = !rb;
        const float sr = stepAt[ri >> 8];
        y = clampf(y - y * std::min(.5f, sr * kLeak + (sr == 0.f ? .001f : 0.f)) + (rb ? sr : -sr), -1.3f, 1.3f);
        ++w;
    }
};

struct Settings {
    float time = .38f;       // seconds asked for
    float feedback = .4f;    // 0..1.1
    float mix = .4f;         // 0..1
    float input = 1;         // gain into the chip only
    float level = 1;
    bool mush = false, clock = false, fault = false, havoc = false;
    float cutoff = 5000, q = 1;
    int place = 1;           // 0 in loop, 1 after, 2 off
    float hiss = 1;          // 1 = the chip
    float lfoHz = 1, depth = 0, shape = .5f;
    int wave = 0, target = 0;      // triangle / square; time / filter / both
    double lfoAt = -1;             // phase from the song, or -1 to run free
    float stereo = 0; bool pingpong = false;
    float duck = 0, lowKeep = 0;
    int gate[3] = {0, 0, 0};
    double beat = 0, beatsPerSample = 120.0 / 60.0 / 44100.0;
    float bPin = 0, bStarve = 0, bAddr = 0, bVref = 0, bLatch = 0, bHum = 0;
};

// the gate patterns: eight steps, a bit each, and the step length in beats
inline bool gateOpen(int pattern, double beat)
{
    static const float len[] = {1, 1, .5f, .5f, .25f, .5f};
    static const uint8_t bits[] = {0xff, 0x55, 0x55, 0xaa, 0x55, 0x49};      // 1/4, 1/8, off-beat 1/8, 1/16, tresillo
    if (pattern <= 0 || pattern > 5) return true;
    const int step = int((long long)std::floor(beat / len[pattern] + 1e-7) & 7);
    return (bits[pattern] >> step) & 1;
}

class Engine
{
public:
    Chip a, b;
    float nowTime = .38f;      // what chip A's delay is this moment, seconds (the tests read it)
    float nowRate = 115789;    // its bit rate
    float lfo = 0;

    void prepare(float sampleRate)
    {
        fs = sampleRate > 1000 ? sampleRate : 44100;
        a.clear(0x2399u); b.clear(0x1399u);
        for (int c = 0; c < 2; c++) { Line& l = line[c]; l = Line(); l.in.set(8200, .72f, fs); l.out.set(5200, .9f, fs); l.out1.set(6500, fs); l.fbLp.set(3600, fs); l.dc.set(28, fs); }
        for (int c = 0; c < 2; c++) { loopF[c].clear(); postF[c].clear(); keepLp[c].set(160, fs); keepLp[c].z = 0; inHp[c].set(160, fs); inHp[c].z = 0; }
        rng.s = 0x51a7u; first = true; lfoPhase = 0; bOn = false; pinSlot = latchSlot = pinInto = latchInto = tick = 0; fresh = true; outFor = -1; duckEnv = 0; expEnv[0] = expEnv[1] = 0;
    }

    void process(const Settings& s, const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        const float invFs = 1.f / fs;
        // every time constant, and every number that is the same for the whole block, is worked out here
        const float k5 = coef(.005f), kT = coef(.05f), kM = coef(.012f), atk = coef(.002f), rel = coef(.25f), duckRel = coef(.18f), lfoSlew = coef(.0025f);
        const float kHav = coef(.03f), k4 = coef(.004f);
        const uint32_t pinLen = uint32_t(fs * .11f), latchLen = uint32_t(fs * 1.7f);
        const float sh = clampf(s.shape, .04f, .96f), up = 2.f / sh, down = 2.f / (1.f - sh), lfoStep = s.lfoHz * invFs, humStep = 50.f * invFs;
        const float maxRate = fs * 8.f;
        if (s.lfoAt >= 0) lfoPhase = float(s.lfoAt - std::floor(s.lfoAt) - double(lfoStep));
        const float wetT = s.mix, dryT = s.mix <= .5f ? 1.f : 2.f * (1.f - s.mix);
        const float logT = std::log2(clampf(s.time, kMinT, kMaxT));
        const float logCut = std::log2(clampf(s.cutoff, 60.f, 14000.f));
        if (first) {
            first = false;
            sLog = logT; sWet = pWet = wetT; sDry = pDry = dryT; sIn = pIn = s.input; sLvl = pLvl = s.level; sFb = pFb = s.feedback; sCut = logCut; sQ = s.q;
            sLoop = s.place == 0; sPost = s.place == 1; sSt = s.stereo; sPp = s.pingpong; sDepth = s.depth; sKeep = s.lowKeep; sDuck = s.duck; sHiss = s.hiss;
            sTT = s.target != 1; sTF = s.target != 0; sHav = s.havoc;
        }
        const bool wantB = s.stereo > .001f || s.pingpong || sSt > .001f || sPp > .001f;
        if (wantB && !bOn) {                       // the second chip wakes as a copy of the first: nothing jumps
            std::memcpy(b.ram, a.ram, sizeof a.ram); std::memcpy(b.stepAt, a.stepAt, sizeof a.stepAt);
            b.w = a.w; b.phase = a.phase; b.e = a.e; b.y = a.y; b.last = a.last; b.heard = a.heard;
            line[1] = line[0]; loopF[1] = loopF[0]; postF[1] = postF[0]; expEnv[1] = expEnv[0];
        }
        bOn = wantB;

        for (int i = 0; i < n; i++) {
            const float xl = inL[i], xr = inR[i];
            const double beat = s.beat + s.beatsPerSample * i;

            const float k3 = k5 * 1.6f;
            pWet += k3 * (wetT - pWet); sWet += k3 * (pWet - sWet); pDry += k3 * (dryT - pDry); sDry += k3 * (pDry - sDry);
            pIn += k3 * (s.input - pIn); sIn += k3 * (pIn - sIn); pLvl += k3 * (s.level - pLvl); sLvl += k3 * (pLvl - sLvl);
            pFb += 1.6f * kM * (s.feedback - pFb); sFb += 1.6f * kM * (pFb - sFb); sDepth += kM * (s.depth - sDepth); sSt += kM * (s.stereo - sSt); sPp += kM * ((s.pingpong ? 1.f : 0.f) - sPp);
            sLoop += kM * ((s.place == 0 ? 1.f : 0.f) - sLoop); sPost += kM * ((s.place == 1 ? 1.f : 0.f) - sPost);
            sKeep += kM * (s.lowKeep - sKeep); sDuck += kM * (s.duck - sDuck); sHiss += kM * (s.hiss - sHiss);
            sTT += kM * ((s.target != 1 ? 1.f : 0.f) - sTT); sTF += kM * ((s.target != 0 ? 1.f : 0.f) - sTF);
            sHav += kHav * ((s.havoc ? 1.f : 0.f) - sHav);
            sLog += kT * (logT - sLog); sCut += kM * (logCut - sCut); sQ += kM * (s.q - sQ);
            const bool want[3] = {s.mush && gateOpen(s.gate[0], beat), s.clock && gateOpen(s.gate[1], beat), s.fault && gateOpen(s.gate[2], beat)};
            for (int c = 0; c < 3; c++) sCrush[c] += k5 * ((want[c] ? 1.f : 0.f) - sCrush[c]);

            // ---- the LFO
            lfoPhase += lfoStep; if (lfoPhase >= 1.f) lfoPhase -= 1.f;
            const float p = lfoPhase;
            const float raw = s.wave == 1 ? (p < sh ? 1.f : -1.f) : (p < sh ? -1.f + p * up : 1.f - (p - sh) * down);
            lfo += lfoSlew * (raw - lfo);                    // a square becomes steps with a short slide
            const float m = lfo * sDepth;

            // ---- bends: all from fixed seeds and the sample count
            float bendRate = 1.f, mute = 1.f, offset = 0.f, pin = 0.f;
            sStarve += kM * (s.bStarve - sStarve); sVref += kM * (s.bVref - sVref); sHum += kM * (s.bHum - sHum);
            if (++pinInto >= pinLen) { pinInto = 0; ++pinSlot; }        // counters, not divisions
            if (++latchInto >= latchLen) { latchInto = 0; ++latchSlot; }
            if (s.bPin > 0) pin = hash01(pinSlot + 5u) < s.bPin * .55f ? 1.f : 0.f;
            sPin += k4 * (pin - sPin);
            if (sStarve > .0005f) { wander += .0004f * rng.bi() - .0001f * wander; bendRate *= 1.f - sStarve * clampf(.6f + 4.f * wander, .2f, .85f); }
            if (s.bLatch > 0) {                          // every so often the chip locks, then crawls back up
                if (hash01(latchSlot + 33u) < s.bLatch) {
                    const float t = latchInto * invFs;
                    if (t < .12f) mute = 0.f; else if (t < .75f) { const float u = (t - .12f) / .63f; bendRate *= .12f + .88f * u * u; }
                }
            }
            sMute += k4 * (mute - sMute);
            if (sVref > .0005f) { offset += sVref * (.05f + .04f * tremble); tremble += .002f * (rng.bi() - tremble); }
            if (sHum > .0005f) { hum += humStep; if (hum >= 1.f) hum -= 1.f; const float h3 = 3.f * hum; offset += sHum * .12f * (sine01(hum) + .5f * sine01(h3 - float(int(h3)))); }
            if (sCrush[1] > .001f) jit += .0012f * rng.bi() - .002f * jit;      // the halved clock is not a steady one

            // ---- the clocks. The time itself follows the LFO sample by sample (a 200 Hz wobble keeps its shape); what
            // only drifts (the halved clock and its jitter, the sag of the slew, the comparator noise) is worked out every
            // kCtl samples and ramped.
            const float t = clampf(exp2f_(sLog + m * sTT) * (1.f - sPin) + .012f * sPin, .012f, 4.f);
            const bool ctl = (tick & (kCtl - 1)) == 0;
            const int chips = bOn ? 2 : 1;
            if (ctl) {
                const float half = lerp(1.f, .5f, sCrush[1]);
                const float fbMul = half * (1.f + sCrush[1] * clampf(jit * 1.6f, -.08f, .08f));
                for (int k = 0; k < 2; k++) {
                    const float skew = k ? 1.f + .05f * sSt : 1.f;
                    dFb[k] = (fbMul * skew - mFb[k]) / kCtl;
                    dN[k] = (half - mN[k]) / kCtl;
                    // past the clean range the cap sags a little, so two seconds is broken but not only noise
                    const float fb = std::min(maxRate, float(kChipBits) / t) * fbMul * skew * bendRate;
                    const float slew = kSlew * lerp(1.f, .22f, sCrush[0]) * std::sqrt(std::sqrt(clampf(fb / 129000.f, .22f, 1.f)));
                    if (fresh) { mFb[k] = fbMul * skew; mN[k] = half; mSlew[k] = slew; dFb[k] = dN[k] = 0; }
                    dSlew[k] = (slew - mSlew[k]) / kCtl;
                }
                fresh = false;
            }
            const float rate0 = std::min(maxRate, float(kChipBits) / t), n0 = std::min(float(kChipBits), t * rate0);
            const float noise = .25f * (1.f + 6.f * sHav);           // comparator noise, in steps
            Clock c[2];
            for (int k = 0; k < chips; k++) {
                Clock& q = c[k];
                mFb[k] += dFb[k]; mN[k] += dN[k]; mSlew[k] += dSlew[k];
                q.fb = clampf(rate0 * mFb[k] * bendRate, 3000.f, maxRate);
                q.n = clampf(n0 * mN[k], 64.f, float(kChipBits));
                q.slew = mSlew[k];
                q.noise = noise;
                q.offset = offset;
                q.fault = sCrush[2];
                q.addr = s.bAddr;
            }
            nowTime = c[0].n / c[0].fb; nowRate = c[0].fb;

            if ((tick & 15) == 0) {
                Svf f;
                f.set(exp2f_(clampf(sCut + 3.f * m * sTF, 5.3f, 14.f)), sQ, fs);
                for (int k = 0; k < 2; k++) { loopF[k].copy(f); postF[k].copy(f); }
                if (sCrush[0] != outFor) {
                    outFor = sCrush[0];
                    f.set(lerp(5200.f, 2100.f, sCrush[0]), .9f, fs);
                    for (int k = 0; k < 2; k++) line[k].out.copy(f);
                }
            }
            ++tick;

            // ---- into the chips
            const float mono = .5f * (xl + xr);
            float feed[2] = {line[0].back, bOn ? line[1].back : 0.f};
            float in[2];
            in[0] = lerp(lerp(mono, xl, sSt), mono, sPp);
            in[1] = lerp(mono, xr, sSt) * (1.f - sPp);
            const float fb0 = lerp(feed[0], feed[1], sPp), fb1 = lerp(feed[1], feed[0], sPp);
            float wet[2];
            for (int k = 0; k < chips; k++) {
                Line& l = line[k];
                float x = in[k] * sIn;
                x -= sKeep * inHp[k].lp(x);
                x = softclip(x + (k ? fb1 : fb0));
                x = l.in.lp(x);
                float v = (k ? b : a).run(x, c[k], invFs);
                v = l.out1.lp(l.out.lp(v)) * sMute * (1.f - .35f * sVref * (.5f + tremble));
                v = l.dc.hp(v);

                // hiss trim (ours): under 100 % a gate that closes on the chip's own noise
                if (sHiss < .999f) {
                    const float av = std::fabs(v);
                    expEnv[k] += (av > expEnv[k] ? atk : rel * .5f) * (av - expEnv[k]);
                    const float thr = (1.f - sHiss) * std::min(.12f, 2.5f * c[k].slew / c[k].fb);
                    v *= clampf((expEnv[k] - thr * .5f) / (thr + 1e-6f), 0.f, 1.f);
                }

                float inloop = v;
                if (sLoop > .0005f) inloop = lerp(v, loopF[k].lp(v, true), sLoop); else loopF[k].clear();

                // feedback, held by a level control so that it may run away without ever leaving the house
                const float limit = lerp(.52f, .65f, sHav);
                float f = l.fbLp.lp(inloop) / (1.f + sLoop * std::max(0.f, sQ - 1.f));   // the peak must not add loop gain
                const float gain = lerp(sFb * 1.09f, 1.45f, sHav);
                const float loud = std::fabs(f) * gain;
                l.env += (loud > l.env ? atk : rel) * (loud - l.env);
                l.back = softclip(f * gain * (l.env > limit ? limit / l.env : 1.f));

                float o = inloop;
                if (sPost > .0005f) o = lerp(inloop, postF[k].lp(inloop, true), sPost); else postF[k].clear();
                wet[k] = softclip(o);
            }
            if (!bOn) wet[1] = wet[0];
            else {                                   // fold back towards one voice as Stereo and Ping-pong go down
                const float two = std::max(std::min(1.f, sSt * 12.f), sPp);
                wet[1] = lerp(wet[0], wet[1], two);
            }

            // ---- out: the dry is never touched by anything but its own fader
            const float peak = std::max(std::fabs(xl), std::fabs(xr));
            duckEnv += (peak > duckEnv ? atk : duckRel) * (peak - duckEnv);
            // the echo sits under the dry, and more repeats do not mean more level
            const float taper = 1.125f * sWet;     // straight: at Init the first repeat stands at Mix against the dry hit (50 = -6 dB, 100 = equal)
            const float top = sHav > sFb ? sHav : sFb, fbs = top < .7f ? top : std::max(0.f, 1.4f - top);   // a runaway keeps its level
            const float wg = taper / (1.f + .8f * fbs * fbs) * (1.f - sDuck * std::min(1.f, duckEnv * 5.f));
            const float x2[2] = {xl, xr};
            float out[2];
            for (int k = 0; k < 2; k++) {
                const float low = keepLp[k].lp(x2[k]);
                const float d = sDry * x2[k] + sKeep * (1.f - sDry) * low;
                const float room = std::max(.05f, .98f - std::fabs(d));          // the echo gives way at full scale, never the dry
                out[k] = clampf(sLvl * (d + room * softclip(wg * wet[k] / room)), -4.f, 4.f);
            }
            outL[i] = out[0]; outR[i] = out[1];
        }
        // a broken sample must not live on in the loops
        for (int k = 0; k < 2; k++)
            if (!std::isfinite(line[k].back + line[k].in.s2 + line[k].out.s2 + loopF[k].s2 + postF[k].s2 + keepLp[k].z)) {
                line[k].back = line[k].env = 0; line[k].in.clear(); line[k].out.clear(); line[k].out1.z = line[k].fbLp.z = line[k].dc.z = 0;
                loopF[k].clear(); postF[k].clear(); keepLp[k].z = inHp[k].z = 0; duckEnv = 0; expEnv[k] = 0;
                (k ? b : a).e = (k ? b : a).y = (k ? b : a).last = 0;
            }
    }

private:
    struct Line { Svf in, out; OnePole out1, fbLp, dc; float back = 0, env = 0; };
    float coef(float sec) const { return 1.f - std::exp(-1.f / (sec * fs)); }

    float fs = 44100;
    Line line[2];
    Svf loopF[2], postF[2];
    OnePole keepLp[2], inHp[2];
    Rng rng;
    bool first = true, bOn = false;
    float lfoPhase = 0, duckEnv = 0, expEnv[2] = {0, 0};
    float sLog = -1.4f, sWet = 0, sDry = 1, sIn = 1, sLvl = 1, sFb = 0, sCut = 12, sQ = 1, sLoop = 0, sPost = 1, sSt = 0, sPp = 0,
          sDepth = 0, sKeep = 0, sDuck = 0, sHiss = 1, sTT = 1, sTF = 0, sHav = 0, sPin = 0, sMute = 1;
    float sCrush[3] = {0, 0, 0};
    float wander = 0, tremble = 0, hum = 0, jit = 0, pWet = 0, pDry = 1, pIn = 1, pLvl = 1, pFb = 0, sStarve = 0, sVref = 0, sHum = 0;
    uint32_t tick = 0, pinSlot = 0, latchSlot = 0, pinInto = 0, latchInto = 0;
    float mFb[2] = {1, 1}, mN[2] = {1, 1}, mSlew[2] = {kSlew, kSlew}, dFb[2] = {0, 0}, dN[2] = {0, 0}, dSlew[2] = {0, 0}, outFor = -1;
    bool fresh = true;
};

}  // namespace kk
