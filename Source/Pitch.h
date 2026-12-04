#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include <cmath>

// ===================== Punch Pitch =====================
// Cambia l'intonazione del punch (la parte sopra il Sub keep), con due algoritmi:
//  - Re-pitch: a ogni colpo rilegge il punch più veloce o più lento, come un campionatore.
//    Per alzarlo deve "leggere avanti", quindi lavora con un piccolo ritardo (lookahead) compensato dall'host.
//  - Freq shift: sposta tutte le frequenze della stessa quantità (suono metallico), senza ritardo.
// Glide: il pitch parte dal valore scelto e torna a zero nel tempo indicato dopo ogni colpo.
namespace pitch
{
    inline const char* const modeNames[] = { "Re-pitch", "Freq shift" };
    inline const char* const posNames[]  = { "Pre-dist", "Post-dist" };
    enum Mode { Repitch = 0, FreqShift = 1 };

    class PunchPitch
    {
    public:
        static constexpr int ringSize = 1 << 16, ringMask = ringSize - 1;

        void prepare (double sampleRate, int lookaheadSamples)
        {
            sr = sampleRate; L = lookaheadSamples;
            for (auto& r : ring) r.assign ((size_t) ringSize, 0.0f);
            maxLen = (int) (0.30 * sr); fadeLen = juce::jmax (1, (int) (0.025 * sr));
            xfadeLen = juce::jmax (1, (int) (0.010 * sr));
            rampLen = juce::jmax (1, (int) (0.002 * sr));
            gainCoef = (float) (1.0 - std::exp (-1.0 / (0.002 * sr)));
            corrDecay = (float) std::exp (-1.0 / (0.002 * sr));
            phaseInc = 0.0;
            reset();
        }
        void reset()
        {
            for (auto& r : ring) std::fill (r.begin(), r.end(), 0.0f);
            w = 0; nPending = 0; voices = {}; corr = {};
            sinceHit = 1 << 30; phase = 0.0;
            for (auto& s : hil) s = {};
        }
        int lookahead() const noexcept { return L; }

        // ---- Re-pitch, passo 1: scrive l'ingresso (tempo reale) e restituisce l'ingresso ritardato di L.
        // hits: 1 dove inizia un colpo (nel tempo dell'ingresso). cleanOut può essere nullptr.
        void push (const float* const* in, int nch, int n, const juce::uint8* hits, float* const* cleanOut)
        {
            for (int i = 0; i < n; ++i)
            {
                const auto wi = w + i;
                for (int ch = 0; ch < nch; ++ch) ring[(size_t) ch][(size_t) (wi & ringMask)] = in[ch][i];
                if (nch == 1) ring[1][(size_t) (wi & ringMask)] = in[0][i];
                if (hits != nullptr && hits[i] && nPending < (int) pending.size()) pending[(size_t) nPending++] = wi;
                if (cleanOut != nullptr)
                    for (int ch = 0; ch < nch; ++ch) cleanOut[ch][i] = ring[(size_t) ch][(size_t) ((wi - L) & ringMask)];
            }
            blockStart = w; w += n;
        }

