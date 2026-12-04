#pragma once
#include <cmath>
#include <algorithm>

// Modelli di distorsione di INFEED FOLD.
// x arriva già moltiplicato per il drive (e spostato dal bias); c = Character 0..1.
namespace fold
{
    enum Model { SineFold = 0, TriFold, Laser, SoftClip, HardClip, Diode, Rectify, Fuzz, Crush, Metal, MetalLock, NumModels };

    inline const char* const modelNames[] = { "Sine Fold", "Tri Fold", "Laser", "Soft Clip", "Hard Clip",
                                              "Diode", "Rectify", "Fuzz", "Crush", "Metal", "Metal Lock" };

    constexpr float halfPi = 1.57079632679f;
    constexpr float twoPi  = 6.28318530718f;

    inline float triFold (float x) noexcept
    {
        float m = std::fmod (x + 1.0f, 4.0f);
        if (m < 0.0f) m += 4.0f;
        return 1.0f - std::abs (m - 2.0f);
    }

    // stato per i modelli che hanno memoria (Crush, Metal): uno per canale e per stadio
    struct State
    {
        float holdValue = 0.0f, holdCount = 0.0f;
        float phase = 0.0f;
        // Metal Lock: risonatori accordati (pitch fisso)
        static constexpr int nRes = 6;
        double y1[nRes] {}, y2[nRes] {}, c1[nRes] {}, c2[nRes] {}, gin[nRes] {};
        float lockHz = -1.0f, lockFs = -1.0f, lockC = -1.0f;
        float lockWant = 349.23f;
        float lockEnv = 0.0f, lockAtt = 0.1f, lockRel = 0.001f; unsigned int seed = 0x9e3779b9u;   // intonazione voluta (Hz): la imposta il processore dalla Key della pagina Resonance
    };

    // Metal Lock: un banco di risonatori a frequenze FISSE (rapporti inarmonici di una barra metallica) viene
    // eccitato da un rumore che segue il volume del kick, poi si somma alla piega. Il clangore resta sempre
    // sulla stessa nota mentre il kick scende di pitch (il Metal classico invece segue il kick e si sposta).
    inline float metalLock (float x, float c, State& st, float fs) noexcept
    {
        const float metalLockHz = st.lockWant;
        if (st.lockHz != metalLockHz || st.lockFs != fs || std::abs (st.lockC - c) > 0.005f)
        {
            static const float ratio[State::nRes] = { 1.0f, 2.32f, 4.25f, 6.63f, 9.38f, 12.5f };
            st.lockHz = metalLockHz; st.lockFs = fs; st.lockC = c;
            st.lockAtt = 1.0f - std::exp (-1.0f / (0.001f * fs)); st.lockRel = 1.0f - std::exp (-1.0f / (0.04f * fs));
            for (int k = 0; k < State::nRes; ++k)
            {
                const double f = (double) metalLockHz * ratio[k];
                const double t60 = (0.08 + 0.35 * c) / (1.0 + 0.4 * k);
                const double w = 6.283185307179586 * f / fs, r = std::exp (-6.91 / (t60 * fs));
                st.c1[k] = 2.0 * r * std::cos (w); st.c2[k] = r * r;
                const double weight = f < 0.45 * fs ? std::pow ((double) ratio[k], -0.9 + 0.8 * c) : 0.0;
                st.gin[k] = weight * std::sin (w) * std::sqrt (2.0 * (1.0 - r * r));
            }
        }
        const float a = std::sin (halfPi * x);
        // inviluppo del kick (attacco ~1 ms, rilascio ~40 ms) che modula un rumore bianco
        const float ax = std::min (std::abs (x), 2.0f);
        st.lockEnv += (ax > st.lockEnv ? st.lockAtt : st.lockRel) * (ax - st.lockEnv);
        st.seed = st.seed * 1664525u + 1013904223u;
        const float noise = ((float) (st.seed >> 8) * (1.0f / 8388608.0f) - 1.0f) * 1.732f;
        const float e = st.lockEnv * noise;
        double rsum = 0.0;
        for (int k = 0; k < State::nRes; ++k)
        {
            const double y = st.c1[k] * st.y1[k] - st.c2[k] * st.y2[k] + st.gin[k] * e;
            st.y2[k] = st.y1[k]; st.y1[k] = y; rsum += y;
        }
        const float m = 0.3f + 0.7f * c;
        return std::tanh (a * (1.0f - 0.5f * m) + m * 1.6f * (float) rsum);
    }

