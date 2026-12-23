// Closed loop test: mastering engine + loudness meter + auto gain on a synthetic trap loop.
#include <cmath>
#include <cstdio>
#include <vector>

#include "Loudness.h"
#include "MasterDSP.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (! (c)) { ++fails; std::printf ("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static float gen (int ch, long i, double sr, double level)
{
    const double t = std::fmod ((double) i / sr, 0.75), beat = std::fmod ((double) i / sr, 1.5);
    const double kick = std::sin (2 * 3.14159265 * (45 + 110 * std::exp (-t * 40)) * t) * std::exp (-t * 7);
    const double sub = beat < 0.75 ? 0.5 * std::sin (2 * 3.14159265 * 49 * (double) i / sr) * std::exp (-beat * 1.5) : 0.0;
    const double hat = ((((unsigned) i * 2654435761u) >> 9) & 1023) / 512.0 - 1.0;
    const double hatEnv = std::exp (-std::fmod ((double) i / sr, 0.1875) * 70);
    const double lead = 0.25 * std::sin (2 * 3.14159265 * (ch ? 441.0 : 440.0) * (double) i / sr) * (0.6 + 0.4 * std::sin (0.7 * (double) i / sr));
    return (float) (level * (0.7 * kick + sub + 0.12 * hat * hatEnv + lead));
}

static void run (double sr, double level, float targetLufs, float& integrated, float& tpDb, float& finalGain, bool& finite, float& grAvg)
{
    MasterEngine e;
    e.prepare (sr, 512);
    sm::LoudnessMeter meter;
    meter.prepare (sr);
    sm::AutoLoud autoLoud;
    MasterSettings s;
    s.level = 0.4f; s.glue = 0.4f; s.punch = 0.4f; s.clip = 0.3f; s.loud = 0.f;
    s.ceilingDb = -1.0f - sm::kTruePeakMarginDb; // same margin the plugin uses
    const int N = 512;
    std::vector<float> L (N), R (N);
    long idx = 0;
    finite = true;
    float tpMax = 0.f;
    double grSum = 0; long grN = 0;
    const long total = (long) (sr * 90);
    for (long done = 0; done < total; done += N)
    {
        for (int i = 0; i < N; ++i) { L[(size_t) i] = gen (0, idx, sr, level); R[(size_t) i] = gen (1, idx, sr, level); ++idx; }
        s.autoDb = autoLoud.gainDb;
        e.process (L.data(), R.data(), N, s);
        meter.process (L.data(), R.data(), N);
        for (int i = 0; i < N; ++i) if (! std::isfinite (L[(size_t) i]) || ! std::isfinite (R[(size_t) i])) finite = false;
        autoLoud.update (sm::LoudMode::Auto, targetLufs, meter.momentary.load(), meter.shortTerm.load(), e.grNow.load(), (double) N / sr);
        if (done > sr * 40) { tpMax = std::max (tpMax, meter.tpLin.exchange (0.f)); grSum += e.grNow.load(); ++grN; } else meter.tpLin.exchange (0.f);
        if (done == (long) (sr * 40)) meter.resetIntegrated(); // measure only after the controller has settled
    }
    integrated = meter.integrated.load();
    tpDb = 20.f * std::log10 (tpMax + 1e-9f);
    finalGain = autoLoud.gainDb;
    grAvg = (float) (grSum / (double) std::max (1L, grN));
}

int main()
{
    for (double sr : { 44100.0, 48000.0 })
        for (float target : { -14.f, -12.f, -10.f })
            for (double level : { 0.5, 0.9 })
            {
                float integ, tp, gain, gr; bool fin;
                run (sr, level, target, integ, tp, gain, fin, gr);
                std::printf ("sr %5.0f in-level %.1f target %5.1f -> integrated %6.2f LUFS, true peak %5.2f dBTP, auto gain %5.1f dB, avg limiter GR %4.1f dB\n", sr, level, target, integ, tp, gain, gr);
                CHECK (fin);
                CHECK (std::abs (integ - target) < 0.8f);
                CHECK (integ <= target + 0.1f); // never louder than the target, so YouTube never turns it down by more than asked
                CHECK (tp < -0.9f);
            }
    std::printf ("ChainTests: %d checks, %d failures\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
