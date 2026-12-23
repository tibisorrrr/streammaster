#pragma once
// ITU-R BS.1770-4 loudness meter (K-weighting, 400 ms momentary, 3 s short-term, gated integrated)
// plus a 4x true-peak estimate and the slow auto-gain controller. No JUCE, no allocation after prepare(),
// so it is real-time safe and can be unit-tested on any machine.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace sm
{
constexpr float kSilenceDb = -120.f;
constexpr float kTruePeakMarginDb = 0.7f; // the limiter sees sample peaks; this leaves room for inter-sample peaks

struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    double process (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void clear() { z1 = z2 = 0; }
};

// RBJ shelf filters for the tone controls (computed without allocating)
inline Biquad makeShelf (bool high, double sr, double freq, double gainDb)
{
    const double A = std::pow (10.0, gainDb / 40.0), w0 = 2.0 * 3.14159265358979323846 * freq / sr;
    const double cs = std::cos (w0), sn = std::sin (w0), S = 0.9, alpha = sn / 2.0 * std::sqrt ((A + 1.0 / A) * (1.0 / S - 1.0) + 2.0);
    const double tA = 2.0 * std::sqrt (A) * alpha;
    double b0, b1, b2, a0, a1, a2;
    if (! high)
    {
        b0 = A * ((A + 1) - (A - 1) * cs + tA);
        b1 = 2 * A * ((A - 1) - (A + 1) * cs);
        b2 = A * ((A + 1) - (A - 1) * cs - tA);
        a0 = (A + 1) + (A - 1) * cs + tA;
        a1 = -2 * ((A - 1) + (A + 1) * cs);
        a2 = (A + 1) + (A - 1) * cs - tA;
    }
    else
    {
        b0 = A * ((A + 1) + (A - 1) * cs + tA);
        b1 = -2 * A * ((A - 1) + (A + 1) * cs);
        b2 = A * ((A + 1) + (A - 1) * cs - tA);
        a0 = (A + 1) - (A - 1) * cs + tA;
        a1 = 2 * ((A - 1) - (A + 1) * cs);
        a2 = (A + 1) - (A - 1) * cs - tA;
    }
    Biquad q;
    q.b0 = b0 / a0; q.b1 = b1 / a0; q.b2 = b2 / a0; q.a1 = a1 / a0; q.a2 = a2 / a0;
    return q;
}

class LoudnessMeter
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        // stage 1: high shelf (+4 dB), stage 2: high pass (RLB), coefficients as in BS.1770 / pyloudnorm
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (3.14159265358979323846 * f0 / sr), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
            shelf.b1 = 2.0 * (K * K - Vh) / a0;
            shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
            shelf.a1 = 2.0 * (K * K - 1.0) / a0;
            shelf.a2 = (1.0 - K / Q + K * K) / a0;
        }
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (3.14159265358979323846 * f0 / sr);
            const double a0 = 1.0 + K / Q + K * K;
            hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
            hp.a1 = 2.0 * (K * K - 1.0) / a0;
            hp.a2 = (1.0 - K / Q + K * K) / a0;
        }
        subLen = std::max (1, (int) std::lround (sr * 0.1));
        // true-peak interpolation kernels (12 taps, 4x)
        for (int p = 0; p < 3; ++p)
            for (int k = 0; k < 12; ++k)
            {
                const double d = 5.0 + (p + 1) * 0.25 - k;
                const double sinc = std::abs (d) < 1e-9 ? 1.0 : std::sin (3.14159265358979323846 * d) / (3.14159265358979323846 * d);
                const double w = std::abs (d) < 6.0 ? 0.5 * (1.0 + std::cos (3.14159265358979323846 * d / 6.0)) : 0.0;
                kernel[(size_t) p][(size_t) k] = (float) (sinc * w);
            }
        reset();
    }

    void reset()
    {
        shelf.clear();
        hp.clear();
        shelfR = shelf; hpR = hp;
        shelfR.clear(); hpR.clear();
        for (auto& h : hist) h.fill (0.f);
        resetIntegrated();
        ring.fill (0.0);
        ringCount = ringPos = 0;
        subAcc = 0.0;
        subCount = 0;
        momentary.store (kSilenceDb);
        shortTerm.store (kSilenceDb);
        tpLin.store (0.f);
    }

    void resetIntegrated()
    {
        bins.fill (0);
        binEnergy.fill (0.0);
        integrated.store (kSilenceDb);
    }

    void process (const float* L, const float* R, int n)
    {
        float tpBlock = 0.f;
        for (int i = 0; i < n; ++i)
        {
            const double l = hp.process (shelf.process ((double) L[i]));
            const double r = hpR.process (shelfR.process ((double) R[i]));
            subAcc += l * l + r * r;
            if (++subCount >= subLen)
                finishSubBlock();

            // true peak (4x): sample peak plus 3 interpolated points per channel
            const float xs[2] = { L[i], R[i] };
            for (int c = 0; c < 2; ++c)
            {
                auto& h = hist[(size_t) c];
                for (size_t k = 0; k < 11; ++k) h[k] = h[k + 1];
                h[11] = xs[c];
                tpBlock = std::max (tpBlock, std::abs (h[5]));
                for (size_t p = 0; p < 3; ++p)
                {
                    float acc = 0.f;
                    for (size_t k = 0; k < 12; ++k) acc += h[k] * kernel[p][k];
                    tpBlock = std::max (tpBlock, std::abs (acc));
                }
            }
        }
        float cur = tpLin.load (std::memory_order_relaxed);
        while (tpBlock > cur && ! tpLin.compare_exchange_weak (cur, tpBlock)) {}
    }

    static float toDb (double energy) { return energy > 1e-12 ? (float) (-0.691 + 10.0 * std::log10 (energy)) : kSilenceDb; }

    std::atomic<float> momentary { kSilenceDb }, shortTerm { kSilenceDb }, integrated { kSilenceDb };
    std::atomic<float> tpLin { 0.f }; // UI reads with exchange(0)
    int blocksMeasured() const { return ringCount; }

