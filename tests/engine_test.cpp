// The engine and the plugin, measured. "ok"/"FAIL" lines are limits; the numbers go into docs/DESIGN.md.
#define KARAOKEZ_NO_ENTRY
#include "../src/Karaokez.cpp"
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <cstdlib>
#include <vector>

static int fails = 0;
static void check(bool ok, const char* what) { std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
static const float kSr = 44100;
static const double kTau2 = 6.283185307179586;
using Src = std::function<float(int)>;
static Src sine(double hz, float a, float sr = kSr) { return [=](int i) { return a * float(std::sin(kTau2 * hz * i / sr)); }; }
static Src quiet() { return [](int) { return 0.f; }; }
static uint32_t rs = 7;
static float noise() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return float(int32_t(rs)) * 4.6566129e-10f; }
typedef std::vector<float> Buf;

struct Rig {
    std::unique_ptr<kk::Engine> e{new kk::Engine}; kk::Settings s; Buf l, r; int t = 0; float fs;
    Rig(float sr = kSr) : fs(sr) { e->prepare(sr); s.mix = 1; s.feedback = 0; s.place = 2; s.beatsPerSample = 2.0 / sr; }
    void run(float sec, const Src& src, int block = 64) {
        Buf a(64), b(64), c(64), d(64);
        for (int left = int(sec * fs); left > 0;) {
            const int n = std::min(std::min(block, 64), left);
            for (int i = 0; i < n; i++) a[i] = b[i] = src(t++);
            e->process(s, a.data(), b.data(), c.data(), d.data(), n);
            s.beat += s.beatsPerSample * n;
            l.insert(l.end(), c.begin(), c.begin() + n); r.insert(r.end(), d.begin(), d.begin() + n);
            left -= n;
        }
    }
    void drop() { l.clear(); r.clear(); }
};
static double rms(const Buf& x, int from, int n) { double p = 0; for (int i = 0; i < n; i++) p += double(x[size_t(from + i)]) * x[size_t(from + i)]; return std::sqrt(p / n); }
static double peakOf(const Buf& x) { double p = 0; for (float v : x) { if (!std::isfinite(v)) return 1e9; p = std::max(p, double(std::fabs(v))); } return p; }
static double db(double x) { return 20 * std::log10(x + 1e-12); }
static double mag(const Buf& x, int from, int n, double hz)          // Hann-windowed tone amplitude
{
    double re = 0, im = 0, ws = 0;
    for (int i = 0; i < n; i++) { const double w = .5 - .5 * std::cos(kTau2 * (i + .5) / n), p = kTau2 * hz * i / 44100.0; re += x[size_t(from + i)] * w * std::cos(p); im += x[size_t(from + i)] * w * std::sin(p); ws += w; }
    return 2 * std::sqrt(re * re + im * im) / ws;
}
// distortion and noise in the wet: everything that a least-squares sine at hz leaves behind, over what it takes
static double thdn(const Buf& x, int from, int n, double hz, double* harm)
{
    double re = 0, im = 0, mean = 0;
    for (int i = 0; i < n; i++) mean += x[size_t(from + i)];
    mean /= n;
    for (int i = 0; i < n; i++) { const double p = kTau2 * hz * i / 44100.0; re += (x[size_t(from + i)] - mean) * std::cos(p); im += (x[size_t(from + i)] - mean) * std::sin(p); }
    re *= 2.0 / n; im *= 2.0 / n;
    double res = 0;
    for (int i = 0; i < n; i++) { const double p = kTau2 * hz * i / 44100.0, d = x[size_t(from + i)] - mean - re * std::cos(p) - im * std::sin(p); res += d * d; }
    const double a = std::sqrt(re * re + im * im);
    if (harm) { double h = 0; for (int k = 2; k <= 8; k++) { const double m = mag(x, from, n, hz * k); h += m * m; } *harm = std::sqrt(h) / a; }
    return std::sqrt(res / n) / (a / std::sqrt(2.0));
}
static int onset(const Buf& x, int from, float thr) { for (size_t i = size_t(from); i < x.size(); i++) if (std::fabs(x[i]) > thr) return int(i) - from; return -1; }

