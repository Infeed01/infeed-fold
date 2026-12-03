#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include <cmath>

// ===================== Rilevatore di colpo =====================
// Riconosce l'attacco di ogni kick: serve al ducking del rumble, alla curva di drive e alla grafica.
// Tre bande (tutto, sopra 150 Hz, sopra 1.5 kHz): ognuna confronta il suo inviluppo con la "valle"
// recente. Così funziona anche con kick lunghi, saturati o con coda di rumble, dove il livello
// tra un colpo e l'altro non scende mai abbastanza.
struct HitDetector
{
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        aF = coef (0.3); rF = coef (20.0); vR = coef (40.0);
        refractory = (int) (0.1 * sr);
        setHP (hp[0], 150.0); setHP (hp[1], 1500.0);
        reset();
    }
    void reset()
    {
        for (auto& b : env) b = 0.0f;
        for (auto& b : valley) b = 0.0f;
        for (auto& f : hp) f.z1 = f.z2 = 0.0f;
        since = 1 << 30;
    }

    // mono = segnale (con segno), peak = valore assoluto massimo tra i canali
    bool process (float mono, float peak) noexcept
    {
        const float in[3] = { peak, std::abs (hp[0].run (mono)), std::abs (hp[1].run (mono)) };
        bool trig = false;
        for (int b = 0; b < 3; ++b)
        {
            const float x = in[b];
            env[b] = x > env[b] ? aF * (env[b] - x) + x : rF * (env[b] - x) + x;
            valley[b] = env[b] < valley[b] ? env[b] : vR * (valley[b] - env[b]) + env[b];
            if (env[b] > thr[b] && env[b] > valley[b] * ratio[b] + thr[b] * 0.2f) trig = true;
        }
        if (since < (1 << 30)) ++since;
        if (trig && since > refractory) { since = 0; return true; }
        return false;
    }
    int samplesSinceHit() const noexcept { return since; }

    double sr = 44100.0;
    int since = 1 << 30, refractory = 4410;

private:
    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        float run (float x) noexcept { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    };
    void setHP (Biquad& f, double fc) const
    {
        const double w = 2.0 * juce::MathConstants<double>::pi * fc / sr, c = std::cos (w), al = std::sin (w) / (2.0 * 0.70710678);
        const double a0 = 1.0 + al;
        f.b0 = (float) ((1.0 + c) / 2.0 / a0); f.b1 = (float) (-(1.0 + c) / a0); f.b2 = f.b0;
        f.a1 = (float) (-2.0 * c / a0); f.a2 = (float) ((1.0 - al) / a0);
    }
    float coef (double ms) const { return (float) std::exp (-1.0 / (sr * ms * 0.001)); }

    std::array<Biquad, 2> hp;
    float env[3] {}, valley[3] {};
    static constexpr float thr[3] = { 0.01f, 0.004f, 0.002f }, ratio[3] = { 2.2f, 3.0f, 5.0f };
    float aF = 0, rF = 0, vR = 0;
};

// ===================== Rumble Engine =====================
// Riverbero (algoritmico o a convoluzione) dal kick distorto, poi distorto, filtrato,
// "duckato" dal kick e fatto palleggiare a tempo (Pulse/Bounce).
namespace rumbleir
{
    inline const char* const typeNames[] = { "Algorithmic", "Concrete Room", "Warehouse", "Tunnel", "Plate", "Metal Tank", "Bunker", "Custom IR" };
    constexpr int numTypes = 8, userType = 7;

