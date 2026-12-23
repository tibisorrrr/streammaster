#pragma once
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <array>
#include <vector>
#include "ClipperDSP.h"

// Mastering chain for hard trap beats:
//  input -> leveler -> 3 bands (transient shaper + compressor) -> glue bus compressor
//        -> soft clipper -> width / mono bass -> lookahead limiter -> output, parallel mix
struct MasterSettings
{
    float inputDb = 0.f, outputDb = 0.f, mix = 1.f;
    bool bypass = false;

    // macros 0..1
    float level = 0.4f, glue = 0.4f, punch = 0.4f, clip = 0.3f, loud = 0.45f;

    float lvlRange = 3.f, lvlTarget = -18.f; // leveler
    float sustain = 0.f;                     // transient shaper tail amount -1..1
    float xo1 = 120.f, xo2 = 3500.f;
    float thr[3] = { -16.f, -18.f, -20.f };
    float ratio[3] = { 3.f, 2.5f, 2.f };
    float gainDb[3] = { 0.f, 0.f, 0.f };

    float gRatio = 2.f, gAttack = 10.f, gRelease = 200.f, gSc = 90.f, gMix = 1.f;
    bool gAuto = true;

    float clipThr = -2.5f, clipSoft = 1.f, clipBass = 0.6f;
    int clipCurve = 0, os = 1; // os: 0 off, 1 2x, 2 4x, 3 8x

    float width = 1.f, bassMono = 90.f;
    float ceilingDb = -0.3f, limRel = 150.f;
    float autoDb = 0.f; // extra gain in front of the limiter, set by the loudness controller
};

class MasterEngine
{
public:
    static constexpr int kMaxChunk = 4096;

    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        chunk = juce::jlimit (1, kMaxChunk, maxBlock);
        clipper.prepare (sr, chunk);

        juce::dsp::ProcessSpec spec { sr, (juce::uint32) chunk, 2 };
        for (auto* f : { &x1, &x2, &xa })
        {
            f->prepare (spec);
            f->setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
            f->reset();
        }
        for (auto* f : { &scHp, &sideHp })
        {
            f->prepare (spec);
            f->setType (juce::dsp::StateVariableTPTFilterType::highpass);
            f->setResonance (0.7071f);
            f->reset();
        }

        look = juce::jmax (1, (int) std::lround (0.003 * sr));
        const size_t ringSize = (size_t) look + 1;
        rRing.assign (ringSize, 1.f);
        mmRing.assign (ringSize, 1.f);
        audRing[0].assign (ringSize, 0.f);
        audRing[1].assign (ringSize, 0.f);
        ringPos = 0;

        for (int c = 0; c < 2; ++c)
        {
            wk[(size_t) c].assign ((size_t) chunk, 0.f);
            dryRing[(size_t) c].assign (kDryRing, 0.f);
        }
        dryPos = 0;

        for (auto* s : { &sIn, &sOut, &sLoud, &sMix, &sWidth })
            s->reset (sr, 0.03);
        smInit = false;

        msE = 0.f;
        lvlDb = 0.f;
        for (int b = 0; b < 3; ++b)
            fastE[b] = slowE[b] = tsG[b] = bandGr[b] = 0.f;
        glueGr = 0.f;
        limState = 1.f;
    }

    int getLatencySamples() const { return look + clipper.getLatencySamples(); }

    // meters: audio thread keeps the max, the UI calls exchange (0)
    std::atomic<float> inPeak { 0.f }, outPeak { 0.f };
    std::atomic<float> grBand[3] { { 0.f }, { 0.f }, { 0.f } }; // dB reduction
    std::atomic<float> grGlue { 0.f }, grLimit { 0.f };
    std::atomic<float> levelDb { 0.f };
    std::atomic<float> grNow { 0.f }; // limiter reduction (dB) of the most recent chunk, never reset by the UI

    void process (float* L, float* R, int n, const MasterSettings& s)
    {
        int done = 0;
        while (done < n)
        {
            const int len = juce::jmin (chunk, n - done);
            processChunk (L + done, R + done, len, s);
            done += len;
        }
    }

    ClipperEngine clipper;

