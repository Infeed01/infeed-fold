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
    inline float typeGain[numTypes] = { 0.00977f, 1.48f, 0.0569f, 2.0f, 0.01444f, 0.0157f, 5.0f };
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
        b.clear();
        auto* d = b.getWritePointer (0);   // dopo clear(): così la normalizzazione in fondo viene applicata davvero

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
    // il guadagno del tipo è già dentro la IR: il volume non salta mentre la IR nuova si sta ancora caricando
    void loadGenerated (int type, float size, float character)
    {
        auto ir = rumbleir::generate (type, size, character, sr);
        ir.applyGain (rumbleir::typeGain[juce::jlimit (0, rumbleir::numTypes - 1, type)] / rumbleir::typeGain[rumbleir::Custom]);
        conv.loadImpulseResponse (std::move (ir), sr, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no); }
    void loadFile (const juce::File& f) { conv.loadImpulseResponse (f, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::yes, 0, juce::dsp::Convolution::Normalise::yes); }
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
        const float gTarget = juce::Decibels::decibelsToGain (s.driveDb);
        if (gPrev < 0.0f) gPrev = gTarget;
        const float gStart = gPrev; gPrev = gTarget;
        const float g = gTarget;
        for (int i = 0; i < n; ++i)
        {
            pre[(size_t) preW] = in[i];
            int r = preW - pd; if (r < 0) r += (int) pre.size();
            const float gi = gStart + (gTarget - gStart) * (float) i / (float) n;
            m[i] = s.satPre ? std::tanh (pre[(size_t) r] * gi) : pre[(size_t) r];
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
        // tipi a IR: guadagno unico (quello di ogni tipo è già dentro la sua IR)
        const float tg = (usesIR (type) ? typeGain[Custom] : typeGain[type]) * (s.satPre ? preSatGain : 1.0f);

        lp1.setCutoffFrequency (s.tone); lp2.setCutoffFrequency (s.tone);
        const float lvlT = s.level * postSatGain;
        if (lvlPrev < 0.0f) lvlPrev = lvlT;
        const float lvl0 = lvlPrev; lvlPrev = lvlT;
        for (int i = 0; i < n; ++i)
        {
            const float u = (float) i / (float) n, lvl = lvl0 + (lvlT - lvl0) * u, gi = gStart + (gTarget - gStart) * u;
            float x = m[i] * tg;
            if (! s.satPre) x = std::tanh (x * gi);
            else x = 2.0f * std::tanh (0.5f * x);     // Pre-verb: tetto morbido dopo il riverbero (a basso livello cambia pochissimo)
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
    float duck = 1.0f, gPrev = -1.0f, lvlPrev = -1.0f;

};

// ===================== Risonanza in tonalità =====================
// Il corpo che risuona sulle note scelte (Key, ottava, accordo). Materiali:
//  String = pettine (corda, armonico; Inharmonicity = corda rigida che si stona)
//  Plate / Tube / Bell / Spring / Tank = risonatori modali con i rapporti di quel materiale
// Strike sceglie cosa colpisce il corpo (corpo del kick <-> click d'attacco), Clean tiene la risonanza
// fuori dalle basse (passa-alto + ducking sul sub).
namespace reso
{
    inline const char* const materialNames[] = { "String", "Plate", "Tube", "Bell", "Spring", "Tank" };
    constexpr int numMaterials = 6, maxModes = 16;
    // i corpi metallici suonano 2 ottave sopra l'ottava scelta: il clangore sta sopra il corpo del kick (non coperto)
    constexpr float metalOctaveUp = 4.0f;
    inline float materialRatio (int m, int k)
    {
        static const float R[numMaterials][maxModes] = {
            { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 },                          // String (pettine)
            // Plate: lastra quadrata, modi (m²+n²)/2
            { 1.0f, 2.5f, 4.0f, 5.0f, 6.5f, 8.5f, 9.0f, 10.0f, 12.5f, 13.0f, 14.5f, 16.0f, 17.0f, 18.5f, 20.0f, 20.5f },
            // Tube: barra / campana tubolare (libera-libera)
            { 1.0f, 2.756f, 5.404f, 8.933f, 13.34f, 18.64f, 24.81f, 31.87f, 39.81f, 48.63f, 58.33f, 68.91f, 80.4f, 92.7f, 105.9f, 120.0f },
            // Bell: campana (hum, prime, terza minore, quinta, nominale...) + parziali alte stirate
            { 0.5f, 1.0f, 1.183f, 1.506f, 2.0f, 2.514f, 2.662f, 3.011f, 4.166f, 5.433f, 6.796f, 8.215f, 9.70f, 11.25f, 12.85f, 14.5f },
            // Spring: molla, parziali sempre più larghe (dispersione)
            { 1.0f, 2.2f, 3.6f, 5.2f, 7.0f, 9.0f, 11.2f, 13.6f, 16.2f, 19.0f, 22.0f, 25.2f, 28.6f, 32.2f, 36.0f, 40.0f },
            // Tank: cisterna / membrana circolare (zeri di Bessel) allargata verso l'alto
            { 1.0f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f, 3.600f, 3.652f, 4.060f, 4.154f, 4.601f, 4.832f, 4.903f, 5.131f } };
        return R[juce::jlimit (0, numMaterials - 1, m)][juce::jlimit (0, maxModes - 1, k)];
    }
    // guadagno per materiale (misurato: stesso volume della String a parità di Amount)
    inline float materialGain[numMaterials] = { 1.0f, 0.24f, 0.31f, 0.069f, 0.26f, 0.17f };
}

class KeyResonator
{
public:
    static constexpr int maxVoices = 3, bufLen = 16384, nAp = 4;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& ch : lines) for (auto& v : ch) { v.buf.assign (bufLen, 0.0f); v.w = 0; v.lp = 0.0f; v.ap = {}; }
        reset();
    }
    void reset()
    {
        for (auto& ch : lines) for (auto& v : ch) { std::fill (v.buf.begin(), v.buf.end(), 0.0f); v.lp = 0.0f; v.ap = {}; }
        modal = {}; noiseState = {}; strikeLp = {}; strikeLp2 = {}; envF = {}; envS = {}; cleanH = {}; duckEnv = selfLow1 = selfLow2 = 0.0f;
    }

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

    struct Settings { float amount = 0.35f, decaySec = 0.7f, damp = 0.45f; int material = 0; float inharm = 0.0f, strike = 0.5f, clean = 0.0f;
                      float fadeFrom = 1.0f, fadeTo = 1.0f; };   // dissolvenza di accensione/spegnimento su questo blocco

    // lowMono: la parte sub (per il ducking di Clean), può essere nullptr
    void process (float* const* ch, int nch, int n, const Settings& s, const float* lowMono)
    {
        if (nVoices == 0 || (s.amount <= 0.0f && lastAmount <= 0.0f)) { lastAmount = s.amount; return; }
        // Amount scorre dentro il blocco (niente zipper)
        amountFrom = lastAmount < 0.0f ? s.amount : lastAmount; lastAmount = s.amount;
        const int mat = juce::jlimit (0, reso::numMaterials - 1, s.material);
        if (mat != lastMaterial)
        {
            // cambio di materiale: si svuotano solo i risonatori (Strike e Clean restano, niente scatti)
            if (lastMaterial >= 0) { for (auto& chn : lines) for (auto& v : chn) { std::fill (v.buf.begin(), v.buf.end(), 0.0f); v.lp = 0.0f; v.ap = {}; } modal = {}; }
            lastMaterial = mat;
        }
        for (int i = 0; i < n; ++i) inSnap[(size_t) i] = ch[0][i];
        for (int c = 0; c < nch && c < 2; ++c)
        {
            // eccitazione (Strike): 0 = solo il corpo (passa-basso), 0.5 = tutto, 1 = solo il click d'attacco
            auto& e = excite[(size_t) c];
            for (int i = 0; i < n; ++i) e[(size_t) i] = strikeSample (c, ch[c][i], s.strike);
            if (mat == 0) processString (c, e.data(), n, s);
            else processModal (c, e.data(), n, s, mat);
        }
        // Clean: passa-alto sulla risonanza + ducking quando suona il sub
        const float hpF = 30.0f + 250.0f * s.clean;
        const float hpA = std::exp (-juce::MathConstants<float>::twoPi * hpF / (float) sr);
        const float dA = 1.0f - std::exp (-1.0f / (0.002f * (float) sr)), dR = 1.0f - std::exp (-1.0f / (0.08f * (float) sr));
        for (int i = 0; i < n; ++i)
        {
            float duck = 1.0f;
            if (s.clean > 0.0f)
            {
                // senza la parte sub separata, le basse si prendono con un passa-basso a ~120 Hz dell'ingresso
                float low;
                if (lowMono != nullptr) low = lowMono[i];
                else { const float la = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 120.0f / (float) sr);
                       selfLow1 += la * (inSnap[(size_t) i] - selfLow1); selfLow2 += la * (selfLow1 - selfLow2); low = selfLow2; }
                const float a = std::abs (low);
                duckEnv += (a > duckEnv ? dA : dR) * (a - duckEnv);
                duck = 1.0f / (1.0f + 3.0f * s.clean * duckEnv);
            }
            for (int c = 0; c < nch && c < 2; ++c)
            {
                float y = acc[(size_t) c][(size_t) i];
                if (s.clean > 0.0f)
                {
                    auto& h = cleanH[(size_t) c];
                    h[0] = hpA * h[0] + (1.0f - hpA) * y; y -= h[0];          // 2 poli di passa-alto
                    h[1] = hpA * h[1] + (1.0f - hpA) * y; y -= h[1];
                    y *= duck;
                }
                ch[c][i] += y * (s.fadeFrom + (s.fadeTo - s.fadeFrom) * (float) i / (float) n);
                acc[(size_t) c][(size_t) i] = 0.0f;
            }
        }
    }

    void ensure (int maxBlock) { for (auto& a : acc) a.assign ((size_t) maxBlock, 0.0f); for (auto& e : excite) e.assign ((size_t) maxBlock, 0.0f); for (auto& e : exciteM) e.assign ((size_t) maxBlock, 0.0f); inSnap.assign ((size_t) maxBlock, 0.0f); }