static void times()
{
    std::printf("delay time (a burst; arrival in the wet)\n");
    double worst = 0;
    for (float ms : {30.f, 50.f, 100.f, 124.f, 130.f, 200.f, 400.f, 1000.f, 2000.f}) {
        Rig g; g.s.time = ms * .001f;
        g.run(.3f, quiet()); g.drop();
        const int n = int(ms * 44.1f) + 6000;
        g.run(n / kSr, [&](int i) { const int k = i - int(.3f * kSr); return k >= 0 && k < 441 ? .6f * float(std::sin(kTau2 * 800 * k / 44100.0)) : 0.f; });
        // where the burst's envelope best lines up
        Buf env(g.l.size()); float z = 0; for (size_t i = 0; i < g.l.size(); i++) { z += .02f * (std::fabs(g.l[i]) - z); env[i] = z; }
        double best = -1; int at = 0;
        for (int lag = int(ms * 44.1f * .8f); lag < int(ms * 44.1f * 1.2f) + 300 && lag + 441 < int(env.size()); lag++) { double s = 0; for (int i = 0; i < 441; i += 4) s += std::fabs(g.l[size_t(lag + i)]); if (s > best) { best = s; at = lag; } }
        const double got = at / 44.1, err = got - ms;
        std::printf("    asked %6.0f ms  got %7.1f ms\n", ms, got);
        worst = std::max(worst, std::fabs(err) / std::max(3.0, ms * .02));
    }
    check(worst <= 1.0, "arrival within 2 % (3 ms at the short end)");
    std::printf("    knob: 0 = %.0f ms, noon = %.0f ms, 100 = %.0f ms\n", timeSec(0) * 1000, timeSec(50) * 1000, timeSec(100) * 1000);
    check(std::fabs(timeSec(timeKnob(777)) * 1000 - 777) < 1, "knob and its inverse agree");
}

static void thdTable()
{
    std::printf("THD against delay time, 1 kHz at 0.5 Vrms (0.35 amplitude here)\n");
    std::printf("    delay ms   datasheet v1.2 %%   our THD+N %%   our harmonics 2-8 %%   noise floor with no input dB\n");
    const float row[][2] = {{31.3f, .13f}, {52, .15f}, {86, .23f}, {124, .33f}, {171, .46f}, {228, .63f}, {273, .80f}, {342, 1.0f}, {450, 0}, {600, 0}, {1000, 0}, {2000, 0}};
    bool rises = true, near_ = true; double last = 0;
    for (auto& d : row) {
        Rig g; g.s.time = d[0] * .001f;
        g.run(d[0] * .001f + .6f, sine(1000, .35f)); g.drop();
        g.run(.75f, sine(1000, .35f));
        double h = 0; const double t = thdn(g.l, 0, 32768, 1000, &h) * 100;
        Rig q; q.s.time = d[0] * .001f; q.run(d[0] * .001f + .5f, quiet()); q.drop(); q.run(.5f, quiet());
        std::printf("    %7.1f    %8s           %7.2f          %7.2f               %6.1f\n", d[0], d[1] > 0 ? std::to_string(d[1]).substr(0, 4).c_str() : "-", t, h * 100, db(rms(q.l, 0, 22050)));
        if (t + .03 < last) rises = false;
        last = t;
        if (d[1] > 0 && (t > d[1] * 2.2 || t < d[1] / 2.2)) near_ = false;
    }
    check(rises, "distortion and noise never fall as the time grows");
    check(near_, "within a factor 2.2 of the published figure up to 342 ms");
}

