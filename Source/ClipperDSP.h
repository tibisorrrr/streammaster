#pragma once
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

// All user settings in real units, read once per block
struct ClipSettings
{
    float inputDb = 0.f, driveDb = 0.f, thresholdDb = -6.f;
    int curve = 0;                 // 0..7, see curveNames()
    float softness = 1.f;          // 0 = hard clip, 1 = full soft curve
    float asym = 0.f;              // -1..1 bias (adds even harmonics)
    float preHp = 20.f, preLp = 20000.f;
    float toneDb = 0.f, postLp = 20000.f;
    float lowFreq = 120.f, lowAmount = 0.f;   // bass protect: share of lows that bypass the clipper
    int mode = 0;                  // 0 stereo, 1 mid/side
    float midDb = 0.f, sideDb = 0.f, width = 1.f;
    float ceilingDb = -0.1f, outputDb = 0.f, mix = 1.f;
    bool autoGain = false, delta = false, dcBlock = true, bypass = false;
    int oversample = 0;            // 0 = off, 1..4 = 2x..16x
};

inline const char* const* curveNames()
{
    static const char* n[8] = { "Tanh", "Arctan", "Cubic", "Sine", "Algebraic", "Exponential", "Quintic", "Hard" };
    return n;
}

class ClipperEngine
{
public:
    static constexpr int kMaxOs = 4;

    // --- transfer curves. All have slope 1 at zero and saturate at +-1 -------------
    static float softCurve (int curve, float v)
    {
        switch (curve)
        {
            case 0: return std::tanh (v);
            case 1: return 0.63661977f * std::atan (1.57079633f * v);
            case 2: { const float c = juce::jlimit (-1.f, 1.f, v / 1.5f); return 1.5f * (c - c * c * c / 3.f); }
            case 3: { const float c = juce::jlimit (-1.f, 1.f, v / 1.57079633f); return std::sin (1.57079633f * c); }
            case 4: return v / std::sqrt (1.f + v * v);
            case 5: return v >= 0.f ? 1.f - std::exp (-v) : -(1.f - std::exp (v));
            case 6: { const float u = juce::jlimit (-1.f, 1.f, v / 1.875f); const float u3 = u * u * u; return (15.f * u - 10.f * u3 + 3.f * u3 * u * u) * 0.125f; }
            default: return juce::jlimit (-1.f, 1.f, v);
        }
    }

    static float shape (int curve, float v, float softness)
    {
        const float hard = juce::jlimit (-1.f, 1.f, v);
        return hard + (softCurve (curve, v) - hard) * softness;
    }

    // --- setup --------------------------------------------------------------------
    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        maxBlockSize = juce::jmax (1, maxBlock);
        juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlockSize, 2 };

        latencyFor[0] = 0;
        for (int i = 1; i <= kMaxOs; ++i)
        {
            ov[(size_t) i] = std::make_unique<juce::dsp::Oversampling<float>> (2, (size_t) i,
                                                                               juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
            ov[(size_t) i]->initProcessing ((size_t) maxBlockSize);
            latencyFor[(size_t) i] = (int) std::lround (ov[(size_t) i]->getLatencyInSamples());
        }

        for (auto* d : { &dryDelay, &lowDelay })
        {
            d->setMaximumDelayInSamples (4096);
            d->prepare (spec);
        }
        for (auto* f : { &preHp, &preLp, &postLp, &toneLp })
        {
            f->prepare (spec);
            f->reset();
        }
        preHp.setType (juce::dsp::StateVariableTPTFilterType::highpass);
        preLp.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        postLp.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        toneLp.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        toneLp.setCutoffFrequency (650.f);
        for (auto* f : { &preHp, &preLp, &postLp, &toneLp })
            f->setResonance (0.7071f);
        lr.prepare (spec);
        lr.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
        lr.reset();

        for (int c = 0; c < 2; ++c)
        {
            work[(size_t) c].assign ((size_t) maxBlockSize, 0.f);
            dry[(size_t) c].assign ((size_t) maxBlockSize, 0.f);
            lowPath[(size_t) c].assign ((size_t) maxBlockSize, 0.f);
            dcX[(size_t) c] = dcY[(size_t) c] = 0.f;
        }
        thrArr.assign ((size_t) maxBlockSize, 1.f);

        for (auto* s : { &sIn, &sMid, &sSide, &sOut, &sMix, &sWidth, &sThr })
            s->reset (sr, 0.02);
        smInit = false;
        curOs = -1;
        dcCoef = 1.f - juce::MathConstants<float>::twoPi * 5.f / (float) sr;
    }

    int getLatencySamples() const { return latency; }

    // --- processing ---------------------------------------------------------------
    void process (float* L, float* R, int numSamples, const ClipSettings& s)
    {
        int done = 0;
        while (done < numSamples)
        {
            const int len = juce::jmin (maxBlockSize, numSamples - done);
            processChunk (L + done, R + done, len, s);
            done += len;
        }
    }

    // meters (peak values, decayed by the UI)
    std::atomic<float> inPeak { 0.f }, outPeak { 0.f }, clipLevel { 0.f };

