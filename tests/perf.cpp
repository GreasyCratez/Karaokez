// perf.cpp - CPU of the engine (default, everything on) and, when KK_OLD names an earlier copy of the engine (namespace
// kkold), the same settings through both and how far the clock of the new one is from the old one under a 200 Hz LFO.
//   python tools/run_perf.py [path to the old header]
#include "kk_engine.h"
#ifdef KK_OLD
#include KK_OLD
#endif
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

template <class S> static S settings(bool all, float ms, int wave = 0)
{
    S s; s.time = ms * .001f; s.feedback = .45f; s.mix = .4f;
    if (!all) return s;
    s.feedback = .9f; s.mush = s.clock = s.fault = s.havoc = true; s.place = 0; s.q = 4; s.cutoff = 2500; s.hiss = .5f;
    s.lfoHz = 200; s.depth = .6f; s.target = 2; s.wave = wave; s.stereo = 1; s.pingpong = true; s.duck = .5f; s.lowKeep = .5f;
    s.gate[0] = 1; s.gate[1] = 3; s.gate[2] = 5;
    s.bPin = .5f; s.bStarve = .4f; s.bAddr = .5f; s.bVref = .5f; s.bLatch = .5f; s.bHum = .5f;
    return s;
}

static std::vector<float> input(int n)
{
    std::vector<float> v((size_t)n);
    uint32_t r = 7;
    for (int i = 0; i < n; i++) {
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        v[(size_t)i] = .25f * std::sin(6.2831853f * 220.f * float(i) / 44100.f) * ((i / 11025) & 1 ? .2f : 1.f) + float(int32_t(r)) * 1e-11f;
    }
    return v;
}

template <class E, class S> static double cpu(S s)
{
    const int n = 44100 * 4;
    const auto in = input(n);
    std::vector<float> l((size_t)n), r((size_t)n);
    double best = 1e9;
    for (int k = 0; k < 7; k++) {
        std::unique_ptr<E> e(new E); e->prepare(44100);
        const auto t0 = std::chrono::steady_clock::now();
        for (int at = 0; at + 128 <= n; at += 128) {
            S b = s; b.beat = at / 22050.0;
            e->process(b, in.data() + at, in.data() + at, l.data() + at, r.data() + at, 128);
        }
        best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 4 * 100);
    }
    return best;
}

#ifdef KK_OLD
// one sample at a time, so the clock can be read at every sample
static void shape(const char* name, int wave)
{
    const int n = 44100 * 2;
    const auto in = input(n);
    std::unique_ptr<kk::Engine> a(new kk::Engine); std::unique_ptr<kkold::Engine> b(new kkold::Engine);
    a->prepare(44100); b->prepare(44100);
    auto s = settings<kk::Settings>(false, 300, wave); auto o = settings<kkold::Settings>(false, 300, wave);
    s.lfoHz = o.lfoHz = 200; s.depth = o.depth = 1; s.wave = o.wave = wave;
    std::unique_ptr<kkold::Engine> b2(new kkold::Engine); b2->prepare(44100); double self = 0;
    double worst = 0, lo = 9, hi = 0, diff = 0, ref = 0, envD = 0, envR = 0, ea = 0, eb = 0;
    for (int i = 0; i < n; i++) {
        float al, ar, bl, br;
        a->process(s, &in[(size_t)i], &in[(size_t)i], &al, &ar, 1);
        b->process(o, &in[(size_t)i], &in[(size_t)i], &bl, &br, 1);
        float cl, cr; const float in2 = in[(size_t)i] + 1e-6f;            // the yardstick: the old engine against itself, input 1e-6 up
        b2->process(o, &in2, &in2, &cl, &cr, 1);
        if (i < 4410) continue;
        self += double(cl - bl) * (cl - bl);
        worst = std::max(worst, std::fabs(double(a->nowRate) / b->nowRate - 1));
        lo = std::min(lo, double(a->nowTime)); hi = std::max(hi, double(a->nowTime));
        diff += double(al - bl) * (al - bl); ref += double(bl) * bl;
        ea += .01 * (std::fabs(al) - ea); eb += .01 * (std::fabs(bl) - eb);
        envD += (ea - eb) * (ea - eb); envR += eb * eb;
    }
    std::printf("  200 Hz %-9s delay swings %.0f..%.0f ms; chip clock off the old one by at most %.4f %%; audio difference %.1f dB (old against itself with 1e-6 added: %.1f dB), envelope %.1f dB\n",
                name, lo * 1000, hi * 1000, worst * 100, 10 * std::log10(diff / ref + 1e-20), 10 * std::log10(self / ref + 1e-20), 10 * std::log10(envD / envR + 1e-20));
}
#endif

int main()
{
    struct C { const char* name; bool all; float ms; };
    std::printf("CPU, share of one PC core, best of 7\n");
    for (C c : {C{"default, 300 ms", false, 300}, C{"everything on, 300 ms", true, 300}, C{"everything on, 30 ms", true, 30}}) {
#ifdef KK_OLD
        const double before = cpu<kkold::Engine>(settings<kkold::Settings>(c.all, c.ms));
        std::printf("  %-24s before %.2f %%   after %.2f %%\n", c.name, before, cpu<kk::Engine>(settings<kk::Settings>(c.all, c.ms)));
#else
        std::printf("  %-24s %.2f %%\n", c.name, cpu<kk::Engine>(settings<kk::Settings>(c.all, c.ms)));
#endif
    }
#ifdef KK_OLD
    std::printf("Against the engine before this change, same input:\n");
    shape("triangle", 0); shape("square", 1);
#endif
    return 0;
}
