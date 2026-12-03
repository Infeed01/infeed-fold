#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include <cmath>

// ===================== Rilevatore di colpo =====================
// Riconosce l'attacco di ogni kick: serve al ducking del rumble e alla curva di drive.
struct HitDetector
{
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        aF = coef (0.3); rF = coef (8.0); aS = coef (15.0); rS = coef (150.0);
        refractory = (int) (0.07 * sr);
        reset();
    }
    void reset() { fast = slow = 0.0f; since = 1 << 30; }

    // ritorna true sul campione in cui parte un colpo
    bool process (float x) noexcept
    {
        fast = x > fast ? aF * (fast - x) + x : rF * (fast - x) + x;
        slow = x > slow ? aS * (slow - x) + x : rS * (slow - x) + x;
        if (since < (1 << 30)) ++since;
        if (since > refractory && fast > 0.01f && fast > slow * 1.8f + 0.002f) { since = 0; return true; }
        return false;
    }
    int samplesSinceHit() const noexcept { return since; }

    double sr = 44100.0;
    float fast = 0, slow = 0, aF = 0, rF = 0, aS = 0, rS = 0;
    int since = 1 << 30, refractory = 3000;

private:
    float coef (double ms) const { return (float) std::exp (-1.0 / (sr * ms * 0.001)); }
};

// ===================== Rumble Engine =====================
// Riverbero scuro dal kick distorto, poi distorto a sua volta, filtrato e "duckato" a tempo dal kick.
class RumbleEngine
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 1 };
        reverb.prepare (spec);
        lp1.prepare (spec); lp2.prepare (spec); hp.prepare (spec);
        lp1.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        lp2.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        hp.setType (juce::dsp::StateVariableTPTFilterType::highpass);
        hp.setCutoffFrequency (32.0f);
        mono.setSize (1, maxBlock);
        reset();
    }
    void reset() { reverb.reset(); lp1.reset(); lp2.reset(); hp.reset(); duck = 1.0f; }

    struct Settings { float size, driveDb, tone, duckDepth, duckSeconds, level; };

    // in: segnale distorto mono; hitAge: campioni dal colpo per ogni campione (o grande)
    void process (const float* in, float* out, const int* hitAge, int n, const Settings& s)
    {
        auto* m = mono.getWritePointer (0);
        std::copy (in, in + n, m);

        juce::dsp::Reverb::Parameters p;
        p.roomSize = 0.5f + 0.49f * s.size; p.damping = 0.75f; p.wetLevel = 1.0f; p.dryLevel = 0.0f; p.width = 0.0f;
        reverb.setParameters (p);
        juce::dsp::AudioBlock<float> blk (mono); auto sub = blk.getSubBlock (0, (size_t) n);
        reverb.process (juce::dsp::ProcessContextReplacing<float> (sub));

        const float g = juce::Decibels::decibelsToGain (s.driveDb);
        lp1.setCutoffFrequency (s.tone); lp2.setCutoffFrequency (s.tone);
        const float T = juce::jmax (0.01f, s.duckSeconds) * (float) sr;
        for (int i = 0; i < n; ++i)
        {
            float x = std::tanh (m[i] * g);
            x = hp.processSample (0, lp2.processSample (0, lp1.processSample (0, x)));
            // ducking: giù al colpo, poi risale lungo la divisione di tempo scelta
            const float t = juce::jlimit (0.0f, 1.0f, (float) hitAge[i] / T);
            const float d = 1.0f - s.duckDepth * std::pow (1.0f - t, 1.6f);
            duck += (d - duck) * 0.02f;
            out[i] = x * duck * s.level;
        }
    }

private:
    double sr = 44100.0;
    juce::dsp::Reverb reverb;
    juce::dsp::StateVariableTPTFilter<float> lp1, lp2, hp;
    juce::AudioBuffer<float> mono;
    float duck = 1.0f;
};

// ===================== Risonanza in tonalità =====================
// Filtri a pettine accordati sulle note scelte: la distorsione "canta" nella tonalità della traccia.
class KeyResonator
{
public:
    static constexpr int maxVoices = 3, bufLen = 16384;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& ch : lines) for (auto& v : ch) { v.buf.assign (bufLen, 0.0f); v.w = 0; v.lp = 0.0f; }
    }
    void reset() { for (auto& ch : lines) for (auto& v : ch) { std::fill (v.buf.begin(), v.buf.end(), 0.0f); v.lp = 0.0f; } }

    // note: semitoni MIDI; chord: 0 root, 1 root+5, 2 root+oct, 3 minore, 4 maggiore
    void setNotes (int key, int octave, int chord)
    {
        static const int iv[5][3] = { { 0, -1, -1 }, { 0, 7, -1 }, { 0, 12, -1 }, { 0, 3, 7 }, { 0, 4, 7 } };
        const int root = 12 * (octave + 1) + key;
        nVoices = 0;
        for (int k = 0; k < 3; ++k)
            if (iv[chord][k] >= 0)
                freqs[(size_t) nVoices++] = 440.0f * std::pow (2.0f, (float) (root + iv[chord][k] - 69) / 12.0f);
    }

    void process (float* const* ch, int nch, int n, float amount, float decaySec, float damp)
    {
        if (nVoices == 0 || amount <= 0.0f) return;
        const float dampC = 0.05f + 0.9f * damp;           // più alto = più scuro
        for (int c = 0; c < nch && c < 2; ++c)
        {
            auto* d = ch[c];
            for (int v = 0; v < nVoices; ++v)
            {
                auto& L = lines[(size_t) c][(size_t) v];
                const float period = (float) sr / freqs[(size_t) v];
                const float delay = juce::jlimit (2.0f, (float) bufLen - 2.0f, period);
                const float fb = std::pow (10.0f, -3.0f * period / ((float) sr * juce::jmax (0.02f, decaySec)));
                const float gain = amount / (float) nVoices;
                for (int i = 0; i < n; ++i)
                {
                    float rp = (float) L.w - delay; if (rp < 0) rp += (float) bufLen;
                    const int i0 = (int) rp; const float fr = rp - (float) i0;
                    const float y = L.buf[(size_t) i0] + fr * (L.buf[(size_t) ((i0 + 1) % bufLen)] - L.buf[(size_t) i0]);
                    L.lp += (y - L.lp) * (1.0f - dampC);
                    const float wr = d[i] * 0.25f + fb * L.lp;
                    L.buf[(size_t) L.w] = std::tanh (wr);
                    L.w = (L.w + 1) % bufLen;
                    out (c, i, n) += y * gain;
                }
            }
        }
        for (int c = 0; c < nch && c < 2; ++c)
            for (int i = 0; i < n; ++i) { ch[c][i] += acc[(size_t) c][(size_t) i]; acc[(size_t) c][(size_t) i] = 0.0f; }
    }

    void ensure (int maxBlock) { for (auto& a : acc) a.assign ((size_t) maxBlock, 0.0f); }

private:
    float& out (int c, int i, int) { return acc[(size_t) c][(size_t) i]; }
    struct Line { std::vector<float> buf; int w = 0; float lp = 0.0f; };
    std::array<std::array<Line, maxVoices>, 2> lines;
    std::array<std::vector<float>, 2> acc;
    std::array<float, maxVoices> freqs {};
    int nVoices = 0;
    double sr = 44100.0;
};