// the chip alone: what folds back when a sample's clocks are averaged, against a proper decimation of the same bits
static void aliasing()
{
    std::printf("aliasing (chip output only; error against a 16x render of the same bits, sine 0.3)\n");
    bool all = true;
    for (float ms : {50.f, 200.f, 400.f}) for (double hz : {1000.0, 4000.0}) {
        std::unique_ptr<kk::Chip> lo(new kk::Chip), hi(new kk::Chip); lo->clear(5); hi->clear(5);
        kk::Clock c; c.fb = std::min(8 * kSr, 44000.f / (ms * .001f)); c.n = std::min(44000.f, ms * .001f * c.fb);
        const int n = 40000, os = 16;
        Buf a, up, pt; float prev = 0;
        for (int i = 0; i < n; i++) {
            const float x = .3f * float(std::sin(kTau2 * hz * i / 44100.0));
            a.push_back(lo->run(x, c, 1.f / kSr)); pt.push_back(lo->y);
            for (int j = 0; j < os; j++) up.push_back(hi->run(prev + (x - prev) * float(j + 1) / os, c, 1.f / (kSr * os)));
            prev = x;
        }
        // boxcar the fine render over one sample (same droop), then low-pass it properly and pick one in 16
        Buf box(up.size()); double acc = 0;
        for (size_t i = 0; i < up.size(); i++) { acc += up[i]; if (i >= size_t(os)) acc -= up[i - os]; box[i] = float(acc / os); }
        const int H = 16 * 32; std::vector<double> h(2 * H + 1); double sum = 0;
        for (int k = -H; k <= H; k++) { const double fc = 20000.0 / (44100.0 * os), w = .42 + .5 * std::cos(3.14159265 * k / H) + .08 * std::cos(2 * 3.14159265 * k / H); h[size_t(k + H)] = (k ? std::sin(kTau2 * fc * k) / (3.14159265 * k) : 2 * fc) * w; sum += h[size_t(k + H)]; }
        Buf ref((size_t)n, 0.f);
        for (int i = 100; i < n - 100; i++) { double s = 0; const int centre = i * os + os - 1; for (int k = -H; k <= H; k++) s += h[size_t(k + H)] * box[size_t(centre + k)]; ref[size_t(i)] = float(s / sum); }
        // both through the plugin's output filter, then the difference
        auto post = [](Buf& x) { kk::Svf f; f.set(5200, .9f, kSr); kk::OnePole p; p.set(6500, kSr); for (float& v : x) v = p.lp(f.lp(v)); };
        Buf p = pt; post(a); post(ref); post(p);
        Buf e1(a.size(), 0), e2(a.size(), 0);
        for (int i = 2000; i < n - 2000; i++) { e1[size_t(i)] = a[size_t(i)] - ref[size_t(i)]; e2[size_t(i)] = p[size_t(i)] - ref[size_t(i)]; }
        const double sig = rms(ref, 2000, n - 4000), al = db(rms(e1, 2000, n - 4000) / sig), pa = db(rms(e2, 2000, n - 4000) / sig);
        std::printf("    %3.0f ms %5.0f Hz  folded %6.1f dB under the signal   (one reading a sample would give %6.1f dB)\n", ms, hz, al, pa);
        if (al > -36) all = false;
    }
    check(all, "everything that folds is at least 36 dB down");
}

static void dry()
{
    std::printf("dry path\n");
    Rig g; g.s.mix = 0; g.s.feedback = 1.1f; g.s.havoc = true; g.s.input = 4; g.s.mush = g.s.fault = true;
    double worst = 0; g.run(2, sine(220, .5f));
    for (size_t i = 0; i < g.l.size(); i++) worst = std::max(worst, double(std::fabs(g.l[i] - sine(220, .5f)(int(i)))));
    check(worst == 0, "Mix 0 is the input, sample for sample, whatever else is turned up");
    Rig h; h.s.mix = .5f; h.s.time = 1.0f; h.s.input = 6; h.run(.5f, sine(220, .5f));
    double w2 = 0; for (size_t i = 0; i < h.l.size(); i++) w2 = std::max(w2, double(std::fabs(h.l[i] - sine(220, .5f)(int(i)))));
    std::printf("    Mix 50, before the first echo: difference from dry %.4f (Input +14 dB drives only the chip)\n", w2);
    check(w2 < .03, "dry at full level up to Mix 50");
}

static void feedback()
{
    std::printf("feedback\n");
    for (float ms : {60.f, 340.f, 1000.f}) {
        auto level = [&](float fb, float sec) { Rig g; g.s.time = ms * .001f; g.s.feedback = fb; g.run(.2f, sine(600, .4f)); g.run(sec, quiet()); return db(rms(g.l, int(g.l.size()) - 44100, 44100)); };
        const double a = level(.5f, 6), b = level(1.0f, 12), c = level(1.1f, 20);
        std::printf("    %4.0f ms: tail after a burst  50 %% %6.1f dB,  100 %% %6.1f dB,  110 %% %6.1f dB\n", ms, a, b, c);
        check(a < -28, "50 % dies away");
        check(c > -18, "110 % keeps singing");
        Rig q; q.s.time = ms * .001f; q.s.feedback = 1.1f; q.run(40, quiet());
        std::printf("             110 %% from silence, seconds 35-40: %6.1f dB, peak %.2f\n", db(rms(q.l, int(q.l.size()) - 5 * 44100, 5 * 44100)), peakOf(q.l));
        check(peakOf(q.l) < 1.05, "self-start stays bounded");
    }
}