private:
    float strikeSample (int c, float x, float strike)
    {
        if (std::abs (strike - 0.5f) < 1.0e-3f) return x;
        if (strike < 0.5f)
        {
            // corpo: passa-basso da ~150 Hz (Strike 0) fino a tutto (0.5)
            const float f = 150.0f * std::pow (2.0f, strike * 2.0f * 7.0f);
            const float a = std::exp (-juce::MathConstants<float>::twoPi * juce::jmin (f, 0.45f * (float) sr) / (float) sr);
            auto& l = strikeLp[(size_t) c]; l = a * l + (1.0f - a) * x;
            auto& l2 = strikeLp2[(size_t) c]; l2 = a * l2 + (1.0f - a) * l;
            return l2 * 1.4f;
        }
        // click: toglie il corpo (passa-alto ~250 Hz) e lascia passare solo l'attacco
        const float q = (strike - 0.5f) * 2.0f;
        const float a = std::exp (-juce::MathConstants<float>::twoPi * 250.0f / (float) sr);
        auto& l = strikeLp[(size_t) c]; l = a * l + (1.0f - a) * x;
        const float hp = x - q * l;
        const float ax = std::abs (x);
        auto& f = envF[(size_t) c]; auto& sl = envS[(size_t) c];
        f += (ax > f ? 0.3f : 0.003f) * (ax - f);
        sl += (ax > sl ? 0.002f : 0.0005f) * (ax - sl);
        const float tr = f > 1.0e-6f ? juce::jlimit (0.0f, 1.0f, 3.0f * (f - sl) / f) : 0.0f;
        return hp * ((1.0f - q) + q * tr) * (1.0f + 1.5f * q);
    }

    void processString (int c, const float* e, int n, const Settings& s)
    {
        const float dampC = 0.05f + 0.9f * s.damp;           // più alto = più scuro
        // Inharmonicity: passa-tutto nel ciclo = corda rigida, le armoniche alte crescono (suono stonato/metallico)
        const float apA = -0.75f * s.inharm;
        for (int v = 0; v < nVoices; ++v)
        {
            auto& L = lines[(size_t) c][(size_t) v];
            const float f0 = freqs[(size_t) v], w0 = juce::MathConstants<float>::twoPi * f0 / (float) sr;
            float apDelay = 0.0f;
            if (apA != 0.0f)
            {
                // ritardo di fase della catena alla fondamentale: si toglie dal pettine per restare intonati
                const float num = std::atan2 (-std::sin (w0), apA + std::cos (w0)), den = std::atan2 (-apA * std::sin (w0), 1.0f + apA * std::cos (w0));
                apDelay = (float) nAp * (-(num - den) / w0);
            }
            const float period = (float) sr / f0;
            const float delay = juce::jlimit (2.0f, (float) bufLen - 2.0f, period - apDelay);
            const float fb = std::pow (10.0f, -3.0f * period / ((float) sr * juce::jmax (0.02f, s.decaySec)));
            const float g0 = amountFrom / (float) nVoices, g1 = s.amount / (float) nVoices;
            for (int i = 0; i < n; ++i)
            {
                const float gain = g0 + (g1 - g0) * (float) i / (float) n;
                float rp = (float) L.w - delay; if (rp < 0) rp += (float) bufLen;
                const int i0 = (int) rp; const float fr = rp - (float) i0;
                float y = L.buf[(size_t) i0] + fr * (L.buf[(size_t) ((i0 + 1) % bufLen)] - L.buf[(size_t) i0]);
                if (apA != 0.0f)
                    for (auto& z : L.ap) { const float o = apA * y + z; z = y - apA * o; y = o; }
                L.lp += (y - L.lp) * (1.0f - dampC);
                const float wr = e[i] * 0.25f + fb * L.lp;
                L.buf[(size_t) L.w] = std::tanh (wr);
                L.w = (L.w + 1) % bufLen;
                acc[(size_t) c][(size_t) i] += y * gain;
            }
        }
    }

    void processModal (int c, const float* e, int n, const Settings& s, int mat)
    {
        const float mg = reso::materialGain[mat] / (float) nVoices;
        // colpo: oltre al segnale, un rumore che segue l'attacco del kick fa suonare sempre tutti i modi
        // (i modi sono stretti: senza questo suonerebbero solo se il kick ha armoniche proprio su quelle note)
        auto& st0 = noiseState[(size_t) c];
        const float aF = 1.0f - std::exp (-1.0f / (0.0005f * (float) sr)), aR = 1.0f - std::exp (-1.0f / (0.03f * (float) sr));
        auto& ex = exciteM[(size_t) c];
        for (int i = 0; i < n; ++i)
        {
            const float ax = std::abs (e[i]);
            st0.env += (ax > st0.env ? aF : aR) * (ax - st0.env);
            st0.slow += 0.0008f * (ax - st0.slow);
            st0.seed = st0.seed * 1664525u + 1013904223u;
            const float noise = ((float) (st0.seed >> 8) * (1.0f / 8388608.0f) - 1.0f);
            const float hit = juce::jmax (0.0f, st0.env - st0.slow);
            ex[(size_t) i] = e[i] + 1.5f * hit * noise;
        }
        for (int v = 0; v < nVoices; ++v)
        {
            float c1[reso::maxModes], c2[reso::maxModes], gi[reso::maxModes];
            const float base = freqs[(size_t) v] * reso::metalOctaveUp;
            for (int k = 0; k < reso::maxModes; ++k)
            {
                const float r0 = reso::materialRatio (mat, k);
                const float ratio = std::pow (r0, 1.0f + 0.25f * s.inharm);          // più Inharmonicity = più stonato
                const float f = base * ratio;
                if (f > 0.42f * (float) sr || f > 16000.0f) { c1[k] = c2[k] = gi[k] = 0.0f; continue; }
                const float t60 = juce::jmax (0.02f, s.decaySec) * std::pow (ratio, -(0.1f + 1.0f * s.damp));
                const float w = juce::MathConstants<float>::twoPi * f / (float) sr, r = std::exp (-6.91f / (t60 * (float) sr));
                c1[k] = 2.0f * r * std::cos (w); c2[k] = r * r;
                // normalizzato sull'ampiezza del colpo (non sull'energia): il volume non cambia con Decay, come la String
                gi[k] = std::pow (ratio, -0.25f) * std::sin (w) * 0.02f;
            }
            auto& st = modal[(size_t) c][(size_t) v];
            for (int i = 0; i < n; ++i)
            {
                double y = 0.0;
                for (int k = 0; k < reso::maxModes; ++k)
                {
                    const double o = (double) c1[k] * st.y1[k] - (double) c2[k] * st.y2[k] + (double) gi[k] * ex[(size_t) i];
                    st.y2[k] = st.y1[k]; st.y1[k] = o; y += o;
                }
                const float gain = (amountFrom + (s.amount - amountFrom) * (float) i / (float) n) * mg;
                acc[(size_t) c][(size_t) i] += std::tanh ((float) y * gain * 2.0f) * 0.5f;
            }
        }
    }

    struct Line { std::vector<float> buf; int w = 0; float lp = 0.0f; std::array<float, nAp> ap {}; };
    struct Modal { double y1[reso::maxModes] {}, y2[reso::maxModes] {}; };
    struct Noise { float env = 0.0f, slow = 0.0f; unsigned int seed = 0x2545F491u; };
    std::array<Noise, 2> noiseState {};
    std::array<std::vector<float>, 2> exciteM;
    std::array<std::array<Line, maxVoices>, 2> lines;
    std::array<std::array<Modal, maxVoices>, 2> modal {};
    std::array<std::vector<float>, 2> acc, excite;
    std::array<float, 2> strikeLp {}, strikeLp2 {}, envF {}, envS {};
    std::array<std::array<float, 2>, 2> cleanH {};
    float duckEnv = 0.0f, selfLow1 = 0.0f, selfLow2 = 0.0f;
    std::vector<float> inSnap;
    std::array<float, maxVoices> freqs {};
    int nVoices = 0, lastMaterial = -1;
    float lastAmount = -1.0f, amountFrom = 0.0f;
    double sr = 44100.0;
};