        // ---- Re-pitch, passo 2: produce i campioni ritardati corrispondenti all'ultimo push.
        // semis: pitch in semitoni; stMod: modulazione per campione (in semitoni, può essere nullptr)
        // Anti-click: due voci. Se arriva un colpo mentre il punch precedente suona ancora, la voce vecchia
        // sfuma mentre la nuova entra (dissolvenza incrociata); la fine del punch sfuma con una curva morbida
        // e parte in anticipo quando la lettura sta per raggiungere l'ingresso. Ogni salto residuo viene
        // assorbito dal declicker (una correzione che si spegne in ~2 ms).
        void renderRepitch (float* const* out, int nch, int n, float semis, const float* stMod, float glideMs, float mix)
        {
            const float glideK = glideMs > 0.5f ? (float) (1.0 / (glideMs * 0.001 * sr)) : 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const juce::int64 o = blockStart + i - L;          // campione d'uscita (nel tempo dell'ingresso)
                const juce::int64 newest = blockStart + i;          // ultimo campione già arrivato a quell'istante
                while (nPending > 0 && pending[0] <= o)
                {
                    startVoice (o, nch, mix);
                    for (int j = 1; j < nPending; ++j) pending[(size_t) j - 1] = pending[(size_t) j];
                    --nPending;
                }
                for (int ch = 0; ch < nch; ++ch)
                {
                    const float pass = ring[(size_t) ch][(size_t) (o & ringMask)];
                    float y = pass + mix * (voiceSum ((size_t) ch, pass));
                    y += corr[(size_t) ch]; corr[(size_t) ch] *= corrDecay;
                    out[ch][i] = y;
                }
                for (auto& v : voices)
                {
                    if (! v.on) continue;
                    float st = semis * (glideK > 0.0f ? std::exp (-(float) v.k * glideK) : 1.0f);
                    if (stMod != nullptr) st += stMod[i];
                    st = juce::jlimit (-24.0f, 24.0f, st);
                    // all'attacco la velocità di lettura sale in ~2 ms: niente spigolo nella forma d'onda
                    const double target = std::exp2 (st / 12.0f);
                    const double rate = v.k < rampLen ? 1.0 + (target - 1.0) * smooth ((float) v.k / (float) rampLen) : target;
                    v.rp += rate; ++v.k;
                    const double limit = (double) newest - 3.0, oldest = (double) (newest - ringSize + 8);
                    // pitch in su: la lettura si avvicina all'ingresso; sfuma prima di arrivarci
                    if (v.df >= 0.0f && rate > 1.0 && (limit - v.rp) / (rate - 1.0) < (double) fadeLen) v.df = -1.0f / (float) fadeLen;
                    if (v.rp > limit) v.rp = limit;
                    if (v.rp < oldest) v.rp = oldest;
                    if (v.df >= 0.0f && v.k > maxLen) v.df = -1.0f / (float) fadeLen;
                    v.f += v.df;
                    if (v.f >= 1.0f) { v.f = 1.0f; if (v.df > 0.0f) v.df = 0.0f; }
                    if (v.f <= 0.0f) v.f = 0.0f;
                    v.g += (smooth (v.f) - v.g) * gainCoef;          // il volume della voce segue la dissolvenza senza spigoli
                    if (v.f <= 0.0f && v.g < 1.0e-4f) v.on = false;
                }
            }
        }

        // ---- Freq shift: sul posto, senza ritardo. hits nello stesso tempo del segnale.
        void freqShift (float* const* io, int nch, int n, const juce::uint8* hits, float semis, const float* stMod, float glideMs, float mix)
        {
            const float glideK = glideMs > 0.5f ? (float) (1.0 / (glideMs * 0.001 * sr)) : 0.0f;
            for (int i = 0; i < n; ++i)
            {
                if (hits != nullptr && hits[i]) sinceHit = 0;
                float st = semis * (glideK > 0.0f ? std::exp (-(float) juce::jmin (sinceHit, 1 << 24) * glideK) : 1.0f);
                if (stMod != nullptr) st += stMod[i];
                if (sinceHit < (1 << 30)) ++sinceHit;
                // spostamento in Hz equivalente all'intervallo intorno a 200 Hz (zona del punch)
                const double hz = 200.0 * (std::exp2 ((double) juce::jlimit (-24.0f, 24.0f, st) / 12.0) - 1.0);
                phase += hz / sr; phase -= std::floor (phase);
                const float c = (float) std::cos (juce::MathConstants<double>::twoPi * phase);
                const float s = (float) std::sin (juce::MathConstants<double>::twoPi * phase);
                for (int ch = 0; ch < nch; ++ch)
                {
                    const float x = io[ch][i];
                    float re, im;
                    hil[(size_t) ch].process (x, re, im);
                    io[ch][i] = x + mix * ((re * c - im * s) - x);
                }
            }
        }

    private:
        struct Voice { bool on = false; float f = 0.0f, df = 0.0f, g = 0.0f; int k = 0; double rp = 0.0; };
        static float smooth (float x) noexcept { return x * x * (3.0f - 2.0f * x); }