private:
    static constexpr size_t kDryRing = 32768;

    static float dbToGain (float db) { return std::exp (db * 0.11512925f); }
    static float gainToDb (float g) { return 8.685889f * std::log (juce::jmax (g, 1e-6f)); }
    float coefMs (float ms) const { return 1.f - std::exp (-1.f / (float) (sr * 0.001 * (double) juce::jmax (0.01f, ms))); }

    static float softKnee (float over, float knee, float slope)
    {
        if (2.f * over < -knee)
            return 0.f;
        if (2.f * over > knee)
            return slope * over;
        const float t = over + knee * 0.5f;
        return slope * t * t / (2.f * knee);
    }

    static void keepMax (std::atomic<float>& a, float v)
    {
        float cur = a.load (std::memory_order_relaxed);
        while (v > cur && ! a.compare_exchange_weak (cur, v)) {}
    }

    void processChunk (float* L, float* R, int n, const MasterSettings& s)
    {
        const float lin2 = 1.f;
        juce::ignoreUnused (lin2);

        // ---------- per-chunk setup --------------------------------------------------
        const float mixT = s.bypass ? 0.f : s.mix;
        if (! smInit)
        {
            sIn.setCurrentAndTargetValue (dbToGain (s.inputDb));
            sOut.setCurrentAndTargetValue (dbToGain (s.outputDb));
            sLoud.setCurrentAndTargetValue (dbToGain (s.loud * 14.f + s.autoDb));
            sMix.setCurrentAndTargetValue (mixT);
            sWidth.setCurrentAndTargetValue (s.width);
            smInit = true;
        }
        sIn.setTargetValue (dbToGain (s.inputDb));
        sOut.setTargetValue (dbToGain (s.outputDb));
        sLoud.setTargetValue (dbToGain (s.loud * 14.f + s.autoDb));
        sMix.setTargetValue (mixT);
        sWidth.setTargetValue (s.width);

        const float xo1 = juce::jlimit (40.f, 400.f, s.xo1);
        const float xo2 = juce::jlimit (xo1 * 2.f, 12000.f, s.xo2);
        x1.setCutoffFrequency (xo1);
        x2.setCutoffFrequency (xo2);
        xa.setCutoffFrequency (xo2);
        scHp.setCutoffFrequency (juce::jlimit (20.f, 400.f, s.gSc));
        sideHp.setCutoffFrequency (juce::jlimit (20.f, 400.f, s.bassMono));

        // leveler
        const float lvlA = coefMs (400.f), lvlC = coefMs (1500.f);
        const float lvlRange = s.lvlRange;

        // transient shaper (per band punch scaling; sustain only on mid/high)
        const float tsFastA = coefMs (1.f), tsFastR = coefMs (25.f), tsSlowA = coefMs (25.f), tsSlowR = coefMs (120.f);
        const float tsSm = coefMs (0.5f);
        const float punchAmt[3] = { s.punch * 0.5f, s.punch, s.punch * 0.9f };
        const float sustAmt[3] = { 0.f, s.sustain, s.sustain };

        // band compressors
        const float bAtt[3] = { coefMs (20.f), coefMs (8.f), coefMs (2.f) };
        const float bRel[3] = { coefMs (160.f), coefMs (90.f), coefMs (60.f) };
        float bSlope[3];
        for (int b = 0; b < 3; ++b)
        {
            const float r = 1.f + (juce::jmax (1.f, s.ratio[b]) - 1.f) * s.level;
            bSlope[b] = 1.f - 1.f / r;
        }

        // glue compressor
        const float gThr = -2.f - s.glue * 22.f;
        const float gRatio = 1.f + (juce::jmax (1.f, s.gRatio) - 1.f) * juce::jlimit (0.f, 1.f, s.glue * 5.f);
        const float gSlope = 1.f - 1.f / gRatio;
        const float gAtt = coefMs (s.gAttack);
        const float gRelSlow = coefMs (s.gRelease), gRelFast = coefMs (juce::jmin (60.f, s.gRelease));
        const float gMakeup = juce::jmax (0.f, (-6.f - gThr) * gSlope) * 0.35f;
        const float gMix = s.gMix;

        // limiter
        const float ceilLin = dbToGain (s.ceilingDb);
        const float limRelC = coefMs (s.limRel);

        // ---------- stage A: leveler, bands, glue -----------------------------------
        float pkIn = 0.f, maxBand[3] = { 0.f, 0.f, 0.f }, maxGlue = 0.f;
        auto* wl = wk[0].data();
        auto* wr = wk[1].data();

        for (int i = 0; i < n; ++i)
        {
            const size_t di = (dryPos + (size_t) i) & (kDryRing - 1);
            dryRing[0][di] = L[i];
            dryRing[1][di] = R[i];
            pkIn = juce::jmax (pkIn, std::abs (L[i]), std::abs (R[i]));

            const float g0 = sIn.getNextValue();
            float l = L[i] * g0, r = R[i] * g0;

            // leveler: slow RMS follower rides the level toward the target
            msE += (0.5f * (l * l + r * r) - msE) * lvlA;
            const float rmsDb = 4.342945f * std::log (msE + 1e-12f);
            if (lvlRange < 0.01f)
                lvlDb += (0.f - lvlDb) * lvlC;
            else if (rmsDb > -55.f)
                lvlDb += (juce::jlimit (-lvlRange, lvlRange, s.lvlTarget - rmsDb) - lvlDb) * lvlC;
            const float lg = dbToGain (lvlDb);
            l *= lg;
            r *= lg;

            // split into 3 bands (LR4); low band is all-passed to match the second crossover
            float lowL, lowR, restL, restR, midL, midR, hiL, hiR, apA, apB;
            x1.processSample (0, l, lowL, restL);
            x1.processSample (1, r, lowR, restR);
            x2.processSample (0, restL, midL, hiL);
            x2.processSample (1, restR, midR, hiR);
            xa.processSample (0, lowL, apA, apB);
            lowL = apA + apB;
            xa.processSample (1, lowR, apA, apB);
            lowR = apA + apB;

            float* bl[3] = { &lowL, &midL, &hiL };
            float* br[3] = { &lowR, &midR, &hiR };
            float sumL = 0.f, sumR = 0.f;

            for (int b = 0; b < 3; ++b)
            {
                float bl_ = *bl[b], br_ = *br[b];

                // transient shaper (stereo linked)
                const float a = juce::jmax (std::abs (bl_), std::abs (br_));
                fastE[b] += (a - fastE[b]) * (a > fastE[b] ? tsFastA : tsFastR);
                slowE[b] += (a - slowE[b]) * (a > slowE[b] ? tsSlowA : tsSlowR);
                const float d = juce::jlimit (-12.f, 12.f, gainToDb ((fastE[b] + 1e-5f) / (slowE[b] + 1e-5f)));
                float gdb = d > 0.f ? punchAmt[b] * 0.55f * d : sustAmt[b] * 0.4f * (-d);
                gdb = juce::jlimit (-9.f, 9.f, gdb);
                tsG[b] += (gdb - tsG[b]) * tsSm;
                const float tg = dbToGain (tsG[b]);
                bl_ *= tg;
                br_ *= tg;

                // compressor (stereo linked, soft knee)
                const float lvl = gainToDb (juce::jmax (std::abs (bl_), std::abs (br_)));
                const float grT = softKnee (lvl - s.thr[b], 6.f, bSlope[b]);
                bandGr[b] += (grT - bandGr[b]) * (grT > bandGr[b] ? bAtt[b] : bRel[b]);
                maxBand[b] = juce::jmax (maxBand[b], bandGr[b]);
                const float cg = dbToGain (-bandGr[b] + s.gainDb[b]);
                sumL += bl_ * cg;
                sumR += br_ * cg;
            }

            // glue bus compressor (sidechain high-passed so the 808 doesn't pump the mix)
            {
                const float sl = scHp.processSample (0, sumL), sr_ = scHp.processSample (1, sumR);
                const float lvl = gainToDb (juce::jmax (std::abs (sl), std::abs (sr_)));
                const float grT = softKnee (lvl - gThr, 8.f, gSlope);
                float relC = gRelSlow;
                if (s.gAuto)
                    relC = gRelFast + (gRelSlow - gRelFast) * juce::jlimit (0.f, 1.f, glueGr / 6.f);
                glueGr += (grT - glueGr) * (grT > glueGr ? gAtt : relC);
                maxGlue = juce::jmax (maxGlue, glueGr);
                const float gg = dbToGain (-glueGr + gMakeup);
                sumL = sumL * (1.f - gMix) + sumL * gg * gMix;
                sumR = sumR * (1.f - gMix) + sumR * gg * gMix;
            }

            wl[i] = sumL;
            wr[i] = sumR;
        }

        // ---------- stage B: soft clipper (oversampled) -----------------------------
        {
            ClipSettings c;
            c.driveDb = s.clip * 12.f;
            c.thresholdDb = s.clipThr;
            c.curve = s.clipCurve;
            c.softness = s.clipSoft;
            c.lowFreq = 120.f;
            c.lowAmount = s.clipBass;
            c.ceilingDb = 0.f;
            c.mix = juce::jmin (1.f, s.clip * 20.f);
            c.autoGain = false;
            c.dcBlock = true;
            c.oversample = juce::jlimit (0, 3, s.os);
            clipper.process (wl, wr, n, c);
        }

        // ---------- stage C: width, limiter, output, mix ----------------------------
        const int lat = juce::jlimit (0, (int) kDryRing - kMaxChunk - 8, getLatencySamples());
        float pkOut = 0.f, maxLim = 0.f;
        const size_t rs = rRing.size();

        for (int i = 0; i < n; ++i)
        {
            float l = wl[i], r = wr[i];

            // width + mono bass (side channel high-passed)
            const float m = (l + r) * 0.5f;
            float sd = (l - r) * 0.5f;
            sd = sideHp.processSample (0, sd) * sWidth.getNextValue();
            l = m + sd;
            r = m - sd;

            // lookahead limiter
            const float lg = sLoud.getNextValue();
            l *= lg;
            r *= lg;
            const float pk = juce::jmax (std::abs (l), std::abs (r));
            const float target = pk > ceilLin ? ceilLin / pk : 1.f;
            limState = juce::jmin (target, limState + (1.f - limState) * limRelC);

            rRing[ringPos] = limState;
            float mn = 1.f;
            for (size_t k = 0; k < rs; ++k)
                mn = juce::jmin (mn, rRing[k]);
            mmRing[ringPos] = mn;
            float sum = 0.f;
            for (size_t k = 0; k < rs; ++k)
                sum += mmRing[k];
            const float gl = sum / (float) rs;

            audRing[0][ringPos] = l;
            audRing[1][ringPos] = r;
            const size_t rd = (ringPos + 1) % rs;
            float ol = audRing[0][rd] * gl, orr = audRing[1][rd] * gl;
            ringPos = rd;
            ol = juce::jlimit (-ceilLin, ceilLin, ol);
            orr = juce::jlimit (-ceilLin, ceilLin, orr);
            maxLim = juce::jmax (maxLim, 1.f - gl);

            const float og = sOut.getNextValue();
            const float mx = sMix.getNextValue();
            const size_t di = (dryPos + (size_t) i + kDryRing - (size_t) lat) & (kDryRing - 1);
            L[i] = dryRing[0][di] * (1.f - mx) + ol * og * mx;
            R[i] = dryRing[1][di] * (1.f - mx) + orr * og * mx;
            pkOut = juce::jmax (pkOut, std::abs (L[i]), std::abs (R[i]));
        }
        dryPos = (dryPos + (size_t) n) & (kDryRing - 1);

        keepMax (inPeak, pkIn);
        keepMax (outPeak, pkOut);
        for (int b = 0; b < 3; ++b)
            keepMax (grBand[b], maxBand[b]);
        keepMax (grGlue, maxGlue);
        keepMax (grLimit, maxLim > 0.f ? -gainToDb (1.f - maxLim) : 0.f);
        levelDb.store (lvlDb);
        grNow.store (maxLim > 0.f ? -gainToDb (1.f - maxLim) : 0.f, std::memory_order_relaxed);
    }

    double sr = 44100.0;
    int chunk = 512, look = 144;
    bool smInit = false;

    juce::dsp::LinkwitzRileyFilter<float> x1, x2, xa;
    juce::dsp::StateVariableTPTFilter<float> scHp, sideHp;
    juce::SmoothedValue<float> sIn, sOut, sLoud, sMix, sWidth;

    std::array<std::vector<float>, 2> wk, dryRing;
    size_t dryPos = 0;

    float msE = 0.f, lvlDb = 0.f;
    float fastE[3] {}, slowE[3] {}, tsG[3] {}, bandGr[3] {};
    float glueGr = 0.f;

    std::vector<float> rRing, mmRing;
    std::array<std::vector<float>, 2> audRing;
    size_t ringPos = 0;
    float limState = 1.f;
};