// ===================== Imager stereo a 4 bande =====================
// Tocca SOLO il lato (S = (L-R)/2): il centro (M, dove stanno kick e sub) non viene mai filtrato né sfasato.
// Il lato è diviso in 4 bande Linkwitz-Riley coerenti tra loro (la loro somma è piatta), ognuna con la sua
// larghezza 0% (mono esatto) .. 300%. Con tutte le bande al 100% è spento (identico); accendendolo o
// spegnendolo si dissolve in 30 ms.
class StereoImager
{
public:
    void prepare (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 1 };
        for (auto* f : { &x1, &x2, &x3, &ap1, &ap3 }) f->prepare (spec);
        x1.setType (juce::dsp::LinkwitzRileyFilterType::lowpass); x2.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
        x3.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
        ap1.setType (juce::dsp::LinkwitzRileyFilterType::allpass); ap3.setType (juce::dsp::LinkwitzRileyFilterType::allpass);
        for (auto& g : wS) g.reset (sr, 0.03);
        for (auto& x : xS) x.reset (sr, 0.05);
        fade = 0.0f; fadeStep = 1.0f / (float) juce::jmax (1.0, 0.03 * sr);
        reset(); idle = true;
    }
    void reset() { for (auto* f : { &x1, &x2, &x3, &ap1, &ap3 }) f->reset(); }

    void process (juce::AudioBuffer<float>& buf, const float* widths, const float* xHz, bool allowed)
    {
        if (buf.getNumChannels() < 2) return;
        bool active = allowed;
        if (active) { active = false; for (int b = 0; b < 4; ++b) active = active || std::abs (widths[b] - 1.0f) > 0.004f; }
        if (! active && fade <= 0.0f) { idle = true; return; }
        const float f1 = juce::jlimit (30.0f, 600.0f, xHz[0]);
        const float f2 = juce::jlimit (f1 * 1.5f, 6000.0f, xHz[1]);
        const float f3 = juce::jlimit (f2 * 1.5f, 18000.0f, xHz[2]);
        if (idle)
        {
            reset(); idle = false;
            xS[0].setCurrentAndTargetValue (f1); xS[1].setCurrentAndTargetValue (f2); xS[2].setCurrentAndTargetValue (f3);
            for (int b = 0; b < 4; ++b) wS[(size_t) b].setCurrentAndTargetValue (widths[b]);
        }
        xS[0].setTargetValue (f1); xS[1].setTargetValue (f2); xS[2].setTargetValue (f3);
        for (int b = 0; b < 4; ++b) wS[(size_t) b].setTargetValue (widths[b]);
        auto* L = buf.getWritePointer (0); auto* R = buf.getWritePointer (1);
        for (int i = 0; i < buf.getNumSamples(); ++i)
        {
            if ((i & 15) == 0)
            {
                const int step = i == 0 ? 0 : 16;
                const float a = xS[0].skip (step), b = xS[1].skip (step), c = xS[2].skip (step);
                x1.setCutoffFrequency (a); ap1.setCutoffFrequency (a); x2.setCutoffFrequency (b); x3.setCutoffFrequency (c); ap3.setCutoffFrequency (c);
            }
            fade = juce::jlimit (0.0f, 1.0f, fade + (active ? fadeStep : -fadeStep));
            const float m = 0.5f * (L[i] + R[i]), sd = 0.5f * (L[i] - R[i]);
            float lo, hi, b1, b2, b3, b4;
            x2.processSample (0, sd, lo, hi);
            lo = ap3.processSample (0, lo); hi = ap1.processSample (0, hi);     // somma delle bande piatta
            x1.processSample (0, lo, b1, b2);
            x3.processSample (0, hi, b3, b4);
            const float s2 = wS[0].getNextValue() * b1 + wS[1].getNextValue() * b2 + wS[2].getNextValue() * b3 + wS[3].getNextValue() * b4;
            const float so = sd + fade * (s2 - sd);
            L[i] = m + so; R[i] = m - so;
        }
    }
