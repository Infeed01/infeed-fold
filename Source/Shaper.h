#pragma once
#include <cmath>
#include <algorithm>

// Modelli di distorsione di INFEED FOLD.
// x arriva già moltiplicato per il drive (e spostato dal bias); c = Character 0..1.
namespace fold
{
    enum Model { SineFold = 0, TriFold, Laser, SoftClip, HardClip, Diode, Rectify, Fuzz, Crush, Metal, NumModels };

    inline const char* const modelNames[] = { "Sine Fold", "Tri Fold", "Laser", "Soft Clip", "Hard Clip",
                                              "Diode", "Rectify", "Fuzz", "Crush", "Metal" };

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
    };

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
                const float y = ax / std::pow (1.0f + std::pow (ax, 2.0f * p), 1.0f / (2.0f * p));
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
        return process (model, x, c, s, 48000.0f);
    }
}