    // fs = frequenza di lavoro (già in oversampling)
    inline float process (int model, float x, float c, State& st, float fs) noexcept
    {
        switch (model)
        {
            case SineFold:
            {
                // c aggiunge una seconda piega: più armoniche alte
                const float a = std::sin (halfPi * x);
                return c <= 0.0f ? a : std::sin (halfPi * a * (1.0f + 2.5f * c));
            }
            case TriFold:
            {
                // c ammorbidisce gli spigoli della piega
                const float t = triFold (x);
                if (c <= 0.0f) return t;
                const float k = 1.0f + 6.0f * (1.0f - c);
                return std::tanh (k * t) / std::tanh (k);
            }
            case Laser:
            {
                const float a = std::sin (halfPi * x);
                return std::sin (halfPi * a * (1.0f + (0.2f + 1.6f * c) * std::abs (x)));
            }
            case SoftClip:
            {
                // c = durezza del ginocchio: da tanh morbido a quasi squadra
                const float p = 1.0f + 9.0f * c;
                const float ax = std::abs (x);
                // sopra 1 si usa la forma equivalente 1/(1+ax^-2p)^(1/2p): niente overflow (prima i picchi forti davano 0)
                const float y = ax <= 1.0f ? ax / std::pow (1.0f + std::pow (ax, 2.0f * p), 1.0f / (2.0f * p))
                                           : 1.0f / std::pow (1.0f + std::pow (ax, -2.0f * p), 1.0f / (2.0f * p));
                return std::copysign (y, x);
            }
            case HardClip:
            {
                // c abbassa la soglia: più piatto e più "digitale"
                const float t = 1.0f - 0.6f * c;
                return std::clamp (x, -t, t) / t;
            }
            case Diode:
            {
                // positivo morbido, negativo che taglia prima: asimmetria = armoniche pari, grasso
                const float k = 1.0f + 5.0f * c;
                return x >= 0.0f ? (1.0f - std::exp (-x))
                                 : -(1.0f - std::exp (x * k)) / k * (1.0f + 0.5f * c);
            }
            case Rectify:
            {
                // da semionda (c=0) a onda intera (c=1): sale di ottava, metallico
                const float s = std::tanh (x);
                const float h = std::max (s, 0.0f), f = std::abs (s);
                return 2.0f * (h + (f - h) * c) - (0.5f + 0.5f * c);
            }
            case Fuzz:
            {
                // due stadi asimmetrici molto spinti: quasi un'onda quadra sporca
                const float off = 0.15f + 0.5f * c;
                const float a = std::tanh (x + off) - std::tanh (off);
                return std::tanh ((3.0f + 6.0f * c) * a);
            }
            case Crush:
            {
                // riduzione di campionamento + bit: c più alto = più rovinato
                const float rate = 1.0f + c * c * (fs / 2000.0f);   // campioni tenuti
                st.holdCount += 1.0f;
                if (st.holdCount >= rate)
                {
                    st.holdCount -= rate;
                    const float levels = std::pow (2.0f, 14.0f - 11.0f * c);
                    st.holdValue = std::round (std::clamp (x, -1.0f, 1.0f) * levels) / levels;
                }
                return st.holdValue;
            }
            case Metal:
            {
                // piega sinusoidale modulata ad anello: clangore industriale
                const float freq = 80.0f * std::pow (40.0f, c);     // 80 Hz .. 3,2 kHz
                st.phase += freq / fs;
                if (st.phase >= 1.0f) st.phase -= 1.0f;
                const float a = std::sin (halfPi * x);
                const float ring = std::sin (twoPi * st.phase);
                return std::sin (halfPi * (a * (0.6f + 0.8f * ring)) * 1.6f);
            }
            case MetalLock: return metalLock (x, c, st, fs);
            default: return x;
        }
    }

    // versione senza memoria, per disegnare la curva
    inline float curve (int model, float x, float c) noexcept
    {
        State s; s.holdCount = 1e9f;
        if (model == Crush)
        {
            const float levels = std::pow (2.0f, 14.0f - 11.0f * c);
            return std::round (std::clamp (x, -1.0f, 1.0f) * levels) / levels;
        }
        if (model == Metal) return std::sin (halfPi * std::sin (halfPi * x) * 0.96f * 1.6f);
        if (model == MetalLock) return std::tanh (std::sin (halfPi * x) * 0.9f);
        return process (model, x, c, s, 48000.0f);
    }
}