private:
    static float dbToGain (float db) { return std::pow (10.f, db * 0.05f); }

    static float ceilSoft (float x, float c)
    {
        const float k = 0.9f * c, ax = std::abs (x);
        if (ax <= k)
            return x;
        const float y = k + (c - k) * std::tanh ((ax - k) / (c - k));
        return x < 0.f ? -y : y;
    }

    void processChunk (float* L, float* R, int n, const ClipSettings& s)
    {
        float* io[2] = { L, R };
        const int os = juce::jlimit (0, kMaxOs, s.oversample);
        if (os != curOs)
        {
            curOs = os;
            if (os > 0)
                ov[(size_t) os]->reset();
            latency = latencyFor[(size_t) os];
            dryDelay.setDelay ((float) latency);
            lowDelay.setDelay ((float) latency);
        }

        // delayed dry copy, lined up with the (latent) wet path
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
            {
                dryDelay.pushSample (ch, io[ch][i]);
                dry[(size_t) ch][(size_t) i] = dryDelay.popSample (ch);
            }

        float pIn = 0.f;
        for (int i = 0; i < n; ++i)
            pIn = juce::jmax (pIn, std::abs (L[i]), std::abs (R[i]));
        inPeak.store (juce::jmax (pIn, inPeak.load() * 0.9f));

        if (s.bypass)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                    io[ch][i] = dry[(size_t) ch][(size_t) i];
            outPeak.store (juce::jmax (pIn, outPeak.load() * 0.9f));
            return;
        }

        // targets
        const float thrLin = juce::jlimit (0.0316f, 1.f, dbToGain (s.thresholdDb));
        const float ceilLin = dbToGain (s.ceilingDb);
        const float trim = dbToGain (s.outputDb);
        const float tIn = dbToGain (s.inputDb + s.driveDb);
        const float tMid = dbToGain (s.midDb), tSide = dbToGain (s.sideDb);
        if (! smInit)
        {
            sIn.setCurrentAndTargetValue (tIn);
            sMid.setCurrentAndTargetValue (tMid);
            sSide.setCurrentAndTargetValue (tSide);
            sOut.setCurrentAndTargetValue (trim);
            sMix.setCurrentAndTargetValue (s.mix);
            sWidth.setCurrentAndTargetValue (s.width);
            sThr.setCurrentAndTargetValue (thrLin);
            smInit = true;
        }
        sIn.setTargetValue (tIn);
        sMid.setTargetValue (tMid);
        sSide.setTargetValue (tSide);
        sOut.setTargetValue (trim);
        sMix.setTargetValue (s.mix);
        sWidth.setTargetValue (s.width);
        sThr.setTargetValue (thrLin);

        const bool hpOn = s.preHp > 20.5f, lpOn = s.preLp < 19900.f, postOn = s.postLp < 19900.f;
        const bool toneOn = std::abs (s.toneDb) > 0.05f;
        const bool lowOn = s.lowAmount > 0.001f;
        const bool ms = s.mode == 1;
        const float maxF = (float) (0.45 * sr);
        if (hpOn)
            preHp.setCutoffFrequency (juce::jmin (s.preHp, maxF));
        if (lpOn)
            preLp.setCutoffFrequency (juce::jmin (s.preLp, maxF));
        if (postOn)
            postLp.setCutoffFrequency (juce::jmin (s.postLp, maxF));
        lr.setCutoffFrequency (juce::jlimit (20.f, maxF, s.lowFreq));
        const float gLow = dbToGain (-s.toneDb * 0.5f), gHigh = dbToGain (s.toneDb * 0.5f);
        const float lowAmt = juce::jlimit (0.f, 1.f, s.lowAmount);

        // ---- base-rate pre stage ------------------------------------------------
        float pV = 0.f;
        for (int i = 0; i < n; ++i)
        {
            const float g = sIn.getNextValue(), gm = sMid.getNextValue(), gs = sSide.getNextValue();
            const float thr = sThr.getNextValue();
            thrArr[(size_t) i] = thr;

            float x[2] = { L[i] * g, R[i] * g };
            for (int ch = 0; ch < 2; ++ch)
            {
                if (hpOn)
                    x[ch] = preHp.processSample (ch, x[ch]);
                if (lpOn)
                    x[ch] = preLp.processSample (ch, x[ch]);
            }
            if (ms)
            {
                const float m = (x[0] + x[1]) * 0.5f * gm, sd = (x[0] - x[1]) * 0.5f * gs;
                x[0] = m;
                x[1] = sd;
            }
            for (int ch = 0; ch < 2; ++ch)
            {
                float clipIn = x[ch], lowOut = 0.f;
                if (lowOn)
                {
                    float lo = 0.f, hi = 0.f;
                    lr.processSample (ch, x[ch], lo, hi);
                    clipIn = hi + (1.f - lowAmt) * lo;
                    lowOut = lowAmt * lo;
                }
                work[(size_t) ch][(size_t) i] = clipIn;
                lowPath[(size_t) ch][(size_t) i] = lowOut;
                pV = juce::jmax (pV, std::abs (clipIn) / thr);
            }
        }
        clipLevel.store (juce::jmax (pV, clipLevel.load() * 0.9f));

        // ---- the clipper itself (oversampled) -----------------------------------
        float* wp[2] = { work[0].data(), work[1].data() };
        juce::dsp::AudioBlock<float> blk (wp, 2, (size_t) n);
        const float bias = s.asym * 0.5f;
        const float offset = shape (s.curve, bias, s.softness);
        const int factor = 1 << os;

        auto clipBlock = [&] (juce::dsp::AudioBlock<float>& b)
        {
            const int total = (int) b.getNumSamples();
            for (int ch = 0; ch < 2; ++ch)
            {
                float* d = b.getChannelPointer ((size_t) ch);
                for (int j = 0; j < total; ++j)
                {
                    const float thr = thrArr[(size_t) (j / factor)];
                    const float v = d[j] / thr + bias;
                    d[j] = (shape (s.curve, v, s.softness) - offset) * thr;
                }
            }
        };

        if (os > 0)
        {
            auto up = ov[(size_t) os]->processSamplesUp (blk);
            clipBlock (up);
            ov[(size_t) os]->processSamplesDown (blk);
        }
        else
            clipBlock (blk);

        // ---- base-rate post stage -----------------------------------------------
        float pOut = 0.f;
        for (int i = 0; i < n; ++i)
        {
            float y[2];
            for (int ch = 0; ch < 2; ++ch)
            {
                lowDelay.pushSample (ch, lowPath[(size_t) ch][(size_t) i]);
                y[ch] = work[(size_t) ch][(size_t) i] + lowDelay.popSample (ch);
            }
            if (ms)
            {
                const float l = y[0] + y[1], r = y[0] - y[1];
                y[0] = l;
                y[1] = r;
            }

            const float w = sWidth.getNextValue(), mixv = sMix.getNextValue();
            const float outG = sOut.getNextValue() * (s.autoGain ? ceilLin / thrArr[(size_t) i] : 1.f);

            for (int ch = 0; ch < 2; ++ch)
            {
                float v = y[ch];
                if (s.dcBlock)
                {
                    const float o = v - dcX[(size_t) ch] + dcCoef * dcY[(size_t) ch];
                    dcX[(size_t) ch] = v;
                    dcY[(size_t) ch] = o;
                    v = o;
                }
                if (toneOn)
                {
                    const float lo = toneLp.processSample (ch, v);
                    v = lo * gLow + (v - lo) * gHigh;
                }
                if (postOn)
                    v = postLp.processSample (ch, v);
                y[ch] = v;
            }
            if (std::abs (w - 1.f) > 0.001f)
            {
                const float m = (y[0] + y[1]) * 0.5f, sd = (y[0] - y[1]) * 0.5f * w;
                y[0] = m + sd;
                y[1] = m - sd;
            }

            for (int ch = 0; ch < 2; ++ch)
            {
                const float wet = ceilSoft (y[ch] * outG, ceilLin);
                const float d = dry[(size_t) ch][(size_t) i];
                float out = s.delta ? (wet - d) : (d + (wet - d) * mixv);
                if (! std::isfinite (out))
                    out = 0.f;
                io[ch][i] = out;
                pOut = juce::jmax (pOut, std::abs (out));
            }
        }
        outPeak.store (juce::jmax (pOut, outPeak.load() * 0.9f));
    }

    double sr = 44100.0;
    int maxBlockSize = 512, latency = 0, curOs = -1;
    std::array<int, kMaxOs + 1> latencyFor {};
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, kMaxOs + 1> ov;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dryDelay { 4096 }, lowDelay { 4096 };
    juce::dsp::StateVariableTPTFilter<float> preHp, preLp, postLp, toneLp;
    juce::dsp::LinkwitzRileyFilter<float> lr;
    std::array<std::vector<float>, 2> work, dry, lowPath;
    std::vector<float> thrArr;
    juce::SmoothedValue<float> sIn, sMid, sSide, sOut, sMix, sWidth, sThr;
    bool smInit = false;
    float dcX[2] {}, dcY[2] {}, dcCoef = 0.999f;
};
