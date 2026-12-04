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
    // l'ordine conta (è salvato nei progetti): i tipi nuovi sono in fondo, dopo "Custom IR"
    inline const char* const typeNames[] = { "Algorithmic", "Concrete Room", "Warehouse", "Tunnel", "Plate", "Metal Tank", "Bunker", "Custom IR",
                                             "Pitch Drop", "Gated", "Reverse" };
    constexpr int numTypes = 8, numTypesAll = 11, userType = 7;
    // I tipi generati entrano nella saturazione del rumble a un livello moderato (così Drive e il carattere
    // del tipo si sentono davvero), poi vengono riportati al volume giusto dopo i filtri.
    inline float generatedMakeup = 0.003f, generatedPost = 1.6f;

    // Risposte all'impulso sintetiche, pensate per essere DIVERSE NELLE BASSE (il rumble passa dal filtro Tone,
    // che tiene solo la parte grave): modi di stanza, risonanze, flutter, discesa di pitch, gate, reverse.
    // character 0..1 = quanto è marcato il carattere del tipo.
    inline juce::AudioBuffer<float> generate (int type, float size, float character, double sr)
    {
        juce::Random rnd (1234 + type);
        const float sizeS = 0.35f + 3.2f * size, ch = juce::jlimit (0.0f, 1.0f, character);
        const float twoPi = juce::MathConstants<float>::twoPi;
        float t60 = sizeS, fadeIn = 0.002f, dark = 0.6f, noiseAmp = 1.0f, lenS = 0.0f;
        struct Mode { float f, t60, amp; };
        std::vector<Mode> modes;
        switch (type)
        {
            case 1: // Concrete Room: coda corta + modi della stanza che rimbombano
                t60 = sizeS * 0.45f; dark = 0.55f; noiseAmp = 0.7f;
                modes = { { 48.f, sizeS * 0.7f, 1.0f }, { 67.f, sizeS * 0.6f, 0.8f }, { 96.f, sizeS * 0.5f, 0.6f } };
                break;
            case 2: // Warehouse: lunga, liscia, cresce dopo il colpo
                t60 = sizeS * 1.35f; fadeIn = 0.03f + 0.09f * ch; dark = 0.7f;
                modes = { { 41.f, sizeS * 1.2f, 0.35f } };
                break;
            case 3: // Tunnel: flutter grave (eco regolari ravvicinate), quasi intonato
                t60 = sizeS * 0.9f; dark = 0.6f; noiseAmp = 0.5f;
                break;
            case 4: // Plate: denso, attacco immediato, compatto e più chiaro
                t60 = sizeS * 0.5f; dark = 0.35f; fadeIn = 0.0005f;
                break;
            case 5: // Metal Tank: risonanze inarmoniche lunghe
                t60 = sizeS * 0.8f; dark = 0.5f; noiseAmp = 0.45f;
                modes = { { 58.f, sizeS * 1.4f, 0.9f }, { 87.f, sizeS * 1.2f, 0.8f }, { 131.f, sizeS * 1.0f, 0.7f },
                          { 173.f, sizeS * 0.9f, 0.55f }, { 227.f, sizeS * 0.8f, 0.45f } };
                break;
            case 6: // Bunker: un'unica frequenza grave enorme, molto scura e lunga
                t60 = sizeS * 1.6f; dark = 0.9f; fadeIn = 0.02f; noiseAmp = 0.6f;
                modes = { { 38.f, sizeS * 1.6f, 1.4f } };
                break;
            case 8: // Pitch Drop: una risonanza che scende di intonazione mentre decade
                t60 = sizeS * 0.9f; dark = 0.7f; noiseAmp = 0.35f;
                break;
            case 9: // Gated: coda piena che si taglia di colpo (più corta di un battito a tempi da hardtechno)
                t60 = 10.0f; dark = 0.6f; lenS = 0.08f + 0.35f * size;
                break;
            case 10: // Reverse: cresce verso la fine e si ferma
                t60 = 10.0f; dark = 0.65f; lenS = 0.1f + 0.3f * size;
                break;
            default: break;
        }
        if (lenS <= 0.0f) lenS = juce::jmin (6.0f, t60 * 1.2f);
        const int n = juce::jmax (64, (int) (lenS * sr));
        juce::AudioBuffer<float> b (1, n);
        auto* d = b.getWritePointer (0);

        // rumore filtrato che decade (base di ogni tipo); diventa più scuro col tempo
        float lp = 0.0f;
        const float lpA = std::exp (-twoPi * (60.0f + 900.0f * (1.0f - dark)) / (float) sr);
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) i / (float) sr;
            float env = std::exp (-6.9f * t / t60);
            if (type == 9) env = 1.0f - 0.35f * t / lenS;                                         // gate: quasi piatto
            if (type == 10) env = std::pow (t / lenS, 1.5f + 3.0f * ch);                          // reverse: sale
            if (t < fadeIn) env *= t / fadeIn;
            const float x = (rnd.nextFloat() * 2.0f - 1.0f) * env;
            const float a = juce::jmin (0.9995f, lpA + (1.0f - lpA) * 0.5f * juce::jmin (1.0f, t / t60));
            lp = lp * a + x * (1.0f - a);
            d[i] = lp * noiseAmp * 6.0f;
        }
        // modi / risonanze (seni che decadono): danno il carattere nelle basse
        const float modeGain = 0.25f + 1.5f * ch;
        for (auto& m : modes)
        {
            const float ph0 = rnd.nextFloat() * twoPi;
            for (int i = 0; i < n; ++i)
            {
                const float t = (float) i / (float) sr;
                float env = std::exp (-6.9f * t / m.t60);
                if (t < fadeIn * 2.0f) env *= t / (fadeIn * 2.0f);
                d[i] += modeGain * m.amp * 0.5f * env * std::sin (twoPi * m.f * t + ph0);
            }
        }
        if (type == 3)
        {
            // flutter: eco a passo regolare (40–60 Hz), alternate di segno
            const float f = 40.0f + 20.0f * ch; const int stepN = juce::jmax (1, (int) (sr / f));
            std::vector<float> src (d, d + n);
            float g = 0.55f + 0.35f * ch;
            for (int k = 1, off = stepN; off < n; ++k, off += stepN, g *= 0.93f)
                for (int i = off; i < n; ++i) d[i] += (k % 2 ? -1.0f : 1.0f) * g * src[(size_t) (i - off)] * 0.5f;
        }
        if (type == 8)
        {
            // risonanza che scende: da ~140 Hz a ~40 Hz (più marcato con Character)
            const float f0 = 90.0f + 70.0f * ch, f1 = 38.0f; float ph = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float t = (float) i / (float) sr, u = juce::jmin (1.0f, t / (t60 * 0.6f));
                const float f = f0 * std::pow (f1 / f0, u);
                ph += twoPi * f / (float) sr;
                float env = std::exp (-6.9f * t / t60); if (t < 0.004f) env *= t / 0.004f;
                d[i] += (0.8f + 0.8f * ch) * env * std::sin (ph);
            }
        }
        if (type == 9 || type == 10)
        {
            // taglio netto in fondo (3 ms per non fare click)
            const int f = juce::jmin (n, (int) (0.003 * sr));
            for (int i = 0; i < f; ++i) d[n - 1 - i] *= (float) i / (float) f;
        }
        // normalizza sull'energia delle basse (dove lavora il rumble): tutti i tipi a volume simile
        double e = 0.0; float l1 = 0.0f, l2 = 0.0f;
        const float la = std::exp (-twoPi * 250.0f / (float) sr);
        for (int i = 0; i < n; ++i) { l1 = l1 * la + d[i] * (1.0f - la); l2 = l2 * la + l1 * (1.0f - la); e += (double) l2 * l2; }
        // ritocco per tipo (misurato): tutti allo stesso livello con Drive a 0
        static const float trimDb[] = { 0, -4.6f, 0, 0, -1.0f, 0, 9.0f, 0, 1.0f, 0, -2.5f };
        const float trim = juce::Decibels::decibelsToGain (trimDb[juce::jlimit (0, 10, type)]);
        if (e > 0.0) b.applyGain ((float) (0.06 / std::sqrt (e / sr + 1.0e-12)) * trim);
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
    void loadGenerated (int type, float size, float character) { conv.loadImpulseResponse (rumbleir::generate (type, size, character, sr), sr, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no); }
    void loadFile (const juce::File& f) { conv.loadImpulseResponse (f, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::yes, 0, juce::dsp::Convolution::Normalise::yes); }
    double getSampleRate() const { return sr; }

    struct Settings
    {
        int type; float size, preMs, driveDb, tone, duckDepth, duckSeconds, level, bounce;
        const float* pulsePhase; // fase 0..1 del palleggio per ogni campione, nullptr = spento
        // Duck: attacco e hold in secondi, forma della risalita (0 lineare, 1 esponenziale, 2 veloce, 3 lenta, 4 a S)
        float duckAttS = 0.001f, duckHoldS = 0.0f; int duckShape = 1;
        // Bounce: forma (0 dente di sega, 1 esponenziale, 2 quadra, 3 triangolo), morbidezza (coefficiente per campione),
        // attenuazione lungo il battito (0..1) e durata di un battito in secondi
        int bounceShape = 0; float smooth = 0.08f, bounceDecay = 0.0f, beatS = 0.4f;
        const float* drawGain = nullptr;   // modalità Draw: guadagno 0..1 per campione (sostituisce Duck e Bounce)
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
            sub.multiplyBy (s.type == rumbleir::userType ? 5.0f : rumbleir::generatedMakeup);
        }

        const float g = juce::Decibels::decibelsToGain (s.driveDb);
        lp1.setCutoffFrequency (s.tone); lp2.setCutoffFrequency (s.tone);
        const float T = juce::jmax (0.01f, s.duckSeconds) * (float) sr;
        const float attN = juce::jmax (1.0f, s.duckAttS * (float) sr), holdN = s.duckHoldS * (float) sr;
        const float pDepth = s.bounce, pShape = 1.0f + 4.0f * s.bounce;
        const float lvl = s.level * ((s.type != 0 && s.type != rumbleir::userType) ? rumbleir::generatedPost : 1.0f);
        const float beatN = juce::jmax (1.0f, s.beatS * (float) sr);
        for (int i = 0; i < n; ++i)
        {
            float x = std::tanh (m[i] * g);
            x = hp.processSample (0, lp2.processSample (0, lp1.processSample (0, x)));
            if (s.drawGain != nullptr)
            {
                duck += (s.drawGain[i] - duck) * 0.05f;
                out[i] = x * duck * lvl;
                continue;
            }
            // ducking dal kick: giù in "attacco", resta giù per "hold", poi risale con la forma scelta
            const float age = (float) hitAge[i];
            float d;
            if (age < attN) d = 1.0f - s.duckDepth * (age / attN);
            else if (age < attN + holdN) d = 1.0f - s.duckDepth;
            else
            {
                const float t = juce::jlimit (0.0f, 1.0f, (age - attN - holdN) / T);
                float down;   // quanto resta abbassato (1 → 0 durante la risalita)
                switch (s.duckShape)
                {
                    case 0:  down = 1.0f - t; break;
                    case 2:  down = std::pow (1.0f - t, 3.5f); break;
                    case 3:  down = std::pow (1.0f - t, 0.5f); break;
                    case 4:  down = 1.0f - t * t * (3.0f - 2.0f * t); break;
                    default: down = std::pow (1.0f - t, 1.6f); break;
                }
                d = 1.0f - s.duckDepth * down;
            }
            duck += (d - duck) * 0.02f;
            // palleggio: ogni impulso a tempo il rumble crolla e rimbalza su
            float pg = 1.0f;
            if (s.pulsePhase != nullptr)
            {
                const float ph = s.pulsePhase[i];
                float dip;
                switch (s.bounceShape)
                {
                    case 1:  dip = std::exp (-6.0f * ph); break;
                    case 2:  dip = ph < 0.5f ? 1.0f : 0.0f; break;
                    case 3:  dip = 1.0f - std::abs (2.0f * ph - 1.0f); break;
                    default: dip = std::pow (1.0f - ph, pShape); break;
                }
                const float fade = 1.0f - s.bounceDecay * juce::jmin (1.0f, age / beatN);
                pg = 1.0f - pDepth * fade * dip;
            }
            pulse += (pg - pulse) * s.smooth;
            out[i] = x * duck * pulse * lvl;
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
