#pragma once
#include <cmath>
#include <algorithm>

// Modulatori di INFEED FOLD: Envelope (parte a ogni colpo) e LFO.
namespace mod
{
    // le nuove destinazioni vanno sempre in fondo: i progetti salvano l'indice
    enum Dest { DriveA = 0, CharA, Bias, DriveB, CharB, Tone, Mix, Pitch,
                RumbleLevel, RumbleDrive, RumbleTone, RumbleDepth,
                ResoAmount, ResoDecay, ResoDamp, NumDest };
    inline const char* const destNames[] = { "Drive A", "Character A", "Bias", "Drive B", "Character B", "Tone", "Mix", "Pitch",
                                             "Rumble Level", "Rumble Drive", "Rumble Tone", "Rumble Depth",
                                             "Reso Amount", "Reso Decay", "Reso Damp" };
    constexpr int numCurveDests = 8;   // la curva "Drive sul colpo" resta sulle destinazioni della distorsione
    constexpr int numSlots = 3;        // Envelope e LFO muovono fino a 3 destinazioni insieme

    // Envelope AHDS: a ogni colpo sale (Attack), resta (Hold), scende (Decay) fino al Sustain e resta lì fino al colpo dopo.
    struct Envelope
    {
        float value = 0.0f, start = 0.0f;
        int stage = 3;            // 0 attack, 1 hold, 2 decay, 3 sustain
        double t = 0.0;

        void trigger() noexcept { stage = 0; t = 0.0; start = value; }

        float next (double sr, float attMs, float holdMs, float decMs, float sus) noexcept
        {
            const double dt = 1.0 / sr;
            switch (stage)
            {
                case 0:
                {
                    const double a = std::max (0.0001, attMs * 0.001);
                    value = start + (1.0f - start) * (float) std::min (1.0, t / a);
                    if (t >= a) { stage = 1; t = 0.0; }
                    break;
                }
                case 1:
                    value = 1.0f;
                    if (t >= holdMs * 0.001) { stage = 2; t = 0.0; }
                    break;
                case 2:
                {
                    const double d = std::max (0.001, decMs * 0.001);
                    value = sus + (1.0f - sus) * (float) std::pow (0.001, t / d);   // -60 dB in "Decay"
                    if (t >= d) { stage = 3; t = 0.0; }
                    break;
                }
                default: value = sus; break;
            }
            t += dt;
            return value;
        }
    };

    enum LfoShape { Sine = 0, Triangle, SawUp, SawDown, Square, SampleHold, NumShapes };
    inline const char* const lfoShapeNames[] = { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H" };
    inline const char* const lfoSyncNames[] = { "Hz (free)", "1 Bar", "1/2", "1/4", "1/8", "1/16", "1/32", "1/8T", "1/16T", "2 Bars", "4 Bars" };
    inline constexpr double lfoSyncBeats[] = { 0.0, 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 1.0 / 6.0, 8.0, 16.0 };

    struct Lfo
    {
        double phase = 0.0;
        float sh = 0.0f; int lastCycle = -1;
        unsigned rng = 22222u;

        float shapeAt (int shape, double ph) noexcept
        {
            const double p = ph - std::floor (ph);
            switch (shape)
            {
                case Sine:     return (float) std::sin (p * 6.283185307179586);
                case Triangle: return (float) (p < 0.5 ? 4.0 * p - 1.0 : 3.0 - 4.0 * p);
                case SawUp:    return (float) (2.0 * p - 1.0);
                case SawDown:  return (float) (1.0 - 2.0 * p);
                case Square:   return p < 0.5 ? 1.0f : -1.0f;
                case SampleHold:
                {
                    const int cyc = (int) std::floor (ph);
                    if (cyc != lastCycle) { lastCycle = cyc; rng = rng * 1664525u + 1013904223u; sh = (float) ((rng >> 8) & 0xFFFF) / 32767.5f - 1.0f; }
                    return sh;
                }
                default: return 0.0f;
            }
        }
    };
}