static void extremes()
{
    std::printf("60 s at the extremes\n");
    double worst = 0; int runs = 0;
    for (float ms : {30.f, 2000.f}) for (int k = 0; k < 2; k++) {
        Rig g; kk::Settings& s = g.s; s.time = ms * .001f; s.feedback = 1.1f; s.input = 7.9f; s.havoc = true; s.mush = s.clock = s.fault = true;
        s.place = k; s.cutoff = k ? 12000.f : 80.f; s.q = 10.8f; s.depth = 1; s.lfoHz = k ? 200.f : .05f; s.wave = k; s.target = 2;
        s.stereo = 1; s.pingpong = k; s.bPin = s.bStarve = s.bAddr = s.bVref = s.bLatch = s.bHum = 1;
        g.run(60, [](int i) { return (i / 22050) % 3 ? 0.f : noise(); });
        worst = std::max(worst, std::max(peakOf(g.l), peakOf(g.r))); runs++;
    }
    std::printf("    %d runs, highest peak %.2f\n", runs, worst);
    check(worst < 2.0, "bounded and finite everywhere");
    Rig q; q.s.mix = 0; q.s.feedback = 1.1f; q.s.havoc = true; q.run(20, quiet());
    check(peakOf(q.l) == 0, "silent at Mix 0 even while running away");
}

static double zeroHz(const Buf& x, int from, int n)
{
    int c = 0, first = -1, lastz = 0; float z = 0;
    for (int i = from; i < from + n; i++) { const float p = z; z += .25f * (x[size_t(i)] - z); if (p <= 0 && z > 0) { if (first < 0) first = i; else c++; lastz = i; } }
    return c > 0 ? c * 44100.0 / (lastz - first) : 0;
}
static void bending()
{
    std::printf("turning Time re-pitches what is in memory\n");
    for (float to : {200.f, 800.f}) {
        Rig g; g.s.time = .4f; g.run(1.5f, sine(500, .4f)); g.s.time = to * .001f; g.drop(); g.run(.2f, sine(500, .4f));
        // the memory was written at 400 ms; a little later it plays at the new clock
        const double hz = zeroHz(g.l, int(.14f * kSr), int(.05f * kSr)), want = 500 * 400.0 / to;
        std::printf("    400 -> %3.0f ms: a 500 Hz note comes back at %.0f Hz (clock ratio says %.0f)\n", to, hz, want);
        check(std::fabs(hz / want - 1) < .25, "pitch follows the clock");
    }
    std::printf("square LFO on Time: siren steps\n");
    Rig g; g.s.time = .3f; g.s.wave = 1; g.s.depth = .5f; g.s.lfoHz = 2; g.run(3, sine(500, .4f));
    double lo = 1e9, hi = 0; for (int k = 0; k < 20; k++) { const double f = zeroHz(g.l, int(kSr) + k * 4000, 3000); if (f > 0) { lo = std::min(lo, f); hi = std::max(hi, f); } }
    std::printf("    pitches between %.0f and %.0f Hz\n", lo, hi);
    check(hi / lo > 1.5, "it jumps");
}