private:
    void finishSubBlock()
    {
        const double e = subAcc / (double) subLen;
        subAcc = 0.0;
        subCount = 0;
        ring[(size_t) ringPos] = e;
        ringPos = (ringPos + 1) % kRing;
        ringCount = std::min (ringCount + 1, kRing);
        if (ringCount < 4)
            return;
        auto meanLast = [this] (int count)
        {
            double sum = 0.0;
            for (int k = 1; k <= count; ++k)
                sum += ring[(size_t) ((ringPos - k + kRing * 2) % kRing)];
            return sum / (double) count;
        };
        const double e400 = meanLast (4);
        momentary.store (toDb (e400));
        shortTerm.store (toDb (meanLast (std::min (ringCount, kRing))));

        const float lk = toDb (e400);
        if (lk > -70.f)
        {
            const int bin = std::min (kBins - 1, std::max (0, (int) std::lround ((lk + 70.f) * 10.f)));
            bins[(size_t) bin]++;
            binEnergy[(size_t) bin] += e400;
        }
        // gated integrated loudness: absolute gate already applied, now the relative gate (-10 LU)
        double sumE = 0.0;
        long cnt = 0;
        for (int b = 0; b < kBins; ++b) { sumE += binEnergy[(size_t) b]; cnt += bins[(size_t) b]; }
        if (cnt == 0) { integrated.store (kSilenceDb); return; }
        const float rel = toDb (sumE / (double) cnt) - 10.f;
        double sumG = 0.0;
        long cntG = 0;
        for (int b = 0; b < kBins; ++b)
            if ((float) b / 10.f - 70.f >= rel - 0.05f) { sumG += binEnergy[(size_t) b]; cntG += bins[(size_t) b]; }
        integrated.store (cntG > 0 ? toDb (sumG / (double) cntG) : kSilenceDb);
    }

    static constexpr int kRing = 30, kBins = 1001;
    double sr = 44100.0;
    int subLen = 4410, subCount = 0, ringPos = 0, ringCount = 0;
    double subAcc = 0.0;
    Biquad shelf, hp, shelfR, hpR;
    std::array<double, kRing> ring {};
    std::array<long, kBins> bins {};
    std::array<double, kBins> binEnergy {};
    std::array<std::array<float, 12>, 2> hist {};
    std::array<std::array<float, 12>, 3> kernel {};
};

// ---------------------------------------------------------------------------------------------
// Moves the extra gain in front of the limiter until the short-term loudness reaches the target.
enum class LoudMode { Auto = 0, Hold = 1, Manual = 2 };

struct AutoLoud
{
    float gainDb = 0.f;              // current extra gain
    static constexpr float kMin = -12.f, kMax = 20.f;
    static constexpr float kAimBelowDb = 0.25f;
    static constexpr float kMaxLimiterDb = 9.f; // never push the limiter harder than this

    // call once per audio block
    void update (LoudMode mode, float targetLufs, float momentaryLufs, float shortLufs, float limiterGrDb, double seconds)
    {
        if (mode == LoudMode::Manual) { gainDb = 0.f; return; }
        if (mode == LoudMode::Hold) return;
        if (momentaryLufs < -50.f || shortLufs < -50.f) return; // silence or very quiet: do not chase
        const float err = (targetLufs - kAimBelowDb) - shortLufs; // aim a little under the target so the final reading never lands above it
        float rate = std::max (-3.f, std::min (3.f, err * 0.6f)); // dB per second
        if (rate > 0.f && limiterGrDb > kMaxLimiterDb) rate = 0.f; // would only crush the sound further
        if (rate > 0.f && std::abs (err) < 0.15f) rate = 0.f;
        gainDb = std::max (kMin, std::min (kMax, gainDb + rate * (float) seconds));
    }
};
} // namespace sm
