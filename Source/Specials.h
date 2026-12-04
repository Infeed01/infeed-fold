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
    // l'ordine è salvato nei progetti. Ogni tipo usa un motore diverso:
    //  Room    = convoluzione con una stanza generata (prime riflessioni + modi che rimbombano)
    //  Hall    = riverbero algoritmico a 8 linee (FDN), lungo e liscio, con un leggero movimento
    //  Metal   = banco di risonatori inarmonici a intonazione FISSA (accordati sulla Key)
    //  Drop    = Hall seguito da un "nastro che rallenta": a ogni colpo la coda scende di pitch
    //  Gated   = convoluzione con un blocco di riverbero piatto che si taglia di netto
    //  Reverse = convoluzione con una coda che cresce verso il colpo successivo
    inline const char* const typeNames[] = { "Room", "Hall", "Metal", "Drop", "Gated", "Reverse", "Custom IR" };
    constexpr int numTypes = 7, userType = 6;
    enum Type { Room = 0, Hall, Metal, Drop, Gated, Reverse, Custom };
    inline bool usesIR (int t) noexcept { return t == Room || t == Gated || t == Reverse || t == Custom; }
    inline const char* const satNames[] = { "Post-verb", "Pre-verb" };

    // guadagno di ogni motore (misurato con tests/uidump.cpp: kick a 150 BPM, stesso volume lineare per tutti)
    inline float typeGain[numTypes] = { 0.00309f, 1.48f, 0.0569f, 2.0f, 0.00617f, 0.0157f, 5.0f };
    inline float postSatGain = 1.0f, preSatGain = 0.67f;

    inline juce::AudioBuffer<float> generate (int type, float size, float character, double sr)
    {
        juce::Random rnd (1234 + type);
        const float ch = juce::jlimit (0.0f, 1.0f, character);
        const float twoPi = juce::MathConstants<float>::twoPi;
        float lenS, t60 = 1.0f, dark = 0.6f;
        if (type == Gated)        { lenS = 0.06f + 0.34f * size; dark = 0.85f - 0.6f * ch; }
        else if (type == Reverse) { lenS = 0.1f + 0.3f * size; dark = 0.65f; }
        else                      { t60 = 0.25f + 1.1f * size; lenS = juce::jmin (3.0f, t60 * 1.15f + 0.05f); dark = 0.55f; }
        const int n = juce::jmax (64, (int) (lenS * sr));
        juce::AudioBuffer<float> b (1, n);
        auto* d = b.getWritePointer (0);
        b.clear();

        // coda diffusa: rumore filtrato con l'inviluppo del tipo
        float lp = 0.0f;
        const float lpA = std::exp (-twoPi * (60.0f + 900.0f * (1.0f - dark)) / (float) sr);
        const float fadeIn = type == Room ? 0.012f : 0.002f;
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) i / (float) sr;
            float env;
            if (type == Gated) env = 1.0f - 0.35f * t / lenS;
            else if (type == Reverse) env = std::pow (t / lenS, 1.5f + 3.0f * ch);
            else env = std::exp (-6.9f * t / t60) * 0.6f;
            if (t < fadeIn) env *= t / fadeIn;
            lp = lp * lpA + (rnd.nextFloat() * 2.0f - 1.0f) * env * (1.0f - lpA);
            d[i] = lp * 6.0f;
        }
        if (type == Room)
        {
            // prime riflessioni: impulsi discreti nei primi 10..60 ms
            const float spread = 0.01f + 0.05f * size;
            for (int k = 0; k < 18; ++k)
            {
                const float t = 0.002f + spread * std::pow (rnd.nextFloat(), 0.7f);
                const int i = (int) (t * sr);
                if (i < n) d[i] += (rnd.nextBool() ? 1.0f : -1.0f) * 0.9f * std::exp (-t / (0.02f + 0.04f * size));
            }
            // modi della stanza (tre dimensioni): il rimbombo, più forte con Character
            const float L = 6.0f + 10.0f * size, dims[3] = { L, 0.72f * L, 0.43f * L };
            for (float dm : dims)
                for (int k = 1; k < 12; ++k)
                {
                    const float f = 343.0f * (float) k / (2.0f * dm);
                    if (f > 170.0f) break;
                    if (f < 30.0f) continue;
                    const float amp = (0.15f + 1.2f * ch) / std::pow ((float) k, 0.3f), tm = t60 * (1.2f + 0.8f * ch);
                    const float ph0 = rnd.nextFloat() * twoPi;
                    for (int i = 0; i < n; ++i)
                    {
                        const float t = (float) i / (float) sr;
                        float e = std::exp (-6.9f * t / tm); if (t < 0.004f) e *= t / 0.004f;
                        d[i] += amp * 0.4f * e * std::sin (twoPi * f * t + ph0);
                    }
                }
        }
        if (type == Gated || type == Reverse)
        {
            const int f = juce::jmin (n, (int) (0.003 * sr));
            for (int i = 0; i < f; ++i) d[n - 1 - i] *= (float) i / (float) f;
        }
        // tutti allo stesso livello sulle basse (dove lavora il rumble)
        double e = 0.0; float l1 = 0.0f, l2 = 0.0f;
        const float la = std::exp (-twoPi * 250.0f / (float) sr);
        for (int i = 0; i < n; ++i) { l1 = l1 * la + d[i] * (1.0f - la); l2 = l2 * la + l1 * (1.0f - la); e += (double) l2 * l2; }
        if (e > 0.0) b.applyGain ((float) (0.06 / std::sqrt (e / sr + 1.0e-12)));
        return b;
    }

    // ---------- Hall: 8 linee di ritardo con matrice di Householder, modulate ----------
    class Fdn
    {
    public:
        static constexpr int N = 8;
        void prepare (double sampleRate)
        {
            sr = sampleRate;
            const int len = (int) (sr * 0.2) + 8;
            for (auto& l : lines) l.assign ((size_t) len, 0.0f);
            for (int a = 0; a < 3; ++a) ap[(size_t) a].assign ((size_t) (sr * 0.02) + 4, 0.0f);
            reset();
        }
        void reset()
        {
            for (auto& l : lines) std::fill (l.begin(), l.end(), 0.0f);
            for (auto& a : ap) std::fill (a.begin(), a.end(), 0.0f);
            w = 0; apw = {}; damp = {}; lfo = 0.0;
        }
        // t60 in secondi, scale = dimensione delle linee, mod = profondità in ms, rate in Hz
        void set (float t60, float scale, float modMs, float rateHz)
        {
            static const float base[N] = { 31.7f, 37.3f, 41.9f, 47.1f, 53.3f, 61.7f, 67.1f, 79.3f };
            for (int i = 0; i < N; ++i)
            {
                dl[(size_t) i] = base[i] * 0.001f * scale * (float) sr;
                g[(size_t) i] = std::pow (10.0f, -3.0f * dl[(size_t) i] / (t60 * (float) sr));
            }
            modN = modMs * 0.001f * (float) sr; rate = rateHz;
        }
        float process (float x)
        {
            const int L = (int) lines[0].size();
            // diffusione d'ingresso: 3 passa-tutto
            static const float apMs[3] = { 4.7f, 7.3f, 11.1f };
            for (int a = 0; a < 3; ++a)
            {
                auto& b = ap[(size_t) a]; const int al = juce::jmin ((int) b.size() - 1, (int) (apMs[a] * 0.001f * (float) sr));
                int r = apw[(size_t) a] - al; if (r < 0) r += (int) b.size();
                const float z = b[(size_t) r], v = x + 0.6f * z;
                b[(size_t) apw[(size_t) a]] = v; x = z - 0.6f * v;
                apw[(size_t) a] = (apw[(size_t) a] + 1) % (int) b.size();
            }
            lfo += rate / sr; if (lfo >= 1.0) lfo -= 1.0;
            std::array<float, N> v {};
            float sum = 0.0f;
            for (int i = 0; i < N; ++i)
            {
                const float m = modN * std::sin ((float) (juce::MathConstants<double>::twoPi * (lfo * (0.7 + 0.11 * i))) + 0.8f * (float) i);
                float rp = (float) w - (dl[(size_t) i] + m + modN + 2.0f);
                while (rp < 0.0f) rp += (float) L;
                const int i0 = (int) rp; const float fr = rp - (float) i0;
                const auto& l = lines[(size_t) i];
                const float y = l[(size_t) i0] + fr * (l[(size_t) ((i0 + 1) % L)] - l[(size_t) i0]);
                damp[(size_t) i] += 0.35f * (y - damp[(size_t) i]);
                v[(size_t) i] = damp[(size_t) i] * g[(size_t) i];
                sum += v[(size_t) i];
            }
            const float h = sum * (2.0f / (float) N);
            float out = 0.0f;
            for (int i = 0; i < N; ++i)
            {
                lines[(size_t) i][(size_t) w] = v[(size_t) i] - h + x * 0.35f;
                out += (i & 1 ? -1.0f : 1.0f) * v[(size_t) i];
            }
            w = (w + 1) % L;
            return out * 0.5f;
        }
    private:
        double sr = 44100.0, lfo = 0.0;
        std::array<std::vector<float>, N> lines;
        std::array<std::vector<float>, 3> ap;
        std::array<int, 3> apw {};
        std::array<float, N> dl {}, g {}, damp {};
        float modN = 0.0f; double rate = 0.5;
        int w = 0;
    };

    // ---------- Metal: risonatori inarmonici a frequenza fissa ----------
    class MetalBank
    {
    public:
        static constexpr int P = 12, R = 2 * P;
        void prepare (double sampleRate) { sr = sampleRate; reset(); lastF0 = -1.0f; }
        void reset() { y1 = {}; y2 = {}; }
        void set (float f0, float size, float ch)
        {
            if (std::abs (f0 - lastF0) < 1e-3f && std::abs (size - lastSize) < 1e-3f && std::abs (ch - lastCh) < 1e-3f) return;
            lastF0 = f0; lastSize = size; lastCh = ch;
            // rapporti dei modi di una lastra circolare (zeri di Bessel): suono di metallo, non armonico
            static const float ratio[P] = { 1.0f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f, 3.600f, 3.652f, 4.060f, 4.154f };
            for (int k = 0; k < R; ++k)
            {
                const int p = k % P; const bool det = k >= P;
                const float f = f0 * ratio[p] * (det ? 1.0f + 0.003f + 0.012f * ch : 1.0f);
                const float t60 = (0.5f + 5.5f * size) / (1.0f + 0.25f * (float) p);
                const float w = juce::MathConstants<float>::twoPi * f / (float) sr;
                const float r = std::exp (-6.91f / (t60 * (float) sr));
                c1[(size_t) k] = 2.0f * r * std::cos (w); c2[(size_t) k] = r * r;
                float weight = std::pow (ratio[p], -1.4f + 1.6f * ch);           // Character: più modi alti
                if (det) weight *= 0.8f * ch;                                    // e una copia stonata che batte
                if (f > 0.45f * (float) sr) weight = 0.0f;
                gin[(size_t) k] = weight * std::sin (w) * std::sqrt (2.0f * (1.0f - r * r));
            }
        }
        float process (float x)
        {
            float out = 0.0f;
            for (int k = 0; k < R; ++k)
            {
                const float y = c1[(size_t) k] * y1[(size_t) k] - c2[(size_t) k] * y2[(size_t) k] + gin[(size_t) k] * x;
                y2[(size_t) k] = y1[(size_t) k]; y1[(size_t) k] = y; out += y;
            }
            return out;
        }
    private:
        double sr = 44100.0;
        float lastF0 = -1.0f, lastSize = -1.0f, lastCh = -1.0f;
        std::array<float, R> c1 {}, c2 {}, gin {}, y1 {}, y2 {};
    };

    // ---------- Drop: un nastro che rallenta dopo ogni colpo (la coda scende di pitch) ----------
    class Dropper
    {
    public:
        void prepare (double sampleRate)
        {
            sr = sampleRate; buf.assign ((size_t) (sr * 4.0), 0.0f); xf = juce::jmax (1, (int) (0.012 * sr)); reset();
        }
        void reset() { std::fill (buf.begin(), buf.end(), 0.0f); w = 0; v = {}; }
        // drop in semitoni, tau in secondi (velocità della discesa)
        float process (float x, bool hit, float dropSt, float tauS)
        {
            const int L = (int) buf.size();
            buf[(size_t) (w % L)] = x;
            if (hit)
            {
                Voice* fresh = ! v[0].on ? &v[0] : (! v[1].on ? &v[1] : (v[0].g < v[1].g ? &v[0] : &v[1]));
                bool any = false;
                for (auto& o : v) if (o.on && &o != fresh) { o.dg = -1.0f / (float) xf; any = true; }
                *fresh = Voice {}; fresh->on = true; fresh->rp = (double) w;
                fresh->g = any ? 0.0f : 1.0f; fresh->dg = any ? 1.0f / (float) xf : 0.0f;
            }
            float sumG = 0.0f, y = 0.0f;
            const float tauN = juce::jmax (1.0f, tauS * (float) sr);
            for (auto& o : v)
            {
                if (! o.on) continue;
                y += o.g * read (o.rp); sumG += o.g;
                const float st = dropSt * (1.0f - std::exp (-(float) o.age / tauN));
                o.rp += std::exp2 (-st / 12.0f); ++o.age;
                if ((double) w - o.rp > (double) (L - 16)) o.dg = -1.0f / (float) xf;
                o.g = juce::jlimit (0.0f, 1.0f, o.g + o.dg);
                if (o.g <= 0.0f && o.dg < 0.0f) o.on = false;
            }
            ++w;
            return y + juce::jmax (0.0f, 1.0f - sumG) * x;
        }
    private:
        struct Voice { bool on = false; double rp = 0.0; float g = 0.0f, dg = 0.0f; int age = 0; };
        float read (double pos) const noexcept
        {
            const int L = (int) buf.size();
            const auto i1 = (juce::int64) std::floor (pos); const float t = (float) (pos - (double) i1);
            auto at = [&] (juce::int64 k) { return buf[(size_t) (((k % L) + L) % L)]; };
            const float y0 = at (i1 - 1), y1 = at (i1), y2 = at (i1 + 1), y3 = at (i1 + 2);
            const float a1 = 0.5f * (y2 - y0), a2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, a3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((a3 * t + a2) * t + a1) * t + y1;
        }
        double sr = 44100.0;
        std::vector<float> buf; juce::int64 w = 0; int xf = 500;
        std::array<Voice, 2> v {};
    };
}