static void crush()
{
    std::printf("the three crushes (220 Hz + 1.5 kHz, 340 ms; difference from no crush, dB under it)\n");
    auto src = [](int i) { return float(.3 * std::sin(kTau2 * 220 * i / 44100.0) + .15 * std::sin(kTau2 * 1500 * i / 44100.0)); };
    Buf out[8];
    for (int m = 0; m < 8; m++) { Rig g; g.s.time = .34f; g.s.feedback = .5f; g.s.mush = m & 1; g.s.clock = m & 2; g.s.fault = m & 4; g.run(6, src); out[m] = g.l; }
    const int from = 2 * 44100, n = 4 * 44100;
    const char* names[8] = {"none", "Mush", "Clock", "Mush+Clock", "Memory", "Mush+Memory", "Clock+Memory", "all"};
    bool differ = true, sane = true;
    for (int m = 0; m < 8; m++) {
        std::printf("    %-13s level %6.1f dB   220 Hz %6.1f   1.5 kHz %6.1f   3 kHz+ rest %6.1f\n", names[m], db(rms(out[m], from, n)),
                    db(mag(out[m], from, 32768, 220)), db(mag(out[m], from, 32768, 1500)), db(thdn(out[m], from, 32768, 220, nullptr)));
        if (rms(out[m], from, n) < .05 || peakOf(out[m]) > 1.2) sane = false;
        for (int k = 0; k < m; k++) { Buf d(out[m].size()); for (size_t i = 0; i < d.size(); i++) d[i] = out[m][i] - out[k][i]; if (rms(d, from, n) < .03) differ = false; }
    }
    check(sane, "all eight combinations usable (audible, bounded)");
    check(differ, "all eight differ from each other");
}

static void sync()
{
    std::printf("tempo: 1/8 note echo of a click, rendered through the plugin\n");
    for (double bpm : {80.0, 120.0, 160.0}) for (int transport = 0; transport < 2; transport++) {
        std::unique_ptr<Karaokez> p(new Karaokez); p->prepare(44100, 64);
        p->set(pTimeSync, 1); p->set(pTime, 100.f * 7 / 15); p->set(pMix, 100); p->set(pFeedback, 0); p->set(pPlace, 2);
        float a[64], b[64], c[64], d[64]; const float* in[2] = {a, b}; float* outs[2] = {c, d};
        Buf y; const int click = 44100;
        for (int at = 0; at < 3 * 44100; at += 64) {
            for (int i = 0; i < 64; i++) { const int k = at + i - click; a[i] = b[i] = k >= 0 && k < 200 ? .7f * float(std::sin(kTau2 * 900 * k / 44100.0)) : 0.f; }
            mpc::ProcessContext ctx{};
            ctx.inputs = in; ctx.outputs = outs; ctx.numInputs = ctx.numOutputs = 2; ctx.numFrames = 64; ctx.sampleRate = 44100;
            ctx.transport.valid = transport == 1; ctx.transport.tempoValid = transport == 1; ctx.transport.bpm = bpm;
            ctx.transport.playing = transport == 1; ctx.transport.ppqValid = transport == 1; ctx.transport.ppqPos = at / 44100.0 * bpm / 60.0;
            p->process(ctx);
            y.insert(y.end(), c, c + 64);
        }
        const double want = 30000.0 / (transport ? bpm : 120.0);
        const double got = onset(y, click, .08f) / 44.1;
        std::printf("    %3.0f bpm %-18s want %6.1f ms  got %6.1f ms\n", bpm, transport ? "MPC transport" : "no transport (120)", want, got);
        check(std::fabs(got - want) < 6, "on the note");
    }
}