    // genera una risposta all'impulso sintetica per ogni tipo (mono)
    inline juce::AudioBuffer<float> generate (int type, float size, double sr)
    {
        juce::Random rnd (1234 + type);
        const float sizeS = 0.35f + 3.2f * size;
        float t60 = sizeS, lenS = sizeS * 1.3f, bright0 = 0.15f, bright1 = 0.9f, fadeIn = 0.002f;
        switch (type)
        {
            case 1: t60 = sizeS * 0.55f; bright0 = 0.10f; bright1 = 0.80f; break;               // Concrete Room
            case 2: t60 = sizeS * 1.20f; bright0 = 0.30f; bright1 = 0.97f; fadeIn = 0.015f; break; // Warehouse
            case 3: t60 = sizeS * 0.90f; bright0 = 0.25f; bright1 = 0.90f; break;               // Tunnel
            case 4: t60 = sizeS * 0.70f; bright0 = 0.02f; bright1 = 0.55f; break;               // Plate
            case 5: t60 = sizeS * 0.80f; bright0 = 0.20f; bright1 = 0.85f; break;               // Metal Tank
            case 6: t60 = sizeS * 1.50f; bright0 = 0.85f; bright1 = 0.995f; fadeIn = 0.06f; break; // Bunker
            default: break;
        }
        lenS = juce::jmin (6.0f, t60 * 1.2f);
        const int n = juce::jmax (64, (int) (lenS * sr));
        juce::AudioBuffer<float> b (1, n);
        auto* d = b.getWritePointer (0);
        float lp = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) i / (float) sr;
            float x = (rnd.nextFloat() * 2.0f - 1.0f) * std::exp (-6.9f * t / t60);
            if (t < fadeIn) x *= t / fadeIn;
            const float br = bright0 + (bright1 - bright0) * juce::jmin (1.0f, t / t60);   // diventa più scuro col tempo
            lp += (x - lp) * (1.0f - br);
            d[i] = lp;
        }
        auto addTap = [&] (float tSec, float amp) { const int i = (int) (tSec * sr); if (i >= 0 && i < n) d[i] += amp; };
        if (type == 1) for (int k = 0; k < 14; ++k) addTap (0.003f + 0.04f * rnd.nextFloat(), (rnd.nextFloat() * 2 - 1) * 0.6f);
        if (type == 2) for (int k = 0; k < 10; ++k) addTap (0.02f + 0.12f * rnd.nextFloat(), (rnd.nextFloat() * 2 - 1) * 0.5f);
        if (type == 3) for (int k = 1; k < 40; ++k) addTap (k * 0.023f, 0.7f * std::exp (-6.9f * k * 0.023f / t60) * (k % 2 ? 1.f : -1.f)); // flutter
        if (type == 5)
        {
            // risonanze metalliche inarmoniche
            const float fr[] = { 93.f, 141.f, 207.f, 318.f, 467.f };
            std::vector<float> res ((size_t) n, 0.0f);
            for (float f : fr)
            {
                const float w = 2.0f * juce::MathConstants<float>::pi * f / (float) sr, r = 0.9995f;
                float y1 = 0, y2 = 0;
                for (int i = 0; i < n; ++i) { const float y = d[i] * 0.02f + 2 * r * std::cos (w) * y1 - r * r * y2; y2 = y1; y1 = y; res[(size_t) i] += y; }
            }
            for (int i = 0; i < n; ++i) d[i] = 0.5f * d[i] + res[(size_t) i];
        }
        // normalizza
        const float mx = b.getMagnitude (0, 0, n);
        if (mx > 0) b.applyGain (0.5f / mx);
        return b;
    }
}

