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
            maxLen = (int) (0.30 * sr); fadeLen = juce::jmax (1, (int) (0.012 * sr));
            phaseInc = 0.0;
            reset();
        }
        void reset()
        {
            for (auto& r : ring) std::fill (r.begin(), r.end(), 0.0f);
            w = 0; active = false; nPending = 0; f = 0.0f; fadingOut = false; k = 0; rp = 0.0;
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
        void renderRepitch (float* const* out, int nch, int n, float semis, const float* stMod, float glideMs, float mix)
        {
            const float glideK = glideMs > 0.5f ? (float) (1.0 / (glideMs * 0.001 * sr)) : 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const juce::int64 o = blockStart + i - L;          // campione d'uscita (nel tempo dell'ingresso)
                const juce::int64 newest = blockStart + i;          // ultimo campione già arrivato a quell'istante
                // inizia un nuovo punch quando l'uscita arriva al punto del colpo
                while (nPending > 0 && pending[0] <= o)
                {
                    active = true; fadingOut = false; f = 1.0f; k = 0; rp = (double) o;
                    for (int j = 1; j < nPending; ++j) pending[(size_t) j - 1] = pending[(size_t) j];
                    --nPending;
                }
                for (int ch = 0; ch < nch; ++ch)
                {
                    const float pass = ring[(size_t) ch][(size_t) (o & ringMask)];
                    float y = pass;
                    if (active)
                    {
                        const float res = readAt ((size_t) ch, rp);
                        y = pass + f * mix * (res - pass);
                    }
                    out[ch][i] = y;
                }
                if (active)
                {
                    float st = semis * (glideK > 0.0f ? std::exp (-(float) k * glideK) : 1.0f);
                    if (stMod != nullptr) st += stMod[i];
                    st = juce::jlimit (-24.0f, 24.0f, st);
                    rp += std::exp2 (st / 12.0f);
                    ++k;
                    const double limit = (double) newest - 3.0, oldest = (double) (newest - ringSize + 8);
                    if (rp > limit) { rp = limit; fadingOut = true; }     // ha raggiunto l'ingresso: torna al suono normale
                    if (rp < oldest) { rp = oldest; fadingOut = true; }
                    if (k > maxLen) fadingOut = true;
                    if (fadingOut) { f -= 1.0f / (float) fadeLen; if (f <= 0.0f) { f = 0.0f; active = false; } }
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
        int L = 0, maxLen = 13230, fadeLen = 530;
        std::array<std::vector<float>, 2> ring;
        juce::int64 w = 0, blockStart = 0;
        std::array<juce::int64, 8> pending {};
        int nPending = 0;
        bool active = false, fadingOut = false;
        float f = 0.0f; int k = 0; double rp = 0.0;
        int sinceHit = 1 << 30; double phase = 0.0, phaseInc = 0.0;
        std::array<Hilbert, 2> hil;
    };
}