static void clicks()
{
    std::printf("click test: every parameter stepped on a quiet sine (second difference over the median around it)\n");
    std::unique_ptr<Karaokez> probe(new Karaokez);
    int bad = 0; double worstAll = 0, worstStill = 0; int tested = 0;
    for (int sounding = 0; sounding < 2; sounding++) for (int idx = 0; idx < probe->numParams(); idx++) {
        std::unique_ptr<Karaokez> p(new Karaokez); p->prepare(44100, 64);
        p->set(pMix, sounding ? 60.f : 0.f); p->set(pFeedback, sounding ? 40.f : 0.f); p->set(pTime, timeKnob(220));
        if (idx >= bPin && idx < bBend) p->set(bBend, 1);
        if (idx == pRate || idx == pShape || idx == pWave || idx == pTarget || idx == pLfoSync) p->set(pDepth, 20);
        if (idx >= pGate1 && idx <= pGate3) p->set(pMush + (idx - pGate1), 1);
        const mpc::Param q = p->param(idx);
        const float vals[] = {q.max, q.min, q.def, (q.min + q.max) * .5f, q.max, q.def};
        const float start = p->get(idx);
        // worst lone step in a run; hold < 0 steps the parameter, else it stands at that value
        double amp = 0, slope = 0;     // the largest second and first differences of the last run
        auto render = [&](float hold, int* at_) {
            std::unique_ptr<Karaokez> o(new Karaokez); o->prepare(44100, 64);
            for (int i = 0; i < o->numParams(); i++) o->set(i, p->get(i));
            if (hold > -1e8f) o->set(idx, hold);
            float a[64], c[64], d[64]; const float* in[2] = {a, a}; float* outs[2] = {c, d};
            Buf y; int step = 0;
            for (int at = 0; at < 11000 * 8; at += 64) {
                if (at / 11000 != step) { step = at / 11000; if (hold <= -1e8f && step >= 2) o->set(idx, vals[(step - 2) % 6]); }
                for (int i = 0; i < 64; i++) a[i] = .08f * float(std::sin(kTau2 * 180 * (at + i) / 44100.0));
                mpc::ProcessContext ctx{};
                ctx.inputs = in; ctx.outputs = outs; ctx.numInputs = ctx.numOutputs = 2; ctx.numFrames = 64; ctx.sampleRate = 44100;
                o->process(ctx);
                y.insert(y.end(), c, c + 64);
            }
            if (at_ && std::getenv("DUMP") && o->param(idx).name == std::getenv("DUMP") && sounding) { FILE* f = std::fopen("build/dump.f32", "wb"); std::fwrite(y.data(), 4, y.size(), f); std::fclose(f); }
            Buf dd(y.size(), 0); for (size_t i = 2; i < y.size(); i++) dd[i] = std::fabs(y[i] - 2 * y[i - 1] + y[i - 2]);
            amp = slope = 0; for (size_t i = 21000; i < y.size(); i++) { amp = std::max(amp, double(dd[i])); slope = std::max(slope, double(std::fabs(y[i] - y[i - 1]))); }
            double worst = 0;
            for (size_t i = 21000; i + 221 < y.size(); i++) {
                if (dd[i] <= .0006f) continue;
                std::vector<float> w(dd.begin() + long(i) - 220, dd.begin() + long(i) + 220);
                std::nth_element(w.begin(), w.begin() + 220, w.end());
                const double r = dd[i] / std::max(1e-7f, w[220]);
                if (r > worst) { worst = r; if (at_) *at_ = int(i); }
            }
            return worst;
        };
        int where = 0;
        const double worst = render(-1e9f, &where);
        const double stepAmp = amp, stepSlope = slope;
        tested++;
        if (worst > 6) {
            // the chip's own grain has lone steps of its own: compare with the same settings standing still
            double still = render(start, nullptr), stillAmp = amp;
            for (float v : {q.max, q.min, q.def, (q.min + q.max) * .5f}) { still = std::max(still, render(v, nullptr)); stillAmp = std::max(stillAmp, amp); }
            if (worst > std::max(6.0, still * 1.2)) {
                // Time is the one control that may be brighter than anything standing still: it plays the memory back faster.
                // The integrator cannot move more than the slew rate in a sample, so that is what it is held to.
                const bool click = q.name == "Time" ? stepSlope > kk::kSlew / kSr : stepAmp > stillAmp * 1.3;
                if (click) bad++;
                std::printf("    %-12s %-9s ratio %.1f (standing %.1f), largest second difference %.4f (standing %.4f)%s\n", q.name.c_str(), sounding ? "sounding" : "idle", worst, still, stepAmp, stillAmp, click ? "  CLICK" : "");
                if (q.name == "Time") std::printf("      Time: largest move in one sample %.4f, the chip's slew allows %.4f\n", stepSlope, kk::kSlew / kSr);
            }
            if (still > worstStill) worstStill = still;
        }
        worstAll = std::max(worstAll, worst);
    }
    std::printf("    %d cases, worst ratio %.1f (worst standing still %.1f)\n", tested, worstAll, worstStill);
    check(bad == 0, "no step: nothing over the median limit is also larger than what the same settings do standing still");
}

static void softStarts()
{
    std::printf("soft starts: fades of 5 to 300 ms into the echo\n");
    double worst = 0;
    for (float ms : {5.f, 30.f, 100.f, 300.f}) {
        Rig g; g.s.time = .2f; g.s.mix = .5f; g.s.feedback = .5f;
        g.run(.5f, quiet()); const int t0 = g.t;
        g.run(1.5f, [=](int i) { const float k = (i - t0) / (ms * 44.1f); return .3f * kk::clampf(k, 0, 1) * float(std::sin(kTau2 * 200 * i / 44100.0)); });
        double d = 0; for (size_t i = 2; i < g.l.size(); i++) d = std::max(d, double(std::fabs(g.l[i] - 2 * g.l[i - 1] + g.l[i - 2])));
        worst = std::max(worst, d);
    }
    std::printf("    largest second difference %.4f\n", worst);
    check(worst < .05, "nothing snaps in");
}