class RumbleEngine
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 1 };
        conv.prepare (spec);
        lp1.prepare (spec); lp2.prepare (spec); hp.prepare (spec);
        lp1.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        lp2.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        hp.setType (juce::dsp::StateVariableTPTFilterType::highpass);
        hp.setCutoffFrequency (32.0f);
        mono.setSize (1, maxBlock);
        pre.assign ((size_t) (sr * 0.3) + 8, 0.0f); preW = 0;
        fdn.prepare (sr); metal.prepare (sr); dropper.prepare (sr);
        reset();
    }
    void reset() { conv.reset(); lp1.reset(); lp2.reset(); hp.reset(); fdn.reset(); metal.reset(); dropper.reset(); duck = 1.0f; std::fill (pre.begin(), pre.end(), 0.0f); lastType = -1; }

    // da chiamare FUORI dal thread audio (carica la IR in background)
    void loadGenerated (int type, float size, float character) { customGenerated = true; conv.loadImpulseResponse (rumbleir::generate (type, size, character, sr), sr, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no); }
    void loadFile (const juce::File& f) { customGenerated = false; conv.loadImpulseResponse (f, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::yes, 0, juce::dsp::Convolution::Normalise::yes); }
    double getSampleRate() const { return sr; }

    struct Settings
    {
        int type = rumbleir::Hall; float size = 0.7f, character = 0.5f, preMs = 0.0f, driveDb = 12.0f, tone = 260.0f, depth = 1.0f, level = 1.0f;
        bool satPre = false;          // saturazione prima del riverbero (si sente il carattere puro del modello)
        float keyHz = 43.65f;         // intonazione del Metal (Key della pagina Resonance, ottava 1)
        const float* drawGain = nullptr;   // curva disegnata: 0..1 per campione (nullptr = volume pieno)
    };

    void process (const float* in, float* out, const int* hitAge, int n, const Settings& s)
    {
        using namespace rumbleir;
        auto* m = mono.getWritePointer (0);
        const int type = juce::jlimit (0, numTypes - 1, s.type);
        if (type != lastType) { fdn.reset(); metal.reset(); dropper.reset(); lastType = type; }
        const int pd = juce::jlimit (0, (int) pre.size() - 2, (int) (s.preMs * 0.001f * (float) sr));
        const float g = juce::Decibels::decibelsToGain (s.driveDb);
        for (int i = 0; i < n; ++i)
        {
            pre[(size_t) preW] = in[i];
            int r = preW - pd; if (r < 0) r += (int) pre.size();
            m[i] = s.satPre ? std::tanh (pre[(size_t) r] * g) : pre[(size_t) r];
            preW = (preW + 1) % (int) pre.size();
        }

        if (usesIR (type))
        {
            juce::dsp::AudioBlock<float> blk (mono); auto sub = blk.getSubBlock (0, (size_t) n);
            conv.process (juce::dsp::ProcessContextReplacing<float> (sub));
        }
        else if (type == Hall)
        {
            fdn.set (1.0f + 7.0f * s.size, 0.8f + 0.8f * s.size, 0.5f + 6.0f * s.character, 0.4f + 1.4f * s.character);
            for (int i = 0; i < n; ++i) m[i] = fdn.process (m[i]);
        }
        else if (type == Metal)
        {
            metal.set (s.keyHz, s.size, s.character);
            for (int i = 0; i < n; ++i) m[i] = metal.process (m[i]);
        }
        else if (type == Drop)
        {
            fdn.set (0.8f + 2.5f * s.size, 1.0f, 0.3f, 0.5f);
            const float drop = 3.0f + 21.0f * s.character, tau = 0.04f + 0.5f * s.size;
            for (int i = 0; i < n; ++i) m[i] = dropper.process (fdn.process (m[i]), hitAge[i] == 0, drop, tau);
        }
        // Custom IR senza file usa la Room generata: stesso guadagno della Room
        const float tg = (type == Custom && customGenerated.load() ? typeGain[Room] : typeGain[type]) * (s.satPre ? preSatGain : 1.0f);

        lp1.setCutoffFrequency (s.tone); lp2.setCutoffFrequency (s.tone);
        const float lvl = s.level * postSatGain;
        for (int i = 0; i < n; ++i)
        {
            float x = m[i] * tg;
            if (! s.satPre) x = std::tanh (x * g);
            x = hp.processSample (0, lp2.processSample (0, lp1.processSample (0, x)));
            const float target = s.drawGain != nullptr ? 1.0f - s.depth * (1.0f - s.drawGain[i]) : 1.0f;
            duck += (target - duck) * 0.05f;
            out[i] = x * duck * lvl;
        }
    }

private:
    double sr = 44100.0;
    juce::dsp::Convolution conv;
    rumbleir::Fdn fdn; rumbleir::MetalBank metal; rumbleir::Dropper dropper;
    juce::dsp::StateVariableTPTFilter<float> lp1, lp2, hp;
    juce::AudioBuffer<float> mono;
    std::vector<float> pre; int preW = 0, lastType = -1;
    float duck = 1.0f;
    std::atomic<bool> customGenerated { true };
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