private:
    double sr = 44100.0;
    juce::dsp::LinkwitzRileyFilter<float> x1, x2, x3, ap1, ap3;
    std::array<juce::SmoothedValue<float>, 4> wS;
    std::array<juce::SmoothedValue<float>, 3> xS;
    float fade = 0.0f, fadeStep = 0.001f;
    bool idle = true;
};

// ===================== Pitch del rumble =====================
// Cambia l'intonazione del suono che entra nel rumble (±12 semitoni) con due "grani" che scorrono in un buffer
// (dissolvenza a campana). A ogni kick i grani ripartono allineati, così l'attacco entra pulito.
// A 0 semitoni è spento (il segnale passa identico).
class GrainShifter
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate; buf.assign (1 << 15, 0.0f); w = 0; phi = 0.5; amt = 0.0f;
        win = juce::jmax (64.0, 0.05 * sr);
        amtCoef = (float) (1.0 - std::exp (-1.0 / (0.01 * sr)));
    }
    void reset() { std::fill (buf.begin(), buf.end(), 0.0f); phi = 0.5; amt = 0.0f; }

    // io: segnale mono (sostituito); hitAge: 0 nel campione in cui inizia un kick
    void process (float* io, const int* hitAge, int n, float semis)
    {
        const bool on = std::abs (semis) > 0.01f;
        if (! on && amt <= 1.0e-4f) { amt = 0.0f; for (int i = 0; i < n; ++i) push (io[i]); return; }
        const double r = std::exp2 ((double) semis / 12.0), dphi = (1.0 - r) / win;
        const int L = (int) buf.size();
        for (int i = 0; i < n; ++i)
        {
            const float x = io[i];
            push (x);
            if (hitAge != nullptr && hitAge[i] == 0) phi = 0.5;           // il grano principale riparte dal kick
            float y = 0.0f;
            for (int k = 0; k < 2; ++k)
            {
                double p = phi + 0.5 * k; p -= std::floor (p);
                const double d = 2.0 + win * p;
                double rp = (double) (w - 1) - d; while (rp < 0) rp += L;
                const int i0 = (int) rp; const float fr = (float) (rp - i0);
                const float s = buf[(size_t) i0] + fr * (buf[(size_t) ((i0 + 1) % L)] - buf[(size_t) i0]);
                const float g = (float) std::sin (juce::MathConstants<double>::pi * p);
                y += g * g * s;
            }
            phi += dphi; phi -= std::floor (phi);
            amt += ((on ? 1.0f : 0.0f) - amt) * amtCoef;
            io[i] = x + amt * (y - x);
        }
    }
private:
    void push (float x) { buf[(size_t) w] = x; w = (w + 1) % (int) buf.size(); }
    double sr = 44100.0, phi = 0.5, win = 2205.0;
    std::vector<float> buf; int w = 0;
    float amt = 0.0f, amtCoef = 0.01f;
};
