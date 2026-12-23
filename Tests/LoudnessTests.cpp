#include <cmath>
#include <cstdio>
#include <vector>

#include "Loudness.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (! (c)) { ++fails; std::printf ("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) do { ++checks; if (std::abs ((a) - (b)) > (tol)) { ++fails; std::printf ("FAIL line %d: %s = %f, expected %f +-%f\n", __LINE__, #a, (double) (a), (double) (b), (double) (tol)); } } while (0)

static void tone (sm::LoudnessMeter& m, double sr, double f, double dbfs, double seconds, double phase = 0.0)
{
    const int n = (int) (sr * seconds);
    std::vector<float> x ((size_t) n);
    const double a = std::pow (10.0, dbfs / 20.0);
    for (int i = 0; i < n; ++i) x[(size_t) i] = (float) (a * std::sin (2.0 * 3.14159265358979 * f * i / sr + phase));
    for (int off = 0; off < n; off += 480)
    {
        const int len = std::min (480, n - off);
        m.process (x.data() + off, x.data() + off, len);
    }
}

int main()
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        sm::LoudnessMeter m;
        m.prepare (sr);
        tone (m, sr, 1000.0, -20.0, 12.0);
        // a stereo 1 kHz sine at -20 dBFS reads -20 LUFS (within 0.1 dB)
        NEAR (m.momentary.load(), -20.0f, 0.1f);
        NEAR (m.shortTerm.load(), -20.0f, 0.1f);
        NEAR (m.integrated.load(), -20.0f, 0.1f);
        // silence is gated out of the integrated value
        std::vector<float> z (4800, 0.f);
        for (int i = 0; i < (int) (sr * 10 / 4800); ++i) m.process (z.data(), z.data(), 4800);
        NEAR (m.integrated.load(), -20.0f, 0.1f);
        CHECK (m.momentary.load() < -60.f);
        // quiet part (-40) is removed by the relative gate
        tone (m, sr, 1000.0, -40.0, 10.0);
        NEAR (m.integrated.load(), -20.0f, 0.2f);
        // louder part moves it up
        tone (m, sr, 1000.0, -10.0, 20.0);
        CHECK (m.integrated.load() > -16.f && m.integrated.load() < -9.f);
        m.resetIntegrated();
        CHECK (m.integrated.load() < -100.f);
        // K-weighting: 100 Hz reads lower than 1 kHz, 8 kHz reads higher (shelf)
        sm::LoudnessMeter a, b, c;
        a.prepare (sr); b.prepare (sr); c.prepare (sr);
        tone (a, sr, 100.0, -20.0, 6.0); tone (b, sr, 1000.0, -20.0, 6.0); tone (c, sr, 8000.0, -20.0, 6.0);
        CHECK (a.shortTerm.load() < b.shortTerm.load() - 0.3f);
        CHECK (c.shortTerm.load() > b.shortTerm.load() + 2.0f);
        // true peak: fs/4 sine with 45 degree phase has samples of 0.707 A but true peak A
        sm::LoudnessMeter t;
        t.prepare (sr);
        tone (t, sr, sr / 4.0, -0.915, 1.0, 3.14159265358979 / 4.0); // A = 0.9
        const float tp = t.tpLin.load();
        CHECK (tp > 0.85f && tp < 0.95f);
        const float samplePeak = 0.9f * 0.7071f;
        CHECK (tp > samplePeak * 1.2f);
    }
    // gating example: 3 s loud, 3 s medium, integrated lies between
    {
        sm::LoudnessMeter m;
        m.prepare (48000.0);
        tone (m, 48000.0, 1000.0, -14.0, 6.0);
        tone (m, 48000.0, 1000.0, -18.0, 6.0);
        const float i = m.integrated.load();
        CHECK (i < -14.f && i > -18.f);
    }
    // controller
    {
        sm::AutoLoud a;
        a.update (sm::LoudMode::Auto, -10.f, -20.f, -20.f, 0.f, 1.0);
        CHECK (a.gainDb > 0.f && a.gainDb <= 3.f);
        float g = a.gainDb;
        a.update (sm::LoudMode::Hold, -10.f, -20.f, -20.f, 0.f, 1.0);
        CHECK (a.gainDb == g);
        a.update (sm::LoudMode::Auto, -10.f, -60.f, -60.f, 0.f, 1.0); // silence: no chase
        CHECK (a.gainDb == g);
        a.update (sm::LoudMode::Auto, -10.f, -12.f, -12.f, 12.f, 1.0); // limiter too hard: no increase
        CHECK (a.gainDb == g);
        for (int i = 0; i < 100; ++i) a.update (sm::LoudMode::Auto, -10.f, -3.f, -3.f, 0.f, 1.0); // too loud: goes down to the floor
        CHECK (a.gainDb == sm::AutoLoud::kMin);
        a.update (sm::LoudMode::Manual, -10.f, -20.f, -20.f, 0.f, 1.0);
        CHECK (a.gainDb == 0.f);
    }
    // shelf filters: boost and cut at the right place
    {
        auto gainAt = [] (sm::Biquad q, double f, double sr)
        {
            double peak = 0;
            for (int i = 0; i < 20000; ++i)
            {
                const double y = q.process (std::sin (2 * 3.14159265358979 * f * i / sr));
                if (i > 10000) peak = std::max (peak, std::abs (y));
            }
            return 20 * std::log10 (peak);
        };
        NEAR (gainAt (sm::makeShelf (false, 48000, 100, 6), 20, 48000), 6.0, 0.7);
        NEAR (gainAt (sm::makeShelf (false, 48000, 100, 6), 5000, 48000), 0.0, 0.2);
        NEAR (gainAt (sm::makeShelf (true, 48000, 10000, -4), 18000, 48000), -4.0, 0.7);
        NEAR (gainAt (sm::makeShelf (true, 48000, 10000, -4), 200, 48000), 0.0, 0.2);
    }
    std::printf ("LoudnessTests: %d checks, %d failures\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
