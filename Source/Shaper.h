#pragma once
#include <cmath>
#include <algorithm>

// Curve di distorsione di INFEED FOLD.
// x arriva già moltiplicato per il drive e spostato dal bias.
namespace fold
{
    enum Shape { SineFold = 0, TriFold, Laser, Tanh, Hard, NumShapes };

    constexpr float halfPi = 1.57079632679f;

    inline float triFold (float x) noexcept
    {
        // piega lineare ogni volta che si supera ±1
        float m = std::fmod (x + 1.0f, 4.0f);
        if (m < 0.0f) m += 4.0f;
        return 1.0f - std::abs (m - 2.0f);
    }

    inline float process (int shape, float x) noexcept
    {
        switch (shape)
        {
            case SineFold: return std::sin (halfPi * x);
            case TriFold:  return triFold (x);
            case Laser:
            {
                // doppia piega: la seconda si stringe man mano che il segnale cresce -> metallico, "laser"
                const float a = std::sin (halfPi * x);
                return std::sin (halfPi * a * (1.0f + 0.6f * std::abs (x)));
            }
            case Tanh:     return std::tanh (x);
            case Hard:     return std::clamp (x, -1.0f, 1.0f);
            default:       return x;
        }
    }
}