        float voiceSum (size_t ch, float pass) const noexcept
        {
            float acc = 0.0f;
            for (auto& v : voices) if (v.on) acc += v.g * (readAt (ch, v.rp) - pass);
            return acc;
        }

        void startVoice (juce::int64 o, int nch, float mix)
        {
            Voice* fresh = nullptr; Voice* playing = nullptr;
            for (auto& v : voices) { if (! v.on && fresh == nullptr) fresh = &v; else if (v.on && (playing == nullptr || v.f > playing->f)) playing = &v; }
            if (fresh == nullptr)
            {
                // entrambe le voci suonano: si ruba quella più debole, il suo contributo passa al declicker
                Voice* weak = (&voices[0] == playing) ? &voices[1] : &voices[0];
                for (int ch = 0; ch < nch; ++ch)
                {
                    const float pass = ring[(size_t) ch][(size_t) (o & ringMask)];
                    corr[(size_t) ch] += mix * weak->g * (readAt ((size_t) ch, weak->rp) - pass);
                }
                weak->on = false; fresh = weak;
            }
            *fresh = Voice {};
            fresh->on = true; fresh->rp = (double) o; fresh->k = 0;
            if (playing != nullptr)
            {
                // dissolvenza incrociata: la voce vecchia esce mentre la nuova entra
                playing->df = -playing->f / (float) xfadeLen;
                fresh->f = 0.0f; fresh->df = 1.0f / (float) xfadeLen;
            }
            else { fresh->f = 1.0f; fresh->df = 0.0f; fresh->g = 1.0f; }     // all'inizio la lettura coincide con l'ingresso: nessun salto
        }

        float readAt (size_t ch, double pos) const noexcept
        {
            const auto i1 = (juce::int64) std::floor (pos);
            const float t = (float) (pos - (double) i1);
            const auto& r = ring[ch];
            const float y0 = r[(size_t) ((i1 - 1) & ringMask)], y1 = r[(size_t) (i1 & ringMask)];
            const float y2 = r[(size_t) ((i1 + 1) & ringMask)], y3 = r[(size_t) ((i1 + 2) & ringMask)];
            // interpolazione Hermite a 4 punti
            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * t + c2) * t + c1) * t + y1;
        }

        // trasformatore di Hilbert a due catene di passa-tutto (coefficienti di O. Niemitalo): ~90° tra re e im
        struct Hilbert
        {
            float xa[4][2] {}, ya[4][2] {}, xb[4][2] {}, yb[4][2] {}, prev = 0.0f;
            static constexpr float a[4] = { 0.6923878f, 0.9360654322959f, 0.9882295226860f, 0.9987488452737f };
            static constexpr float b[4] = { 0.4021921162426f, 0.8561710882420f, 0.9722909545651f, 0.9952884791278f };
            static float stage (float x, float c, float (&xs)[2], float (&ys)[2])
            {
                const float y = c * (x + ys[1]) - xs[1];
                xs[1] = xs[0]; xs[0] = x; ys[1] = ys[0]; ys[0] = y;
                return y;
            }
            void process (float x, float& re, float& im)
            {
                float u = x;      for (int j = 0; j < 4; ++j) u = stage (u, a[j] * a[j], xa[j], ya[j]);
                float v = prev;   for (int j = 0; j < 4; ++j) v = stage (v, b[j] * b[j], xb[j], yb[j]);
                prev = x; re = u; im = v;
            }
        };

        double sr = 44100.0;
        int L = 0, maxLen = 13230, fadeLen = 1100, xfadeLen = 441, rampLen = 88;
        float corrDecay = 0.99f, gainCoef = 0.01f;
        std::array<Voice, 2> voices {};
        std::array<float, 2> corr {};
        std::array<std::vector<float>, 2> ring;
        juce::int64 w = 0, blockStart = 0;
        std::array<juce::int64, 8> pending {};
        int nPending = 0;
        int sinceHit = 1 << 30; double phase = 0.0, phaseInc = 0.0;
        std::array<Hilbert, 2> hil;
    };
}