static void cpu()
{
    std::printf("CPU (share of one PC core, best of 5)\n");
    struct C { const char* name; float ms; int stereo; bool all; };
    for (C c : {C{"default, mono, 300 ms", 300, 0, false}, C{"mono, 30 ms (fastest clock)", 30, 0, false}, C{"stereo, 300 ms, all on", 300, 1, true}, C{"stereo, 30 ms, all on", 30, 1, true}}) {
        double best = 1e9;
        for (int k = 0; k < 5; k++) {
            Rig g; g.s.time = c.ms * .001f; g.s.feedback = .8f; g.s.stereo = float(c.stereo); g.s.place = 1;
            if (c.all) { g.s.mush = g.s.clock = g.s.fault = true; g.s.depth = .5f; g.s.target = 2; }
            g.l.reserve(44100 * 3); g.r.reserve(44100 * 3);
            const auto t0 = std::chrono::steady_clock::now();
            g.run(2, sine(220, .3f));
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 2 * 100);
        }
        std::printf("    %-30s %.2f %%\n", c.name, best);
        if (!c.all || c.ms > 100) check(best < 2.0, "under 2 %");
        else check(best < 3.0, "worst case under 3 %");
    }
}

static void plugin()
{
    std::printf("plugin: programs and state\n");
    std::unique_ptr<Karaokez> p(new Karaokez); p->prepare(44100, 128);
    float a[128], c[128], d[128]; const float* in[2] = {a, a}; float* outs[2] = {c, d};
    double hi = 0, lo = 1e9; bool fine = true; int k0 = 0;
    for (int k = 0; k < p->numPrograms(); k++) {
        p->setProgram(k);
        double pk = 0, sum = 0; int n = 0;
        for (int at = 0; at < 3 * 44100; at += 128) {
            for (int i = 0; i < 128; i++) { const int t = at + i; a[i] = t < 44100 ? .3f * float(std::sin(kTau2 * 220 * t / 44100.0)) : 0.f; }
            mpc::ProcessContext ctx{};
            ctx.inputs = in; ctx.outputs = outs; ctx.numInputs = ctx.numOutputs = 2; ctx.numFrames = 128; ctx.sampleRate = 44100;
            p->process(ctx);
            for (int i = 0; i < 128; i++) { if (!std::isfinite(c[i])) fine = false; pk = std::max(pk, double(std::fabs(c[i]))); if (at > 44100) { sum += double(c[i]) * c[i]; n++; } }
        }
        hi = std::max(hi, pk); const double tail = std::sqrt(sum / n); if (tail < lo) { lo = tail; k0 = k; }
    }
    std::printf("    %d programs, highest peak %.2f, quietest echo %.1f dB (program %d)\n", p->numPrograms(), hi, db(lo), k0);
    check(p->numPrograms() >= 28 && fine && hi < 1.3, "28 or more, all bounded");
    check(p->numParams() == kCount, "parameter count matches the list");
}