class RumbleEngine
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 1 };
        reverb.prepare (spec); conv.prepare (spec);
        lp1.prepare (spec); lp2.prepare (spec); hp.prepare (spec);
        lp1.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        lp2.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        hp.setType (juce::dsp::StateVariableTPTFilterType::highpass);
        hp.setCutoffFrequency (32.0f);
        mono.setSize (1, maxBlock);
        pre.assign ((size_t) (sr * 0.3) + 8, 0.0f); preW = 0;
        reset();
    }
    void reset() { reverb.reset(); conv.reset(); lp1.reset(); lp2.reset(); hp.reset(); duck = pulse = 1.0f; std::fill (pre.begin(), pre.end(), 0.0f); }

    // da chiamare FUORI dal thread audio (carica la IR in background)
    void loadGenerated (int type, float size) { conv.loadImpulseResponse (rumbleir::generate (type, size, sr), sr, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::yes); }
    void loadFile (const juce::File& f) { conv.loadImpulseResponse (f, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::yes, 0, juce::dsp::Convolution::Normalise::yes); }
    double getSampleRate() const { return sr; }

    struct Settings
    {
        int type; float size, preMs, driveDb, tone, duckDepth, duckSeconds, level, bounce;
        const float* pulsePhase; // fase 0..1 del palleggio per ogni campione, nullptr = spento
    };

    void process (const float* in, float* out, const int* hitAge, int n, const Settings& s)
    {
        auto* m = mono.getWritePointer (0);
        // pre-delay
        const int pd = juce::jlimit (0, (int) pre.size() - 2, (int) (s.preMs * 0.001f * (float) sr));
        for (int i = 0; i < n; ++i)
        {
            pre[(size_t) preW] = in[i];
            int r = preW - pd; if (r < 0) r += (int) pre.size();
            m[i] = pre[(size_t) r];
            preW = (preW + 1) % (int) pre.size();
        }

        juce::dsp::AudioBlock<float> blk (mono); auto sub = blk.getSubBlock (0, (size_t) n);
        if (s.type == 0)
        {
            juce::dsp::Reverb::Parameters p;
            p.roomSize = 0.5f + 0.49f * s.size; p.damping = 0.75f; p.wetLevel = 1.0f; p.dryLevel = 0.0f; p.width = 0.0f;
            reverb.setParameters (p);
            reverb.process (juce::dsp::ProcessContextReplacing<float> (sub));
        }
        else
        {
            conv.process (juce::dsp::ProcessContextReplacing<float> (sub));
            // compensazione di livello: tutti i tipi suonano forti più o meno uguale
            static const float makeup[] = { 1.0f, 10.0f, 5.6f, 5.2f, 8.6f, 1.6f, 2.3f, 5.0f };
            sub.multiplyBy (makeup[juce::jlimit (0, rumbleir::numTypes - 1, s.type)]);
        }

        const float g = juce::Decibels::decibelsToGain (s.driveDb);
        lp1.setCutoffFrequency (s.tone); lp2.setCutoffFrequency (s.tone);
        const float T = juce::jmax (0.01f, s.duckSeconds) * (float) sr;
        const float pDepth = s.bounce, pShape = 1.0f + 4.0f * s.bounce;
        for (int i = 0; i < n; ++i)
        {
            float x = std::tanh (m[i] * g);
            x = hp.processSample (0, lp2.processSample (0, lp1.processSample (0, x)));
            // ducking dal kick: giù al colpo, poi risale lungo la divisione di tempo scelta
            const float t = juce::jlimit (0.0f, 1.0f, (float) hitAge[i] / T);
            const float d = 1.0f - s.duckDepth * std::pow (1.0f - t, 1.6f);
            duck += (d - duck) * 0.02f;
            // palleggio: ogni impulso a tempo il rumble crolla e rimbalza su
            float pg = 1.0f;
            if (s.pulsePhase != nullptr)
            {
                const float ph = s.pulsePhase[i];
                pg = 1.0f - pDepth * std::pow (1.0f - ph, pShape);
            }
            pulse += (pg - pulse) * 0.08f;
            out[i] = x * duck * pulse * s.level;
        }
    }

private:
    double sr = 44100.0;
    juce::dsp::Reverb reverb;
    juce::dsp::Convolution conv;
    juce::dsp::StateVariableTPTFilter<float> lp1, lp2, hp;
    juce::AudioBuffer<float> mono;
    std::vector<float> pre; int preW = 0;
    float duck = 1.0f, pulse = 1.0f;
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