// ---- the first repeat of a short hit, against the dry hit ------------------------------------------------------------
struct Repeat { double peak, rms; };                 // dB against the dry hit
static float hit(int i) { if (i < 0 || i >= 2646) return 0.f; const double t = i / 44100.0; return float(.5 * std::sin(kTau2 * 300 * t) * std::exp(-t / .012) * std::min(1.0, t * 1000)); }
static double loudest50(const Buf& x, int from, int to)
{
    double best = 0;
    for (int at = from; at < to && at + 2205 <= int(x.size()); at += 50) best = std::max(best, rms(x, at, 2205));
    return best;
}
static Repeat firstRepeat(Karaokez& p, int start = 11025)
{
    p.prepare(44100, 128);
    const int total = start + 44100 * 5;
    const float mix = p.get(pMix) * .01f, dry = mix <= .5f ? 1.f : 2.f * (1.f - mix), level = std::pow(10.f, p.get(pLevel) * .05f);
    Buf wet(static_cast<size_t>(total), 0.f), in(static_cast<size_t>(total), 0.f);
    float a[128], c[128], d[128]; const float* ins[2] = {a, a}; float* outs[2] = {c, d};
    for (int at = 0; at + 128 <= total; at += 128) {
        for (int i = 0; i < 128; i++) a[i] = in[size_t(at + i)] = hit(at + i - start);
        mpc::ProcessContext ctx{};
        ctx.inputs = ins; ctx.outputs = outs; ctx.numInputs = ctx.numOutputs = 2; ctx.numFrames = 128; ctx.sampleRate = 44100;
        p.process(ctx);
        for (int i = 0; i < 128; i++) wet[size_t(at + i)] = c[i] - level * dry * a[i];      // what is left is the echo
    }
    const float T = p.askedTime() * 44100.f;
    const bool moving = p.get(pDepth) > 0 || p.getBool(bBend);           // the repeat may come early or late
    const int from = start + int((moving ? .45f : .7f) * T), to = start + int((moving ? 1.75f : 1.6f) * T);
    double pk = 0; for (int i = from; i < to && i < total; i++) pk = std::max(pk, double(std::fabs(wet[size_t(i)])));
    Buf dryHit(in.begin() + start, in.begin() + start + 4410);
    return Repeat{db(pk / peakOf(dryHit)), db(loudest50(wet, from, to) / loudest50(dryHit, 0, 1))};
}
static void echoLevel()
{
    std::printf("first repeat of a short hit against the dry hit (Init, 300 ms, filter fully open)\n");
    std::unique_ptr<Karaokez> p(new Karaokez);
    auto at = [&](float mix) { p->setProgram(0); p->set(pCutoff, 100); p->set(pMix, mix); return firstRepeat(*p); };
    struct W { float mix; double want; };
    for (W w : {W{25, -12}, W{40, -8}, W{50, -6}, W{100, 0}}) {
        const Repeat r = at(w.mix);
        std::printf("    Mix %3.0f: peak %+6.1f dB, 50 ms RMS %+6.1f dB (want %+.0f)\n", w.mix, r.peak, r.rms, w.want);
        check(std::fabs(r.peak - w.want) <= 1.0 && std::fabs(r.rms - w.want) <= 1.0, "within 1 dB");
    }
    double last = -200, lo = 99, hi = -99; bool rising = true;
    for (int m = 5; m <= 100; m += 5) {
        const Repeat r = at(float(m));
        rising = rising && r.rms > last; last = r.rms;
        const double off = r.rms - db(m * .01); lo = std::min(lo, off); hi = std::max(hi, off);
    }
    std::printf("    Mix 5..100 in steps of 5: off the straight law by %+.2f .. %+.2f dB\n", lo, hi);
    check(rising && hi - lo < 1.0, "rising all the way, no kink");
    std::printf("    every program, as saved (peak / 50 ms RMS; the loudest of four moments for the hit, as faults and the LFO come and go):\n");
    for (int k = 0; k < p->numPrograms(); k++) {
        p->setProgram(k);
        Repeat r{-200, -200};
        for (int start : {11025, 26460, 41895, 57330}) { p->setProgram(k); const Repeat x = firstRepeat(*p, start); if (x.rms > r.rms) r = x; }
        std::printf("      %-20s Mix %3.0f  %+6.1f / %+6.1f dB%s\n", std::string(p->programName(k)).c_str(), p->get(pMix), r.peak, r.rms, r.rms < -14 ? "   under -14" : "");
    }
}

int main(int argc, char** argv)
{
    const std::string only = argc > 1 ? argv[1] : "";
    auto want = [&](const char* n) { return only.empty() || only == n; };
    if (want("times")) times();
    if (want("thd")) thdTable();
    if (want("alias")) aliasing();
    if (want("dry")) dry();
    if (want("feedback")) feedback();
    if (want("extremes")) extremes();
    if (want("bend")) bending();
    if (want("crush")) crush();
    if (want("sync")) sync();
    if (want("clicks")) clicks();
    if (want("soft")) softStarts();
    if (want("cpu")) cpu();
    if (want("plugin")) plugin();
    if (want("echo")) echoLevel();
    std::printf("%s: %d failed\n", only.empty() ? "all" : only.c_str(), fails);
    return fails ? 1 : 0;
}
