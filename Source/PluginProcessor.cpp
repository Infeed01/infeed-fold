#include "PluginProcessor.h"
#include "PluginEditor.h"
#if JUCE_WEB_BROWSER
 #include "WebEditor.h"
#endif

using APVTS = juce::AudioProcessorValueTreeState;

static juce::String hzText (float v)
{
    return v >= 1000.0f ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz";
}

static juce::StringArray modelList()
{
    juce::StringArray s;
    for (auto* n : fold::modelNames) s.add (n);
    return s;
}

APVTS::ParameterLayout FoldProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    using F = AudioParameterFloat; using A = AudioParameterFloatAttributes;

    auto db  = A().withLabel ("dB").withStringFromValueFunction ([] (float v, int) { return String (std::abs (v) < 0.05f ? 0.0f : v, 1) + " dB"; });
    auto pct = A().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v)) + " %"; });
    auto bip = A().withStringFromValueFunction ([] (float v, int) { return (v > 0 ? "+" : "") + String (juce::roundToInt (v)) + " %"; });
    auto ch  = A().withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v * 100.0f)) + " %"; });

    // --- stadio A (id originali della v1, per riaprire i progetti vecchi)
    p.push_back (std::make_unique<F> (ParameterID { "drive", 1 }, "Drive A", NormalisableRange<float> (0.0f, 48.0f, 0.01f), 0.0f, db));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "shape", 1 }, "Model A", modelList(), (int) fold::Model::SoftClip));
    p.push_back (std::make_unique<F> (ParameterID { "charA", 2 }, "Character A", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f, ch));
    p.push_back (std::make_unique<F> (ParameterID { "bias", 1 }, "Bias", NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f,
        A().withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v * 100.0f)) + " %"; })));

    // --- stadio B
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "stageB", 2 }, "Stage B", false));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "shapeB", 2 }, "Model B", modelList(), 3));
    p.push_back (std::make_unique<F> (ParameterID { "driveB", 2 }, "Drive B", NormalisableRange<float> (0.0f, 36.0f, 0.01f), 0.0f, db));
    p.push_back (std::make_unique<F> (ParameterID { "charB", 2 }, "Character B", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f, ch));

    // --- dinamica e colore prima della distorsione
    p.push_back (std::make_unique<F> (ParameterID { "transient", 2 }, "Transient", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 0.0f, bip));
    p.push_back (std::make_unique<F> (ParameterID { "tail", 2 }, "Tail Drive", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 0.0f, bip));
    NormalisableRange<float> focusR (40.0f, 5000.0f, 1.0f); focusR.setSkewForCentre (300.0f);
    p.push_back (std::make_unique<F> (ParameterID { "focusFreq", 2 }, "Focus Freq", focusR, 150.0f,
        A().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return hzText (v); })));
    p.push_back (std::make_unique<F> (ParameterID { "focusGain", 2 }, "Focus Gain", NormalisableRange<float> (-12.0f, 18.0f, 0.1f), 0.0f, db));
    // tipo del Focus: campana (com'era) oppure filtro prima della distorsione; nei filtri "Focus dB" fa da risonanza
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "focusType", 8 }, "Focus Type",
                                                         StringArray { "Peak", "Low cut", "High cut", "Band" }, 0));

    // --- Punch Pitch (sopra il Sub keep)
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "pitchOn", 7 }, "Pitch On", false, juce::AudioParameterBoolAttributes().withAutomatable (false)));
    { StringArray m; for (auto* n : pitch::modeNames) m.add (n);
      p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "pitchMode", 7 }, "Pitch Mode", m, 0, juce::AudioParameterChoiceAttributes().withAutomatable (false))); }
    { StringArray m; for (auto* n : pitch::posNames) m.add (n);
      p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "pitchPos", 7 }, "Pitch Position", m, 0, juce::AudioParameterChoiceAttributes().withAutomatable (false))); }
    p.push_back (std::make_unique<F> (ParameterID { "pitchSemi", 7 }, "Pitch", NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f,
        A().withLabel ("st").withStringFromValueFunction ([] (float v, int) { return (v > 0.0049f ? "+" : "") + String (std::abs (v) < 0.005f ? 0.0f : v, 2) + " st"; })));
    NormalisableRange<float> glR (0.0f, 500.0f, 1.0f); glR.setSkewForCentre (80.0f);
    p.push_back (std::make_unique<F> (ParameterID { "pitchGlide", 7 }, "Pitch Glide", glR, 0.0f,
        A().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return v < 0.5f ? String ("Off") : String (juce::roundToInt (v)) + " ms"; })));
    p.push_back (std::make_unique<F> (ParameterID { "pitchMix", 7 }, "Pitch Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, pct));

    // --- sub pulito
    NormalisableRange<float> subRange (0.0f, 300.0f, 1.0f); subRange.setSkewForCentre (90.0f);
    p.push_back (std::make_unique<F> (ParameterID { "sub", 1 }, "Sub Keep", subRange, 0.0f,
        A().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v < 20.0f ? String ("Off") : hzText (v); })));
    auto lvl = A().withLabel ("dB").withStringFromValueFunction ([] (float v, int) { return v <= -59.9f ? String ("-inf") : String (v, 1) + " dB"; });
    p.push_back (std::make_unique<F> (ParameterID { "subGain", 6 }, "Sub Level", NormalisableRange<float> (-60.0f, 24.0f, 0.1f, 2.0f), 0.0f, lvl));
    p.push_back (std::make_unique<F> (ParameterID { "highGain", 6 }, "High Level", NormalisableRange<float> (-60.0f, 24.0f, 0.1f, 2.0f), 0.0f, lvl));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "subMono", 2 }, "Sub Mono", true));

    // --- uscita
    NormalisableRange<float> toneRange (800.0f, 22000.0f, 1.0f); toneRange.setSkewForCentre (5000.0f);
    p.push_back (std::make_unique<F> (ParameterID { "tone", 1 }, "Tone", toneRange, 22000.0f,
        A().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v >= 21000.0f ? String ("Off") : hzText (v); })));
    p.push_back (std::make_unique<F> (ParameterID { "gate", 2 }, "Gate", NormalisableRange<float> (-80.0f, -10.0f, 0.1f), -80.0f,
        A().withLabel ("dB").withStringFromValueFunction ([] (float v, int) { return v <= -79.9f ? String ("Off") : String (juce::roundToInt (v)) + " dB"; })));
    p.push_back (std::make_unique<F> (ParameterID { "mix", 1 }, "Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "out", 1 }, "Output", NormalisableRange<float> (-24.0f, 12.0f, 0.01f), 0.0f, db));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "clipMode", 2 }, "Out Clip", StringArray { "Off", "Soft", "Hard" }, 0));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "os", 1 }, "Oversampling", StringArray { "1x", "2x", "4x", "8x" }, 2, juce::AudioParameterChoiceAttributes().withAutomatable (false)));

    // --- Rumble Engine
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "rumbleOn", 3 }, "Rumble On", false));
    p.push_back (std::make_unique<F> (ParameterID { "rumbleLevel", 3 }, "Rumble Level", NormalisableRange<float> (-36.0f, 6.0f, 0.1f), -10.0f, db));
    p.push_back (std::make_unique<F> (ParameterID { "rumbleSize", 3 }, "Rumble Size", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.7f, ch));
    p.push_back (std::make_unique<F> (ParameterID { "rumbleDrive", 3 }, "Rumble Drive", NormalisableRange<float> (0.0f, 36.0f, 0.1f), 12.0f, db));
    NormalisableRange<float> rtR (60.0f, 1200.0f, 1.0f); rtR.setSkewForCentre (250.0f);
    p.push_back (std::make_unique<F> (ParameterID { "rumbleTone", 3 }, "Rumble Tone", rtR, 260.0f,
        A().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return hzText (v); })));
    p.push_back (std::make_unique<F> (ParameterID { "rumbleDuck", 3 }, "Rumble Depth", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, pct));
    {
        StringArray types; for (auto* n : rumbleir::typeNames) types.add (n);
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "rumbleType", 4 }, "Rumble Type", types, rumbleir::Hall));
    }
    p.push_back (std::make_unique<F> (ParameterID { "rumblePitch", 14 }, "Rumble Pitch", NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f,
        A().withLabel ("st").withStringFromValueFunction ([] (float v, int) { return (v > 0.005f ? "+" : "") + String (std::abs (v) < 0.005f ? 0.0f : v, 2) + " st"; })));
    p.push_back (std::make_unique<F> (ParameterID { "rumblePre", 4 }, "Rumble Pre-delay", NormalisableRange<float> (0.0f, 250.0f, 0.1f), 0.0f,
        A().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v)) + " ms"; })));
    p.push_back (std::make_unique<F> (ParameterID { "rumbleChar", 10 }, "Rumble Character", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f, pct));
    { StringArray m; for (auto* n : rumbleir::satNames) m.add (n);
      p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "rumbleSat", 11 }, "Rumble Saturation", m, 1)); }
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "rumbleDrawLen", 10 }, "Rumble Draw Length",
        StringArray { "1 Beat", "2 Beats", "1 Bar" }, 0));

    // --- Risonanza in tonalità
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "resoOn", 3 }, "Reso On", false));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "resoKey", 3 }, "Reso Key",
        StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 5));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "resoOct", 3 }, "Reso Octave", StringArray { "1", "2", "3", "4" }, 1));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "resoChord", 3 }, "Reso Chord",
        StringArray { "Root", "Root + 5th", "Root + Oct", "Minor", "Major" }, 1));
    p.push_back (std::make_unique<F> (ParameterID { "resoAmount", 3 }, "Reso Amount", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 35.0f, pct));
    NormalisableRange<float> rdR (50.0f, 4000.0f, 1.0f); rdR.setSkewForCentre (600.0f);
    p.push_back (std::make_unique<F> (ParameterID { "resoDecay", 3 }, "Reso Decay", rdR, 700.0f,
        A().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v)) + " ms"; })));
    p.push_back (std::make_unique<F> (ParameterID { "resoDamp", 3 }, "Reso Damp", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 45.0f, pct));
    {
        // imager stereo a 4 bande (larghezza del lato per banda, 100% = invariato)
        const char* wn[4] = { "Width Low", "Width Low-Mid", "Width High-Mid", "Width High" };
        for (int b = 0; b < 4; ++b)
            p.push_back (std::make_unique<F> (ParameterID { "imgW" + juce::String (b + 1), 13 }, wn[b], NormalisableRange<float> (0.0f, 300.0f, 0.1f), 100.0f, pct));
        const float xd[3] = { 150.0f, 800.0f, 5000.0f }; const char* xn[3] = { "Width Split 1", "Width Split 2", "Width Split 3" };
        for (int b = 0; b < 3; ++b)
        {
            NormalisableRange<float> r (40.0f, 16000.0f, 1.0f); r.setSkewForCentre (800.0f);
            p.push_back (std::make_unique<F> (ParameterID { "imgX" + juce::String (b + 1), 13 }, xn[b], r, xd[b],
                A().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return hzText (v); })));
        }
    }
    { StringArray m; for (auto* n : reso::materialNames) m.add (n);
      p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "resoMaterial", 12 }, "Reso Material", m, 0)); }
    p.push_back (std::make_unique<F> (ParameterID { "resoInharm", 12 }, "Reso Inharmonicity", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "resoStrike", 12 }, "Reso Strike", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f, pct));
    p.push_back (std::make_unique<F> (ParameterID { "resoClean", 12 }, "Reso Clean", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, pct));

    // --- ordine stadi, bypass
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "swapStages", 6 }, "Stage B First", false));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 6 }, "Bypass", false));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "rumbleInv", 9 }, "Rumble Invert", false));

    StringArray dests; for (auto* n : mod::destNames) dests.add (n);
    auto ms = [] (float v, int) { return v < 10.0f ? String (v, 1) + " ms" : String (juce::roundToInt (v)) + " ms"; };
    // --- Envelope (parte a ogni colpo)
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "envOn", 6 }, "Env On", false));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "envDest", 6 }, "Env Target", dests, 0));
    p.push_back (std::make_unique<F> (ParameterID { "envDepth", 6 }, "Env Depth", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 50.0f, bip));
    NormalisableRange<float> attR (0.1f, 500.0f, 0.1f); attR.setSkewForCentre (20.0f);
    p.push_back (std::make_unique<F> (ParameterID { "envAtt", 6 }, "Env Attack", attR, 2.0f, A().withLabel ("ms").withStringFromValueFunction (ms)));
    NormalisableRange<float> holdR (0.0f, 500.0f, 0.1f); holdR.setSkewForCentre (50.0f);
    p.push_back (std::make_unique<F> (ParameterID { "envHold", 6 }, "Env Hold", holdR, 20.0f, A().withLabel ("ms").withStringFromValueFunction (ms)));
    NormalisableRange<float> decR (5.0f, 3000.0f, 0.1f); decR.setSkewForCentre (250.0f);
    p.push_back (std::make_unique<F> (ParameterID { "envDec", 6 }, "Env Decay", decR, 250.0f, A().withLabel ("ms").withStringFromValueFunction (ms)));
    p.push_back (std::make_unique<F> (ParameterID { "envSus", 6 }, "Env Sustain", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, pct));
    // --- LFO
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "lfoOn", 6 }, "LFO On", false));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "lfoDest", 6 }, "LFO Target", dests, 1));
    p.push_back (std::make_unique<F> (ParameterID { "lfoDepth", 6 }, "LFO Depth", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 30.0f, bip));
    { StringArray sh; for (auto* n : mod::lfoShapeNames) sh.add (n);
      p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "lfoShape", 6 }, "LFO Shape", sh, 0)); }
    { StringArray sy; for (auto* n : mod::lfoSyncNames) sy.add (n);
      p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "lfoSync", 6 }, "LFO Sync", sy, 3)); }
    NormalisableRange<float> rateR (0.05f, 40.0f, 0.01f); rateR.setSkewForCentre (2.0f);
    p.push_back (std::make_unique<F> (ParameterID { "lfoRate", 6 }, "LFO Rate", rateR, 2.0f,
        A().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return String (v, v < 10 ? 2 : 1) + " Hz"; })));
    p.push_back (std::make_unique<F> (ParameterID { "lfoPhase", 6 }, "LFO Phase", NormalisableRange<float> (0.0f, 360.0f, 1.0f), 0.0f,
        A().withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v)) + juce::String::fromUTF8 ("\u00b0"); })));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "lfoRetrig", 6 }, "LFO Retrig", false));
    // Target 2 e 3 di Envelope e LFO (Off = spento)
    {
        StringArray d2 { "Off" }; d2.addArray (dests);
        for (auto* src : { "env", "lfo" })
            for (int k = 2; k <= mod::numSlots; ++k)
            {
                const String S (src), nm (S == "env" ? "Env" : "LFO");
                p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { S + "Dest" + String (k), 15 }, nm + " Target " + String (k), d2, 0));
                p.push_back (std::make_unique<F> (ParameterID { S + "Depth" + String (k), 15 }, nm + " Depth " + String (k),
                                                  NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 50.0f, bip));
            }
    }

    // --- Drive sul colpo (curva stile LFO)
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "curveOn", 3 }, "Curve On", false));
    NormalisableRange<float> clR (40.0f, 2000.0f, 1.0f); clR.setSkewForCentre (300.0f);
    p.push_back (std::make_unique<F> (ParameterID { "curveLen", 3 }, "Curve Length", clR, 350.0f,
        A().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v)) + " ms"; })));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "curveSync", 5 }, "Curve Sync",
        StringArray { "Free (ms)", "1/16", "1/8", "1/4", "1/2", "1 Bar" }, 0));
    { StringArray cd; for (int i = 0; i < mod::numCurveDests; ++i) cd.add (mod::destNames[i]);
      p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "curveDest", 5 }, "Curve Target", cd, 0)); }
    p.push_back (std::make_unique<F> (ParameterID { "curveDepth", 5 }, "Curve Depth", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 100.0f, bip));

    // --- Layer Lock: allinea questo layer al sub che arriva in sidechain
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "lockOn", 14 }, "Layer Lock On", false, juce::AudioParameterBoolAttributes().withAutomatable (false)));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "lockInv", 14 }, "Lock Polarity", false));
    p.push_back (std::make_unique<F> (ParameterID { "lockRot", 14 }, "Lock Rotate", NormalisableRange<float> (-90.0f, 90.0f, 0.1f), 0.0f,
        A().withStringFromValueFunction ([] (float v, int) { return (v > 0.049f ? "+" : "") + String (v, 1) + juce::String::fromUTF8 ("\u00b0"); })));
    p.push_back (std::make_unique<F> (ParameterID { "lockDelay", 14 }, "Lock Delay", NormalisableRange<float> (-LayerLock::maxDelayMs, LayerLock::maxDelayMs, 0.001f), 0.0f,
        A().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return (v > 0.0005f ? "+" : "") + String (v, 2) + " ms"; })));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "lockLearnTime", 14 }, "Learn Delay", true, juce::AudioParameterBoolAttributes().withAutomatable (false)));

    return { p.begin(), p.end() };
}

void FoldProcessor::rebuildLut()
{
    const juce::SpinLock::ScopedLockType wl (lutWriteLock);
    std::vector<curve::Node> n;
    { const juce::ScopedLock sl (curveLock); n = curveNodes; }
    const int next = 1 - lutIndex.load();
    for (int i = 0; i <= lutSize; ++i) curveLut[(size_t) next][(size_t) i] = curve::eval (n, (float) i / (float) lutSize);
    lutIndex.store (next);
}

void FoldProcessor::setCurve (const std::vector<curve::Node>& nodes)
{
    // niente scritture sul ValueTree qui: setCurve può arrivare da qualsiasi thread (anche dall'host).
    // La curva entra nello stato solo in getStateInformation, su una copia.
    { const juce::ScopedLock sl (curveLock); curveNodes = nodes; }
    rebuildLut();
    ++curveVersion;
}

void FoldProcessor::setRumbleCurve (const std::vector<curve::Node>& nodes)
{
    { const juce::ScopedLock sl (curveLock); rumbleCurveNodes = nodes; }
    const juce::SpinLock::ScopedLockType wl (lutWriteLock);
    const int next = 1 - rcIndex.load();
    for (int i = 0; i <= rcSize; ++i) rcLut[(size_t) next][(size_t) i] = 0.5f * (curve::eval (nodes, (float) i / (float) rcSize) + 1.0f);
    rcIndex.store (next);
    ++rumbleCurveVersion;
}

std::vector<curve::Node> FoldProcessor::defaultRumbleCurve()
{
    // forma di partenza: giù sul colpo, risale, con due piccoli rimbalzi
    return { { 0.0f, -1.0f, 0.0f }, { 0.04f, -1.0f, -0.5f }, { 0.45f, 0.9f, 0.0f }, { 0.5f, 0.2f, -0.4f }, { 0.75f, 0.9f, 0.0f }, { 1.0f, 1.0f, 0.0f } };
}

// ---------- preset ----------
const std::vector<Preset>& FoldProcessor::presets()
{
    // nel plugin resta solo Init: i preset veri sono le bank in ~/Music/INFEED/FORGE KICK/Presets
    static const std::vector<Preset> list { { "Init", { } } };
    return list;
}

// i vecchi preset di fabbrica: non più nel plugin, solo materiale di prova per i test
const std::vector<Preset>& FoldProcessor::testPresets()
{
    using M = fold::Model;
    static const std::vector<Preset> list {
        { "Init", { } },
        { "Industrial Rumble", { {"shape",M::Diode},{"drive",20},{"charA",.5f},{"stageB",1},{"shapeB",M::Laser},{"driveB",8},{"charB",.4f},
                                 {"tail",60},{"focusFreq",120},{"focusGain",6},{"sub",70},{"tone",9000},{"gate",-60} } },
        { "Laser Punch",       { {"shape",M::Laser},{"drive",16},{"charA",.6f},{"transient",40},{"sub",60},{"tone",12000} } },
        { "Warehouse Tail",    { {"shape",M::SineFold},{"drive",24},{"charA",.5f},{"stageB",1},{"shapeB",M::SoftClip},{"driveB",6},{"charB",.6f},
                                 {"tail",80},{"sub",80},{"gate",-55} } },
        { "Metal Clank",       { {"shape",M::Metal},{"drive",14},{"charA",.45f},{"stageB",1},{"shapeB",M::HardClip},{"driveB",4},{"charB",.2f},
                                 {"transient",30},{"sub",90},{"tone",10000} } },
        { "Crushed Concrete",  { {"shape",M::Crush},{"drive",12},{"charA",.5f},{"stageB",1},{"shapeB",M::Fuzz},{"driveB",3},{"charB",.3f},
                                 {"sub",70},{"tone",8000} } },
        { "Rectified Hit",     { {"shape",M::Rectify},{"drive",10},{"charA",.8f},{"stageB",1},{"shapeB",M::TriFold},{"driveB",6},{"charB",.3f},{"sub",60} } },
        { "Fuzz Hammer",       { {"shape",M::Fuzz},{"drive",18},{"charA",.4f},{"tail",-40},{"sub",70},{"tone",7000} } },
        { "Rumble Warehouse",  { {"shape",M::Diode},{"drive",16},{"charA",.5f},{"sub",70},{"tone",10000},
                                 {"rumbleOn",1},{"rumbleLevel",-8},{"rumbleSize",.75f},{"rumbleDrive",14},{"rumbleTone",240},{"rumbleDuck",90},
                                 {"rumbleType",rumbleir::Hall} } },
        { "Rolling Bunker",    { {"shape",M::SineFold},{"drive",14},{"charA",.4f},{"sub",70},{"tone",9000},
                                 {"rumbleOn",1},{"rumbleLevel",-6},{"rumbleSize",.8f},{"rumbleDrive",18},{"rumbleTone",200},{"rumbleDuck",95},
                                 {"rumbleType",rumbleir::Room},{"rumblePre",20} } },
        { "Tuned Steel (F)",   { {"shape",M::Laser},{"drive",14},{"charA",.4f},{"sub",70},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",1},{"resoChord",1},{"resoAmount",40},{"resoDecay",700},{"resoDamp",40} } },
        { "Shaped Hit",        { {"shape",M::SineFold},{"drive",10},{"charA",.4f},{"sub",70},{"curveOn",1},{"curveLen",350},{"curveDepth",60} }, 3 },
        { "Bouncing Body",     { {"shape",M::Laser},{"drive",12},{"charA",.5f},{"sub",70},{"curveOn",1},{"curveSync",3},{"curveDepth",70} }, 5 },
    };
    return list;
}

int FoldProcessor::getNumPrograms() { return numFactoryPresets() + userPresets.size(); }
const juce::String FoldProcessor::getProgramName (int i)
{
    if (juce::isPositiveAndBelow (i, numFactoryPresets())) return presets()[(size_t) i].name;
    if (isUserPreset (i)) return userPresets[i - numFactoryPresets()].getFileNameWithoutExtension();
    return {};
}

void FoldProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms())) return;
    // alcuni host richiamano il programma corrente da soli: non deve cancellare le modifiche dell'utente
    // (dall'interfaccia invece si può ricaricare lo stesso preset: reloadProgram)
    if (index == currentProgram && ! forceReload) return;
    forceReload = false;
    if (isUserPreset (index))
    {
        if (auto xml = juce::XmlDocument::parse (userPresets[index - numFactoryPresets()]))
        {
            currentProgram = index;
            applyPresetState (juce::ValueTree::fromXml (*xml), false);
            history.undo.clear(); history.redo.clear();
        }
        return;
    }
    currentProgram = index;
    applyPreset (presets()[(size_t) index], false);
}

void FoldProcessor::loadTestPreset (int index)
{
    if (juce::isPositiveAndBelow (index, (int) testPresets().size())) applyPreset (testPresets()[(size_t) index], index > 0);
}

void FoldProcessor::applyPreset (const Preset& pr, bool legacyDefaults)
{
    // prima tutto ai valori di default, poi i valori del preset
    for (auto* prm : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
            if (r->getParameterID() != "os" && r->getParameterID() != "bypass" && ! isLockParam (r->getParameterID())) r->setValueNotifyingHost (r->getDefaultValue());
    // i preset di fabbrica sono stati creati con i vecchi default (Laser, Drive 12/6 dB, Output -6 dB)
    if (legacyDefaults)
        for (auto [id, v] : std::initializer_list<std::pair<const char*, float>> { {"shape", (float) fold::Model::Laser}, {"drive", 12.0f}, {"driveB", 6.0f}, {"out", -6.0f} })
            if (auto* r = apvts.getParameter (id)) r->setValueNotifyingHost (r->convertTo0to1 (v));
    for (auto& [id, v] : pr.values)
        if (auto* r = apvts.getParameter (id)) r->setValueNotifyingHost (r->convertTo0to1 (v));
    setCurve (curve::shape (pr.curveShape));
    setRumbleCurve (defaultRumbleCurve());
    history.undo.clear(); history.redo.clear();
}

juce::File FoldProcessor::userPresetDir()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("INFEED").getChildFile ("FORGE KICK").getChildFile ("Presets");
}

// Le bank sono le cartelle dentro Presets: INFEED e User ci sono sempre, le altre le crei tu (anche dal Finder)
void FoldProcessor::rescanUserPresets()
{
    const juce::File current = isUserPreset (currentProgram) ? userPresets[currentProgram - numFactoryPresets()] : juce::File();
    auto root = userPresetDir();
    root.getChildFile ("INFEED").createDirectory();
    root.getChildFile ("User").createDirectory();
    // preset salvati con la 4.2 direttamente nella cartella principale: vanno in User
    for (auto& f : root.findChildFiles (juce::File::findFiles, false, "*.fkpreset"))
    {
        auto dest = root.getChildFile ("User").getChildFile (f.getFileName());
        if (! dest.exists()) f.moveFileTo (dest);
    }
    auto dirs = root.findChildFiles (juce::File::findDirectories, false);
    juce::StringArray banks;
    for (auto& d : dirs) if (! d.isHidden()) banks.add (d.getFileName());
    banks.sortNatural();
    for (auto* first : { "User", "INFEED" })
        if (banks.contains (first)) { banks.removeString (first); banks.insert (0, first); }
    juce::Array<juce::File> files;
    for (auto& bk : banks)
    {
        auto list = root.getChildFile (bk).findChildFiles (juce::File::findFiles, false, "*.fkpreset");
        std::sort (list.begin(), list.end(), [] (const juce::File& x, const juce::File& y)
                   { return x.getFileNameWithoutExtension().compareNatural (y.getFileNameWithoutExtension()) < 0; });
        files.addArray (list);
    }
    userBanks = banks;
    userPresets = files;
    if (current != juce::File())
    {
        const int idx = userPresets.indexOf (current);
        currentProgram = idx >= 0 ? numFactoryPresets() + idx : 0;
    }
    ++presetListVersion;
}

juce::String FoldProcessor::getProgramBank (int i) const
{
    if (juce::isPositiveAndBelow (i, numFactoryPresets())) return "Factory";
    if (isUserPreset (i)) return userPresets[i - numFactoryPresets()].getParentDirectory().getFileName();
    return {};
}

juce::ValueTree FoldProcessor::stateForPreset()
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", 2, nullptr);
    state.setProperty ("curve", curve::toString (getCurve()), nullptr);
    state.setProperty ("rumbleCurve", curve::toString (getRumbleCurve()), nullptr);
    { const juce::ScopedLock sl (irLock); state.setProperty ("irPath", irPath, nullptr); }
    return state;
}

// ---------- progetti e preset delle versioni precedenti ----------
// stateVersion 2 = dalla 4.10. Prima della 4.7 la lista dei riverberi era diversa e il volume del rumble
// si faceva con i knob Duck/Pulse/Bounce: qui si converte tutto nel formato nuovo.
static juce::ValueTree findParam (juce::ValueTree& vt, const char* id)
{
    for (auto c : vt) if (c.getProperty ("id").toString() == id) return c;
    return {};
}

static void migrateState (juce::ValueTree& vt)
{
    if ((int) vt.getProperty ("stateVersion", 0) >= 2) return;
    const bool from47 = findParam (vt, "rumbleSat").isValid();          // 4.7 - 4.9: già il formato nuovo
    if (! from47)
    {
        // vecchi tipi: Algorithmic, Concrete Room, Warehouse, Tunnel, Plate, Metal Tank, Bunker, Custom IR, Pitch Drop, Gated, Reverse
        static const int map[11] = { rumbleir::Hall, rumbleir::Room, rumbleir::Hall, rumbleir::Room, rumbleir::Hall, rumbleir::Metal,
                                     rumbleir::Room, rumbleir::Custom, rumbleir::Drop, rumbleir::Gated, rumbleir::Reverse };
        auto t = findParam (vt, "rumbleType");
        const int oldType = t.isValid() ? juce::jlimit (0, 10, (int) std::round ((float) t.getProperty ("value", 2))) : 2;
        if (t.isValid()) t.setProperty ("value", (float) map[oldType], nullptr);

        // volume del rumble fatto con i knob -> curva disegnata equivalente
        auto draw = findParam (vt, "rumbleDraw");
        const bool usedKnobs = ! draw.isValid() || (float) draw.getProperty ("value", 0.0f) < 0.5f;
        if (usedKnobs)
        {
            auto val = [&] (const char* id, float def) { auto c = findParam (vt, id); return c.isValid() ? (float) c.getProperty ("value", def) : def; };
            static const float syncBeats[4] = { 0.25f, 0.5f, 1.0f, 2.0f };
            static const float pulseBeats[9] = { 0.0f, 0.5f, 0.25f, 1.0f / 6.0f, 0.125f, 1.0f / 3.0f, 0.75f, 0.375f, 1.0f };
            const float duckB = syncBeats[juce::jlimit (0, 3, (int) std::round (val ("rumbleSync", 2)))];
            const float pulseB = pulseBeats[juce::jlimit (0, 8, (int) std::round (val ("rumblePulse", 2)))];
            const float bounce = juce::jlimit (0.0f, 1.0f, val ("rumbleBounce", 50.0f) * 0.01f);
            const float len = duckB > 1.0f ? 2.0f : 1.0f;                // lunghezza della curva in battute
            std::vector<curve::Node> n;
            n.push_back ({ 0.0f, -1.0f, 0.3f });                          // duck: parte da zero e risale
            const float xd = juce::jmin (0.98f, duckB / len);
            n.push_back ({ xd, 1.0f, 0.0f });
            if (pulseB > 0.0f && bounce > 0.0f)
                for (float b = duckB; b + pulseB <= len + 1.0e-4f && n.size() < 30; b += pulseB)
                {
                    const float x0 = b / len, x1 = juce::jmin (1.0f, (b + pulseB) / len);
                    if (x0 <= n.back().x + 1.0e-3f) n.back().y = 1.0f - 2.0f * bounce; else n.push_back ({ x0, 1.0f - 2.0f * bounce, 0.0f });
                    n.back().t = 0.3f;
                    n.push_back ({ x1 - 1.0e-3f, 1.0f, 0.0f });
                }
            if (n.back().x < 1.0f) n.push_back ({ 1.0f, 1.0f, 0.0f });
            vt.setProperty ("rumbleCurve", curve::toString (n), nullptr);
            if (auto dl = findParam (vt, "rumbleDrawLen"); dl.isValid()) dl.setProperty ("value", len > 1.0f ? 1.0f : 0.0f, nullptr);
            else { juce::ValueTree c ("PARAM"); c.setProperty ("id", "rumbleDrawLen", nullptr); c.setProperty ("value", len > 1.0f ? 1.0f : 0.0f, nullptr); vt.appendChild (c, nullptr); }
        }
    }
    vt.setProperty ("stateVersion", 2, nullptr);
}

void FoldProcessor::applyPresetState (const juce::ValueTree& vtIn, bool keepIr)
{
    auto vt = vtIn.createCopy();
    migrateState (vt);
    // valori dei parametri uno per uno (così l'host li vede), tranne oversampling e bypass
    for (auto* prm : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
        {
            const auto id = r->getParameterID();
            if (id == "os" || id == "bypass" || isLockParam (id)) continue;   // Layer Lock dipende dal progetto, non dal suono
            float v = r->convertFrom0to1 (r->getDefaultValue());
            for (const auto& child : vt)
                if (child.getProperty ("id").toString() == id) { v = (float) child.getProperty ("value", v); break; }
            r->setValueNotifyingHost (r->convertTo0to1 (v));
        }
    setCurve (curve::fromString (vt.getProperty ("curve", curve::toString (curve::flat())).toString()));
    setRumbleCurve (curve::fromString (vt.getProperty ("rumbleCurve", curve::toString (defaultRumbleCurve())).toString()));
    if (! keepIr)
    {
        const juce::File f (vt.getProperty ("irPath", "").toString());
        { const juce::ScopedLock sl (irLock); irPath = f.existsAsFile() ? f.getFullPathName() : juce::String(); }
        irTypeLoaded = -1; triggerAsyncUpdate();
    }
}

bool FoldProcessor::saveUserPreset (const juce::String& rawName, const juce::String& rawBank)
{
    const auto name = juce::File::createLegalFileName (rawName.trim()).substring (0, 60);
    if (name.isEmpty()) return false;
    auto bank = juce::File::createLegalFileName (rawBank.trim()).substring (0, 40);
    if (bank.isEmpty() || bank.equalsIgnoreCase ("Factory")) bank = "User";
    auto dir = userPresetDir().getChildFile (bank);
    if (! dir.createDirectory()) return false;
    auto f = dir.getChildFile (name + ".fkpreset");
    auto state = stateForPreset();
    state.setProperty ("presetName", name, nullptr);
    if (auto xml = state.createXml())
        if (! xml->writeTo (f)) return false;
    rescanUserPresets();
    const int idx = userPresets.indexOf (f);
    if (idx >= 0) currentProgram = numFactoryPresets() + idx;
    return true;
}

bool FoldProcessor::deleteUserPreset (int index)
{
    if (! isUserPreset (index)) return false;
    const bool ok = userPresets[index - numFactoryPresets()].moveToTrash() || userPresets[index - numFactoryPresets()].deleteFile();
    rescanUserPresets();
    if (currentProgram >= getNumPrograms() || currentProgram == index) currentProgram = 0;
    return ok;
}

FoldProcessor::FoldProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                       .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    rebuildLut(); rebuildLut();
    setRumbleCurve (defaultRumbleCurve()); setRumbleCurve (defaultRumbleCurve());
    rescanUserPresets();
}

bool FoldProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    if (layouts.inputBuses.size() > 1)
    {
        // sidechain (Layer Lock): spento, mono o stereo
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo()) return false;
    }
    return layouts.getMainInputChannelSet() == out;
}

void FoldProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    maxBlock = juce::jmax (1, samplesPerBlock);
    loadMeter.reset (sampleRate, samplesPerBlock);
    const auto nch = (juce::uint32) juce::jmax (1, getTotalNumOutputChannels());

    for (int i = 1; i < 4; ++i)
    {
        oversamplers[(size_t) i] = std::make_unique<juce::dsp::Oversampling<float>> (
            nch, (size_t) i, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
        oversamplers[(size_t) i]->initProcessing ((size_t) maxBlock);
    }

    juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, nch };
    for (auto* f : { &subHpDry, &subHpHigh }) { f->prepare (spec); f->setType (juce::dsp::LinkwitzRileyFilterType::highpass); }
    for (auto* f : { &subPostHp, &subPostHpDry }) { f->prepare (spec); f->setType (juce::dsp::StateVariableTPTFilterType::highpass); f->setResonance (0.70710678f); }
    tone.prepare (spec);   tone.setType (juce::dsp::StateVariableTPTFilterType::lowpass); tone.setResonance (0.6f);
    focus.prepare (spec);  focusFreqSet = -1.0f; focusWasOn = false;
    resoFade = 0.0f; rumbleFadeS.reset (sr, 0.02); rumbleFadeS.setCurrentAndTargetValue (0.0f);
    rumbleSignS.reset (sr, 0.01); rumbleSignS.setCurrentAndTargetValue (param ("rumbleInv") > 0.5f ? -1.0f : 1.0f);
    rumbleGainNow.assign ((size_t) juce::jmax (maxBlock, samplesPerBlock) + 8, 0.0f);
    subFS.reset (sr, 0.03); subFS.setCurrentAndTargetValue (juce::jmax (20.0f, param ("sub")));
    focusFS.reset (sr, 0.03); focusGS.reset (sr, 0.03);
    dryDelay.prepare (spec); lowDelay.prepare (spec);

    dryBuf.setSize ((int) nch, maxBlock); lowBuf.setSize ((int) nch, maxBlock); highBuf.setSize ((int) nch, maxBlock);
    preGain.assign ((size_t) maxBlock, 1.0f); driveMod.assign ((size_t) maxBlock, 1.0f);
    corrLp = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 150.0 / sr));
    corrAv = (float) (1.0 / (0.3 * sr)); corrA = corrB = corrAB = corrAA = corrBB = 0.0f;
    drawGain.assign ((size_t) maxBlock, 1.0f);
    envBucketLen = juce::jmax (1, (int) (0.005 * sr)); envPos = envIdx = 0; envK = envR = 0.0f;
    rumbleIn.assign ((size_t) maxBlock, 0.0f); rumbleOut.assign ((size_t) maxBlock, 0.0f); hitAge.assign ((size_t) maxBlock, 1 << 30);
    hit.prepare (sr); rumble.prepare (sr, maxBlock);
    pitchLookahead = juce::roundToInt (0.03 * sr);
    punchPitch.prepare (sr, pitchLookahead); pitchHit.prepare (sr);
    hitFlags.assign ((size_t) maxBlock, 0); preHitFlags.assign ((size_t) maxBlock, 0);
    rumbleAge.assign ((size_t) maxBlock, 1 << 30); pitchMod.assign ((size_t) maxBlock, 0.0f);
    pitchKey = -1;
    scopeDecim = juce::jmax (1, juce::roundToInt (sr / 3000.0)); scopeRate = sr / scopeDecim; scopeCount = 0;
    pulsePhase.assign ((size_t) maxBlock, 0.0f);
    charMod.assign ((size_t) maxBlock, 0.0f); biasMod.assign ((size_t) maxBlock, 0.0f); preGainB.assign ((size_t) maxBlock, 1.0f);
    for (auto& m : modBuf) m.assign ((size_t) maxBlock, 0.0f);
    env = {}; lfo = {};
    rawBuf.setSize ((int) nch, maxBlock); rawDelay.prepare (spec);
    sBypass.reset (sr, 0.02); sBypass.setCurrentAndTargetValue (param ("bypass") > 0.5f ? 1.0f : 0.0f);
    sHigh.reset (sr, 0.03); sHigh.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (param ("highGain"), -59.9f));
    {
        // ponderazione K (come i misuratori LUFS): shelf +4 dB sulle alte + passa alto 38 Hz
        auto shelf = juce::dsp::IIR::Coefficients<float>::makeHighShelf (sr, 1681.0, 0.7071, juce::Decibels::decibelsToGain (4.0f));
        auto hp = juce::dsp::IIR::Coefficients<float>::makeHighPass (sr, 38.0, 0.5);
        juce::dsp::ProcessSpec mono { sr, (juce::uint32) maxBlock, 1 };
        for (int c = 0; c < 2; ++c)
        {
            for (auto* f : { &kInShelf[(size_t) c], &kOutShelf[(size_t) c] }) { f->coefficients = shelf; f->prepare (mono); f->reset(); }
            for (auto* f : { &kInHP[(size_t) c], &kOutHP[(size_t) c] }) { f->coefficients = hp; f->prepare (mono); f->reset(); }
        }
        eIn = eOut = 0.0f;
    }
    irTypeLoaded = -1; irSizeLoaded = -1.0f;
    pmA = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 150.0 / sr));
    pmAv = (float) (1.0 - std::exp (-1.0 / (0.3 * sr)));
    std::fill (pmRing.begin(), pmRing.end(), 0.0f); pmW = 0;
    pmIn1 = pmIn2 = pmL1 = pmL2 = pmR1 = pmR2 = 0.0f; pmLR = pmLL = pmRR = pmIO = pmII = pmOO = 0.0f; paLR = paLL = paRR = 0.0f;
    irTypeWanted = (int) param ("rumbleType"); irSizeWanted = param ("rumbleSize"); irCharWanted = param ("rumbleChar") * 0.01f; irCharLoaded = -1.0f;
    loadIRNow(); reso.prepare (sr); reso.ensure (maxBlock); resoLow.assign ((size_t) maxBlock, 0.0f);
    imager.prepare (sr, juce::jmax (maxBlock, samplesPerBlock));
    rumblePitchShift.prepare (sr);
    resoKeySet = resoOctSet = resoChordSet = -1;

    for (auto* s : { &sMix, &sOut, &sSub }) s->reset (sr, 0.03);
    sAuto.reset (sr, 0.25);
    sMix.setCurrentAndTargetValue (param ("mix") * 0.01f);
    sOut.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (param ("out")));
    sSub.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (param ("subGain")));
    sAuto.setCurrentAndTargetValue (1.0f);
    dcR = (float) std::exp (-2.0 * juce::MathConstants<double>::pi * 8.0 / sr);
    dcX = { 0, 0 }; dcY = { 0, 0 }; stA = {}; stB = {};
    envDrive = envFast = envSlow = gateEnv = 0.0f; envPeak = 1e-3f; gateGain = 1.0f; eDry = eWet = 0.0f;

    lock.prepare (sr, pitchLookahead + 1024);
    lockActive = false;
    currentOs = -1;
    updateOversampling ((int) param ("os"));
    updatePitchRouting();   // la latenza giusta arriva all'host già qui, non solo quando parte l'audio
}

double FoldProcessor::getTailLengthSeconds() const
{
    double t = 0.0;
    if (apvts.getRawParameterValue ("rumbleOn")->load() > 0.5f) t = juce::jmax (t, 1.0 + 8.0 * (double) apvts.getRawParameterValue ("rumbleSize")->load());
    if (apvts.getRawParameterValue ("resoOn")->load() > 0.5f) t = juce::jmax (t, 0.001 * (double) apvts.getRawParameterValue ("resoDecay")->load() * 1.5);
    return t;
}

int FoldProcessor::expectedLatency() const
{
    const int os = juce::jlimit (0, 3, (int) apvts.getRawParameterValue ("os")->load());
    const int osL = oversamplers[(size_t) os] ? juce::roundToInt (oversamplers[(size_t) os]->getLatencyInSamples()) : 0;
    const bool rep = apvts.getRawParameterValue ("pitchOn")->load() > 0.5f && (int) apvts.getRawParameterValue ("pitchMode")->load() == pitch::Repitch;
    const bool lk = apvts.getRawParameterValue ("lockOn")->load() > 0.5f || sidechainEnabled();
    return osL + (rep ? pitchLookahead : 0) + (lk ? lock.latency() : 0);
}

// Re-pitch ha bisogno di leggere avanti: aggiunge un ritardo fisso (compensato dall'host) solo quando è acceso.
// Prima della distorsione ritarda tutto l'ingresso; dopo la distorsione ritarda la parte sotto (sub, dry, bypass).
void FoldProcessor::updatePitchRouting()
{
    const bool on = param ("pitchOn") > 0.5f;
    const bool rep = on && (int) param ("pitchMode") == pitch::Repitch;
    const int key = rep ? ((int) param ("pitchPos") == 0 ? 1 : 2) : 0;
    // Layer Lock nel percorso: quando è acceso, ma anche quando c'è un sidechain collegato (spento = solo ritardo,
    // il suono non cambia). Così accendere Layer Lock o premere Learn non cambia la latenza: la DAW non riavvia
    // il plugin (il Learn non si perde) e la compensazione resta giusta (il layer non arriva in ritardo sul sub).
    const bool lk = param ("lockOn") > 0.5f || sidechainEnabled();
    if (lk != lockActive)
    {
        lockActive = lk;
        lock.reset();
        latency = osLatency + preLat + postLat + (lockActive ? lock.latency() : 0);
        setLatencySamples (latency);
    }
    if (key == pitchKey) return;
    pitchKey = key;
    preLat = key == 1 ? pitchLookahead : 0;
    postLat = key == 2 ? pitchLookahead : 0;
    latency = osLatency + preLat + postLat + (lockActive ? lock.latency() : 0);
    setLatencySamples (latency);
    dryDelay.reset(); lowDelay.reset(); rawDelay.reset();
    const float d = (float) (osLatency + postLat);
    dryDelay.setDelay (d); lowDelay.setDelay (d); rawDelay.setDelay (d);
    punchPitch.reset(); pitchHit.reset(); ageD = 1 << 30;
}

void FoldProcessor::updateOversampling (int index)
{
    index = juce::jlimit (0, 3, index);
    if (index == currentOs) return;
    currentOs = index;
    if (auto* o = oversamplers[(size_t) index].get()) o->reset();
    latency = oversamplers[(size_t) index] ? juce::roundToInt (oversamplers[(size_t) index]->getLatencyInSamples()) : 0;
    osLatency = latency;
    pitchKey = -1;   // ricalcola latenza e ritardi in updatePitchRouting
    const double osRate = sr * (double) (1 << index);
    for (auto* s : { &sDriveA, &sDriveB, &sBias, &sCharA, &sCharB }) s->reset (osRate, 0.03);
    sDriveA.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (param ("drive")));
    sDriveB.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (param ("driveB")));
    sBias.setCurrentAndTargetValue (param ("bias"));
    sCharA.setCurrentAndTargetValue (param ("charA"));
    sCharB.setCurrentAndTargetValue (param ("charB"));
}

void FoldProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    juce::AudioProcessLoadMeasurer::ScopedTimer loadTimer (loadMeter, buffer.getNumSamples());
    // ingresso/uscita principali; il sidechain (se c'è) serve solo al Layer Lock
    auto io = getBusBuffer (buffer, false, 0);
    const float* scPtr[2] = { nullptr, nullptr };
    int scCh = 0;
    if (getBusCount (true) > 1)
        if (auto* scBus = getBus (true, 1); scBus != nullptr && scBus->isEnabled() && scBus->getNumberOfChannels() > 0)
        {
            auto sc = getBusBuffer (buffer, true, 1);
            scCh = juce::jmin (2, sc.getNumChannels());
            for (int c = 0; c < scCh; ++c) scPtr[c] = sc.getReadPointer (c);
        }
    scConnected.store (scCh > 0);
    for (int ch = getMainBusNumInputChannels(); ch < io.getNumChannels(); ++ch)
        io.clear (ch, 0, io.getNumSamples());

    updateOversampling ((int) param ("os"));
    updatePitchRouting();
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm()) if (*bpm > 20.0) hostBpm = *bpm;
            hostPlaying = pos->getIsPlaying();
            if (auto ppq = pos->getPpqPosition()) blockPpq = *ppq; else hostPlaying = false;
        }

    float pin = 0.0f;
    for (int ch = 0; ch < juce::jmin (2, io.getNumChannels()); ++ch)
        pin = juce::jmax (pin, io.getMagnitude (ch, 0, io.getNumSamples()));
    phaseMeterIn (io);

    const int chunk = juce::jmin (maxBlock, 4096);
    for (int start = 0; start < io.getNumSamples(); start += chunk)
    {
        const int len = juce::jmin (chunk, io.getNumSamples() - start);
        processChunk (io, start, len);
        blockPpq += len / sr * hostBpm / 60.0;
    }

    {
        const float w[4] = { param ("imgW1") * 0.01f, param ("imgW2") * 0.01f, param ("imgW3") * 0.01f, param ("imgW4") * 0.01f };
        const float x[3] = { param ("imgX1"), param ("imgX2"), param ("imgX3") };
        imager.process (io, w, x, param ("bypass") < 0.5f);
    }
    // ---- Layer Lock: ultimo stadio (allinea l'uscita di questo layer al sub in sidechain)
    if (lockActive && io.getNumChannels() > 0)
    {
        LayerLock::Settings ls;
        ls.invert = param ("lockInv") > 0.5f; ls.rotateDeg = param ("lockRot"); ls.delayMs = param ("lockDelay");
        lock.process (io.getArrayOfWritePointers(), io.getNumChannels(), scCh > 0 ? scPtr : nullptr, scCh, io.getNumSamples(),
                      osLatency + preLat + postLat, ls, param ("bypass") > 0.5f || param ("lockOn") < 0.5f);
        if (lock.resultReady.load() && ! lockApplyPending.exchange (true)) lockApplier.triggerAsyncUpdate();
    }
    // rete di sicurezza: niente NaN/Inf e niente oltre +12 dBFS (sotto quella soglia il suono non cambia di un bit)
    if (param ("bypass") < 0.5f)
        for (int ch = 0; ch < io.getNumChannels(); ++ch)
        {
            auto* d = io.getWritePointer (ch);
            for (int i = 0; i < io.getNumSamples(); ++i)
            {
                float v = d[i];
                if (! std::isfinite (v)) v = 0.0f;
                if (v > 4.0f) v = 4.0f; else if (v < -4.0f) v = -4.0f;
                d[i] = v;
            }
        }
    phaseMeterOut (io);
    float pout = 0.0f;
    for (int ch = 0; ch < juce::jmin (2, io.getNumChannels()); ++ch)
        pout = juce::jmax (pout, io.getMagnitude (ch, 0, io.getNumSamples()));
    peakIn.store (juce::jmax (pin, peakIn.load() * 0.9f));
    peakOut.store (juce::jmax (pout, peakOut.load() * 0.9f));
}

bool FoldProcessor::sidechainEnabled() const
{
    if (getBusCount (true) < 2) return false;
    auto* b = getBus (true, 1);
    return b != nullptr && b->isEnabled() && b->getNumberOfChannels() > 0;
}

void FoldProcessor::requestLearn()
{
    // LEARN accende anche il Layer Lock (se era spento)
    if (auto* r = apvts.getParameter ("lockOn"); r != nullptr && r->getValue() < 0.5f) r->setValueNotifyingHost (1.0f);
    lock.learnReq.store (param ("lockLearnTime") > 0.5f ? 1 : 2);
}

void FoldProcessor::applyLearn()
{
    lockApplyPending.store (false);
    if (! lock.resultReady.exchange (false)) return;
    auto set = [this] (const char* id, float v)
    {
        if (auto* r = apvts.getParameter (id))
        {
            r->beginChangeGesture(); r->setValueNotifyingHost (r->convertTo0to1 (v)); r->endChangeGesture();
        }
    };
    set ("lockInv", lock.resInvert.load());
    set ("lockRot", lock.resRotate.load());
    set ("lockDelay", lock.resDelayMs.load());
}

static inline float follow (float env, float x, float att, float rel) noexcept
{
    return x > env ? att * (env - x) + x : rel * (env - x) + x;
}

void FoldProcessor::processChunk (juce::AudioBuffer<float>& buffer, int start, int len)
{
    const int nch = juce::jmin (buffer.getNumChannels(), dryBuf.getNumChannels(), 2);
    const int modelA = (int) param ("shape"), modelB = (int) param ("shapeB");
    const bool useB = param ("stageB") > 0.5f;
    const float subF = param ("sub"), toneF = param ("tone"), gateDb = param ("gate");
    const bool useSub = subF >= 20.0f, useTone = toneF < 21000.0f, useGate = gateDb > -79.9f;
    const bool subMono = param ("subMono") > 0.5f;
    const int clipMode = (int) param ("clipMode");
    const float trans = param ("transient") * 0.01f, tail = param ("tail") * 0.01f;
    const float fF = param ("focusFreq"), fG = param ("focusGain");
    const int fT = (int) param ("focusType");
    const bool useFocus = fT != 0 || std::abs (fG) > 0.05f;

    sDriveA.setTargetValue (juce::Decibels::decibelsToGain (param ("drive")));
    sDriveB.setTargetValue (juce::Decibels::decibelsToGain (param ("driveB")));
    sBias.setTargetValue (param ("bias"));
    sCharA.setTargetValue (param ("charA"));
    sCharB.setTargetValue (param ("charB"));
    sMix.setTargetValue (param ("mix") * 0.01f);
    sOut.setTargetValue (juce::Decibels::decibelsToGain (param ("out")));
    sSub.setTargetValue (juce::Decibels::decibelsToGain (param ("subGain"), -59.9f));
    sHigh.setTargetValue (juce::Decibels::decibelsToGain (param ("highGain"), -59.9f));
    // tutto a riposo (come appena inserito): l'uscita è identica all'ingresso, solo ritardata della latenza
    const bool neutral = param ("drive") < 0.005f && std::abs (param ("bias")) < 1.0e-4f && (! useB || param ("driveB") < 0.005f)
                      && std::abs (trans) < 1.0e-4f && std::abs (tail) < 1.0e-4f && ! useFocus && ! useGate && param ("pitchOn") < 0.5f
                      && ! useSub && std::abs (param ("highGain")) < 0.05f && ! useTone && param ("mix") > 99.95f
                      && std::abs (param ("out")) < 0.005f && clipMode == 0 && param ("rumbleOn") < 0.5f && param ("resoOn") < 0.5f && resoFade <= 0.0f && rumbleFadeS.getCurrentValue() <= 0.0f
                      && param ("curveOn") < 0.5f && param ("envOn") < 0.5f && param ("lfoOn") < 0.5f;
    sBypass.setTargetValue (param ("bypass") > 0.5f || neutral ? 1.0f : 0.0f);
    const bool swapAB = param ("swapStages") > 0.5f;

    const bool pitchOn = param ("pitchOn") > 0.5f;
    const int pitchMode = (int) param ("pitchMode"), pitchPos = (int) param ("pitchPos");
    const float pitchSemi = param ("pitchSemi"), pitchGlide = param ("pitchGlide"), pitchMixV = param ("pitchMix") * 0.01f;

    if (preLat > 0)
    {
        // Re-pitch prima della distorsione: tutto il resto lavora sull'ingresso ritardato di "preLat"
        for (int i = 0; i < len; ++i)
        {
            float pk = 0.0f, mo = 0.0f;
            for (int ch = 0; ch < nch; ++ch) { const float v = buffer.getSample (ch, start + i); pk = juce::jmax (pk, std::abs (v)); mo += v; }
            preHitFlags[(size_t) i] = pitchHit.process (mo / (float) nch, pk) ? 1 : 0;
        }
        const float* in[2] = { buffer.getReadPointer (0, start), buffer.getReadPointer (nch > 1 ? 1 : 0, start) };
        float* clean[2] = { dryBuf.getWritePointer (0), dryBuf.getWritePointer (nch > 1 ? 1 : 0) };
        punchPitch.push (in, nch, len, preHitFlags.data(), clean);
        for (int ch = 0; ch < nch; ++ch) { rawBuf.copyFrom (ch, 0, dryBuf, ch, 0, len); highBuf.copyFrom (ch, 0, dryBuf, ch, 0, len); }
    }
    else
    for (int ch = 0; ch < nch; ++ch)
    {
        rawBuf.copyFrom (ch, 0, buffer, ch, start, len);
        dryBuf.copyFrom (ch, 0, buffer, ch, start, len);
        highBuf.copyFrom (ch, 0, buffer, ch, start, len);
    }

    // ---- inviluppi sull'ingresso: transient, tail drive, gate
    const float k = [this] (float ms) { return (float) std::exp (-1.0 / (sr * ms * 0.001)); } (0.5f);
    auto co = [this] (float ms) { return (float) std::exp (-1.0 / (sr * ms * 0.001)); };
    const float aFast = k, rFast = co (30), aSlow = co (20), rSlow = co (120);
    const float aDrv = co (2), rDrv = co (60), peakDecay = co (2000);
    const float aGate = co (0.5f), rGate = co (40), gateThr = juce::Decibels::decibelsToGain (gateDb);
    const bool curveOn = param ("curveOn") > 0.5f;
    static const float syncBeats[] = { 0.0f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };
    const int syncIdx = juce::jlimit (0, 5, (int) param ("curveSync"));
    const float curveLenS = syncIdx == 0 ? param ("curveLen") * 0.001f * (float) sr
                                         : syncBeats[syncIdx] * 60.0f / (float) hostBpm * (float) sr;
    const int dest = (int) param ("curveDest");
    const float depth = param ("curveDepth") * 0.01f;
    const auto& lut = curveLut[(size_t) lutIndex.load()];
    for (auto& m : modBuf) std::fill (m.begin(), m.begin() + len, 0.0f);
    bool destUsed[mod::NumDest] = {};
    const bool envOn = param ("envOn") > 0.5f, lfoOn = param ("lfoOn") > 0.5f;
    // fino a 3 destinazioni per modulatore (slot 1 = envDest/lfoDest come prima; 2 e 3: 0 = Off)
    int envD[mod::numSlots], lfoD[mod::numSlots]; float envA[mod::numSlots], lfoA[mod::numSlots];
    int nEnv = 0, nLfo = 0;
    auto addSlot = [] (int d, float a, int* D, float* Am, int& n) { if (d >= 0 && d < mod::NumDest && a != 0.0f) { D[n] = d; Am[n] = a; ++n; } };
    addSlot ((int) param ("envDest"), param ("envDepth") * 0.01f, envD, envA, nEnv);
    addSlot ((int) param ("lfoDest"), param ("lfoDepth") * 0.01f, lfoD, lfoA, nLfo);
    static const char* const slotIds[2][4] = { { "envDest2", "envDepth2", "envDest3", "envDepth3" }, { "lfoDest2", "lfoDepth2", "lfoDest3", "lfoDepth3" } };
    for (int k = 0; k < mod::numSlots - 1; ++k)
    {
        addSlot ((int) param (slotIds[0][2 * k]) - 1, param (slotIds[0][2 * k + 1]) * 0.01f, envD, envA, nEnv);
        addSlot ((int) param (slotIds[1][2 * k]) - 1, param (slotIds[1][2 * k + 1]) * 0.01f, lfoD, lfoA, nLfo);
    }
    if (envOn) for (int k = 0; k < nEnv; ++k) destUsed[envD[k]] = true;
    if (lfoOn) for (int k = 0; k < nLfo; ++k) destUsed[lfoD[k]] = true;
    auto modActive = [&destUsed] (int d) { return destUsed[d]; };
    // Rumble / Resonance: la modulazione si smussa (una Square o un S&H non fanno click), la coda si chiude a zero se si spegne
    auto smoothDest = [this, len] (int d)
    {
        const float a = 1.0f - std::exp (-1.0f / (0.005f * (float) sr));
        float z = modZ[(size_t) d]; auto& b = modBuf[(size_t) d];
        for (int i = 0; i < len; ++i) { z += a * (b[(size_t) i] - z); b[(size_t) i] = z; }
        modZ[(size_t) d] = std::abs (z) < 1.0e-5f ? 0.0f : z;
    };
    auto modAvg = [this] (int d, int s0, int m) { float a = 0.0f; for (int i = 0; i < m; ++i) a += modBuf[(size_t) d][(size_t) (s0 + i)]; return a / (float) m; };
    const float eAtt = param ("envAtt"), eHold = param ("envHold"), eDec = param ("envDec"), eSus = param ("envSus") * 0.01f;
    const int lfoShape = (int) param ("lfoShape"), lfoSyncI = juce::jlimit (0, 10, (int) param ("lfoSync"));
    const bool lfoRetrig = param ("lfoRetrig") > 0.5f;
    const double lfoPhase0 = param ("lfoPhase") / 360.0;
    const double lfoHz = lfoSyncI == 0 ? (double) param ("lfoRate") : hostBpm / 60.0 / mod::lfoSyncBeats[lfoSyncI];
    const bool lfoFromHost = lfoSyncI != 0 && hostPlaying && ! lfoRetrig;
    for (int i = 0; i < len; ++i)
    {
        float x = 0.0f;
        for (int ch = 0; ch < nch; ++ch) x = juce::jmax (x, std::abs (dryBuf.getSample (ch, i)));
        envFast = follow (envFast, x, aFast, rFast);
        envSlow = follow (envSlow, x, aSlow, rSlow);
        envDrive = follow (envDrive, x, aDrv, rDrv);
        envPeak = juce::jmax (envDrive, envPeak * peakDecay, 1e-4f);
        const float mono = nch > 1 ? 0.5f * (dryBuf.getSample (0, i) + dryBuf.getSample (1, i)) : dryBuf.getSample (0, i);
        if (++scopeCount >= scopeDecim)
        {
            scopeCount = 0;
            const float m = mono;
            const int w = scopeWrite.load (std::memory_order_relaxed);
            scopeRing[(size_t) (w & (scopeSize - 1))].store (m, std::memory_order_relaxed);
            scopeWrite.store ((w + 1) & 0x3fffffff, std::memory_order_release);
        }
        hitFlags[(size_t) i] = 0;
        if (hit.process (mono, x))
        {
            hitFlags[(size_t) i] = 1;
            hitFlash.store (1.0f);
            scopeHitPos.store (scopeWrite.load (std::memory_order_relaxed));
            hitCount.fetch_add (1);
            env.trigger();
            if (lfoRetrig) lfo.phase = lfoPhase0;
        }
        hitAge[(size_t) i] = hit.samplesSinceHit();
        if (envOn)
        {
            const float ev = env.next (sr, eAtt, eHold, eDec, eSus);
            for (int k = 0; k < nEnv; ++k) modBuf[(size_t) envD[k]][(size_t) i] += ev * envA[k];
        }
        if (lfoOn)
        {
            if (lfoFromHost) lfo.phase = (blockPpq + (double) i / sr * hostBpm / 60.0) / mod::lfoSyncBeats[lfoSyncI] + lfoPhase0;
            else lfo.phase += lfoHz / sr;
            if (lfo.phase > 1.0e6) lfo.phase -= std::floor (lfo.phase);
            const float lv = lfo.shapeAt (lfoShape, lfo.phase);
            for (int k = 0; k < nLfo; ++k) modBuf[(size_t) lfoD[k]][(size_t) i] += lv * lfoA[k];
        }

        float g = 1.0f;
        if (trans != 0.0f)
            g = juce::jlimit (0.25f, 4.0f, std::pow ((envFast + 1e-5f) / (envSlow + 1e-5f), trans * 1.5f));
        if (useGate)
        {
            const float target = x > gateThr || envDrive > gateThr ? 1.0f : 0.0f;
            gateGain = target > gateGain ? aGate * (gateGain - target) + target : rGate * (gateGain - target) + target;
            g *= gateGain;
        }
        preGain[(size_t) i] = g;

        const float e = juce::jlimit (0.0f, 1.0f, envDrive / envPeak);
        const float dB = tail >= 0.0f ? tail * 18.0f * (1.0f - e) : -tail * 18.0f * e;
        float cdb = 0.0f, cch = 0.0f, cbi = 0.0f, cdbB = 0.0f;
        if (curveOn)
        {
            const float pos = juce::jmin (1.0f, (float) hitAge[(size_t) i] / juce::jmax (1.0f, curveLenS));
            const float fi = pos * (float) lutSize; const int i0 = juce::jmin (lutSize - 1, (int) fi);
            const float v = (lut[(size_t) i0] + (lut[(size_t) i0 + 1] - lut[(size_t) i0]) * (fi - (float) i0)) * depth;
            modBuf[(size_t) juce::jlimit (0, mod::numCurveDests - 1, dest)][(size_t) i] += v;
        }
        juce::ignoreUnused (cdb, cch, cbi, cdbB);
        // somma di curva + envelope + LFO -> valori per la distorsione
        driveMod[(size_t) i] = juce::Decibels::decibelsToGain (dB + modBuf[mod::DriveA][(size_t) i] * 24.0f);
        charMod[(size_t) i] = modBuf[mod::CharA][(size_t) i];
        biasMod[(size_t) i] = modBuf[mod::Bias][(size_t) i];
        preGainB[(size_t) i] = juce::Decibels::decibelsToGain (modBuf[mod::DriveB][(size_t) i] * 24.0f);
        pitchMod[(size_t) i] = modBuf[mod::Pitch][(size_t) i] * 12.0f;
    }
    for (int d = mod::RumbleLevel; d < mod::NumDest; ++d)
        if (destUsed[d] || modZ[(size_t) d] != 0.0f) { smoothDest (d); destUsed[d] = true; }
    {
        const float pos = (float) hit.samplesSinceHit() / curveLenS;
        curvePos.store (curveOn && pos < 1.0f ? pos : -1.0f);
    }
    gateOpen.store (useGate ? gateGain : 1.0f);
    envView.store (envOn ? env.value : 0.0f);
    lfoView.store (lfoOn ? lfo.shapeAt (lfoShape, lfo.phase) : 0.0f);
    lfoPhaseView.store ((float) lfo.phase);
    sinceHit.store ((float) (hit.samplesSinceHit() / sr));
    bpmView.store ((float) hostBpm);

    float* hp[2] = { highBuf.getWritePointer (0), highBuf.getWritePointer (nch > 1 ? 1 : 0) };
    // Re-pitch prima della distorsione: il punch ripitchato prende il posto della parte alta (poi passa dallo split del sub)
    if (preLat > 0) punchPitch.renderRepitch (hp, nch, len, pitchSemi, pitchMod.data(), pitchGlide, pitchMixV);

    auto lowBlock  = juce::dsp::AudioBlock<float> (lowBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) len);
    auto highBlock = juce::dsp::AudioBlock<float> (highBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) len);

    if (useSub)
    {
        // frequenza del Sub Keep che scorre (niente zipper): un valore ogni 32 campioni, uguale per tutti i filtri
        subFS.setTargetValue (juce::jmax (20.0f, subF));
        for (int s0 = 0, k = 0; s0 < len; s0 += 32, ++k) subFSteps[(size_t) k] = subFS.skip (juce::jmin (32, len - s0));
        auto byChunks = [&] (auto& filter, juce::dsp::AudioBlock<float> blk)
        {
            for (int s0 = 0, k = 0; s0 < len; s0 += 32, ++k)
            {
                filter.setCutoffFrequency (subFSteps[(size_t) k]);
                auto sb = blk.getSubBlock ((size_t) s0, (size_t) juce::jmin (32, len - s0));
                filter.process (juce::dsp::ProcessContextReplacing<float> (sb));
            }
        };
        // sub = ingresso pulito meno la sua parte alta (complementare: nessuno sfasamento del low end)
        for (int ch = 0; ch < nch; ++ch) lowBuf.copyFrom (ch, 0, dryBuf, ch, 0, len);
        byChunks (subHpDry, lowBlock);
        // stessa catena della parte alta (passa-alto del crossover + passa-alto dopo la distorsione):
        // così sub + parte alta (non distorta) ridanno esattamente l'ingresso
        byChunks (subPostHpDry, lowBlock);
        for (int ch = 0; ch < nch; ++ch)
        {
            auto* lo = lowBuf.getWritePointer (ch); const auto* d = dryBuf.getReadPointer (ch);
            for (int i = 0; i < len; ++i) lo[i] = d[i] - lo[i];
        }
        byChunks (subHpHigh, highBlock);
        for (int ch = 0; ch < nch; ++ch)
        {
            dryBuf.copyFrom (ch, 0, lowBuf, ch, 0, len);
            dryBuf.addFrom (ch, 0, highBuf, ch, 0, len);
        }
        // sub: livello e mono
        for (int i = 0; i < len; ++i)
        {
            const float sg = sSub.getNextValue();
            if (subMono && nch == 2)
            {
                const float m = 0.5f * (lowBuf.getSample (0, i) + lowBuf.getSample (1, i)) * sg;
                lowBuf.setSample (0, i, m); lowBuf.setSample (1, i, m);
            }
            else for (int ch = 0; ch < nch; ++ch) lowBuf.setSample (ch, i, lowBuf.getSample (ch, i) * sg);
        }
    }

    // Freq shift prima della distorsione (solo sopra il sub)
    if (pitchOn && pitchPos == 0 && pitchMode == pitch::FreqShift)
        punchPitch.freqShift (hp, nch, len, hitFlags.data(), pitchSemi, pitchMod.data(), pitchGlide, pitchMixV);

    // ---- focus: filtro prima della distorsione (solo sulla parte sopra il Sub Keep)
    // frequenza e guadagno scorrono (niente zipper), coefficienti senza allocazioni (ArrayCoefficients),
    // cambiare tipo non azzera il filtro (niente click)
    if (useFocus || focusWasOn)
    {
        if (! focusWasOn) { focusFS.setCurrentAndTargetValue (fF); focusGS.setCurrentAndTargetValue (useFocus ? fG : 0.0f); focus.reset(); }
        focusWasOn = useFocus || focusGS.isSmoothing();
        focusFS.setTargetValue (fF);
        focusGS.setTargetValue (useFocus ? fG : 0.0f);
        using AC = juce::dsp::IIR::ArrayCoefficients<float>;
        for (int s0 = 0; s0 < len; s0 += 32)
        {
            const int m = juce::jmin (32, len - s0);
            const float f = focusFS.skip (m), g = focusGS.skip (m);
            if (f != focusFreqSet || g != focusGainSet || fT != focusTypeSet)
            {
                const float q = focusQ (g);
                switch (fT)
                {
                    case 1:  *focus.state = AC::makeHighPass (sr, f, q); break;   // Low cut
                    case 2:  *focus.state = AC::makeLowPass  (sr, f, q); break;   // High cut
                    case 3:  *focus.state = AC::makeBandPass (sr, f, q); break;   // Band
                    default: *focus.state = AC::makePeakFilter (sr, f, 0.9f, juce::Decibels::decibelsToGain (g)); break;
                }
                focusFreqSet = f; focusGainSet = g; focusTypeSet = fT;
            }
            auto sub = highBlock.getSubBlock ((size_t) s0, (size_t) m);
            focus.process (juce::dsp::ProcessContextReplacing<float> (sub));
        }
        if (! useFocus && ! focusGS.isSmoothing() && fT == 0) focusWasOn = false;
    }

    for (int ch = 0; ch < nch; ++ch)
    {
        auto* d = highBuf.getWritePointer (ch);
        for (int i = 0; i < len; ++i) d[i] *= preGain[(size_t) i];
    }

    // Metal Lock suona sulla Key scelta nella pagina Resonance (ottava 4)
    {
        const float hz = 261.6256f * std::exp2 ((float) juce::jlimit (0, 11, (int) param ("resoKey")) / 12.0f);
        for (auto& st : stA) st.lockWant = hz;
        for (auto& st : stB) st.lockWant = hz;
    }
    // ---- distorsione (stadio A, poi B), in oversampling
    auto* os = oversamplers[(size_t) currentOs].get();
    auto work = os ? os->processSamplesUp (highBlock) : highBlock;
    const int wn = (int) work.getNumSamples(), factor = 1 << currentOs;
    const float fsOs = (float) (sr * factor);
    auto stage = [fsOs] (int model, float in, float c, auto& st, float amt)
    {
        const float sh = fold::process (model, in, c, st, fsOs);
        return amt >= 1.0f ? sh : in + amt * (sh - in);
    };
    for (int i = 0; i < wn; ++i)
    {
        const size_t bi = (size_t) (i / factor);
        // la distorsione entra gradualmente nei primi 3 dB di guadagno TOTALE (knob + Tail + modulazioni):
        // prima si guardava solo il knob, così con Drive 0 le modulazioni alzavano il volume senza saturare (+40 dB)
        const float kA = sDriveA.getNextValue();
        const float gA = kA * driveMod[bi], amtA = juce::jlimit (0.0f, 1.0f, (gA - 1.0f) * 2.4245f);
        const float b = juce::jlimit (-1.0f, 1.0f, sBias.getNextValue() + biasMod[bi]);
        const float cA = juce::jlimit (0.0f, 1.0f, sCharA.getNextValue() + charMod[bi]);
        const float kB = sDriveB.getNextValue();
        const float gB = kB * preGainB[bi], amtB = juce::jlimit (0.0f, 1.0f, (gB - 1.0f) * 2.4245f);
        const float cB = juce::jlimit (0.0f, 1.0f, sCharB.getNextValue() + modBuf[mod::CharB][bi]);
        for (int ch = 0; ch < nch; ++ch)
        {
            auto* d = work.getChannelPointer ((size_t) ch);
            float y;
            if (useB && swapAB)
            {
                // ordine invertito: prima lo stadio B, poi lo stadio A
                y = stage (modelB, d[i] * gB, cB, stB[(size_t) ch], amtB);
                y = stage (modelA, y * gA + b, cA, stA[(size_t) ch], amtA);
            }
            else
            {
                y = stage (modelA, d[i] * gA + b, cA, stA[(size_t) ch], amtA);
                if (useB) y = stage (modelB, y * gB, cB, stB[(size_t) ch], amtB);
            }
            d[i] = y;
        }
    }
    if (os) os->processSamplesDown (highBlock);

    // ---- blocco DC e Tone
    for (int ch = 0; ch < nch; ++ch)
    {
        auto* d = highBuf.getWritePointer (ch);
        float x1 = dcX[(size_t) ch], y1 = dcY[(size_t) ch];
        for (int i = 0; i < len; ++i) { const float x = d[i]; const float y = x - x1 + dcR * y1; x1 = x; y1 = y; d[i] = y; }
        dcX[(size_t) ch] = x1; dcY[(size_t) ch] = y1;
    }
    {
        bool toneMod = false;
        for (int i = 0; i < len && ! toneMod; ++i) toneMod = modBuf[mod::Tone][(size_t) i] != 0.0f;
        if (useTone || toneMod)
        {
            const float base = useTone ? toneF : 20000.0f;
            for (int s0 = 0; s0 < len; s0 += 32)
            {
                const int n = juce::jmin (32, len - s0);
                float m = 0.0f; for (int i = 0; i < n; ++i) m += modBuf[mod::Tone][(size_t) (s0 + i)];
                tone.setCutoffFrequency (juce::jlimit (30.0f, 20000.0f, base * std::exp2 (4.0f * m / (float) n)));
                auto sb = highBlock.getSubBlock ((size_t) s0, (size_t) n);
                tone.process (juce::dsp::ProcessContextReplacing<float> (sb));
            }
        }
    }

    // ---- Punch Pitch dopo la distorsione
    if (pitchOn && pitchPos == 1)
    {
        if (pitchMode == pitch::FreqShift)
            punchPitch.freqShift (hp, nch, len, hitFlags.data(), pitchSemi, pitchMod.data(), pitchGlide, pitchMixV);
        else if (postLat > 0)
        {
            const float* in[2] = { hp[0], hp[1] };
            punchPitch.push (in, nch, len, hitFlags.data(), nullptr);
            punchPitch.renderRepitch (hp, nch, len, pitchSemi, pitchMod.data(), pitchGlide, pitchMixV);
        }
    }
    // età del colpo per il rumble: se la parte alta è ritardata, anche il colpo lo è
    const int* ageForRumble = hitAge.data();
    if (postLat > 0)
    {
        for (int i = 0; i < len; ++i)
        {
            if (hitAge[(size_t) i] == postLat) ageD = 0; else if (ageD < (1 << 30)) ++ageD;
            rumbleAge[(size_t) i] = ageD;
        }
        ageForRumble = rumbleAge.data();
    }

    // Sub Keep: sotto la frequenza scelta resta solo il sub pulito. La distorsione crea anche basse (sfasate
    // rispetto al kick originale): un passa-alto sulla parte distorta le toglie, così il low end resta in fase.
    if (useSub)
    {
        auto hb = juce::dsp::AudioBlock<float> (highBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) len);
        for (int s0 = 0, k = 0; s0 < len; s0 += 32, ++k)
        {
            subPostHp.setCutoffFrequency (subFSteps[(size_t) k]);
            auto sb = hb.getSubBlock ((size_t) s0, (size_t) juce::jmin (32, len - s0));
            subPostHp.process (juce::dsp::ProcessContextReplacing<float> (sb));
        }
    }

    // ---- risonanza in tonalità (sulla parte distorta)
    // Resonance accesa/spenta con una dissolvenza (niente taglio netto); riaccendendola riparte pulita
    const bool resoWant = param ("resoOn") > 0.5f;
    if (resoWant && resoFade <= 0.0f) reso.reset();
    if (resoWant || resoFade > 0.0f)
    {
        const int key = (int) param ("resoKey"), oct = (int) param ("resoOct"), chord = (int) param ("resoChord");
        if (key != resoKeySet || oct != resoOctSet || chord != resoChordSet)
        { reso.setNotes (key, oct + 1, chord); resoKeySet = key; resoOctSet = oct; resoChordSet = chord; }
        KeyResonator::Settings rz;
        rz.amount = param ("resoAmount") * 0.01f; rz.decaySec = param ("resoDecay") * 0.001f; rz.damp = param ("resoDamp") * 0.01f;
        rz.material = (int) param ("resoMaterial"); rz.inharm = param ("resoInharm") * 0.01f;
        rz.strike = param ("resoStrike") * 0.01f; rz.clean = param ("resoClean") * 0.01f;
        const float* lowMono = nullptr;
        if (useSub)
        {
            for (int i = 0; i < len; ++i) resoLow[(size_t) i] = nch > 1 ? 0.5f * (lowBuf.getSample (0, i) + lowBuf.getSample (1, i)) : lowBuf.getSample (0, i);
            lowMono = resoLow.data();
        }
        rz.fadeFrom = resoFade;
        resoFade = juce::jlimit (0.0f, 1.0f, resoFade + (resoWant ? 1.0f : -1.0f) * (float) len / (float) (0.02 * sr));
        rz.fadeTo = resoFade;
        if (! (modActive (mod::ResoAmount) || modActive (mod::ResoDecay) || modActive (mod::ResoDamp)))
            reso.process (highBuf.getArrayOfWritePointers(), nch, len, rz, lowMono);
        else
        {
            // modulata: a pezzi da 32 campioni, ogni pezzo con i suoi valori (Amount scorre dentro il pezzo)
            const auto base = rz;
            for (int s0 = 0; s0 < len; s0 += 32)
            {
                const int m = juce::jmin (32, len - s0);
                auto rc = base;
                // con Amount > 0 sul knob la modulazione non lo porta mai a 0 esatto: il risonatore non si ferma e non riparte di colpo
                rc.amount   = juce::jlimit (base.amount > 0.0f ? 1.0e-4f : 0.0f, 1.0f, base.amount + modAvg (mod::ResoAmount, s0, m));
                rc.decaySec = juce::jlimit (0.05f, 4.0f, base.decaySec * std::exp2 (3.0f * modAvg (mod::ResoDecay, s0, m)));
                rc.damp     = juce::jlimit (0.0f, 1.0f, base.damp + modAvg (mod::ResoDamp, s0, m));
                rc.fadeFrom = base.fadeFrom + (base.fadeTo - base.fadeFrom) * (float) s0 / (float) len;
                rc.fadeTo   = base.fadeFrom + (base.fadeTo - base.fadeFrom) * (float) (s0 + m) / (float) len;
                float* chp[2] = { highBuf.getWritePointer (0, s0), highBuf.getWritePointer (nch > 1 ? 1 : 0, s0) };
                reso.process (chp, nch, m, rc, lowMono != nullptr ? lowMono + s0 : nullptr);
            }
        }
    }

    // ---- rumble engine (dalla parte distorta, mono)
    const bool rumbleWant = param ("rumbleOn") > 0.5f;
    if (rumbleWant && rumbleFadeS.getCurrentValue() <= 0.0f && ! rumbleFadeS.isSmoothing()) { rumble.reset(); rumblePitchShift.reset(); }   // riparte senza la vecchia coda
    rumbleFadeS.setTargetValue (rumbleWant ? 1.0f : 0.0f);
    const bool rumbleOn = rumbleWant || rumbleFadeS.isSmoothing() || rumbleFadeS.getCurrentValue() > 0.0f;
    if (rumbleOn)
    {
        for (int i = 0; i < len; ++i)
        {
            float m = 0.0f; for (int ch = 0; ch < nch; ++ch) m += highBuf.getSample (ch, i);
            rumbleIn[(size_t) i] = m / (float) nch;
        }
        const int type = juce::jlimit (0, rumbleir::numTypes - 1, (int) param ("rumbleType")); const float size = param ("rumbleSize");
        const float rch = param ("rumbleChar") * 0.01f;
        irTypeWanted = type; irSizeWanted = size; irCharWanted = rch;
        if (rumbleir::usesIR (type) && (type != irTypeLoaded.load() || (type != rumbleir::userType && (std::abs (size - irSizeLoaded.load()) > 0.02f
                                                                                                       || std::abs (rch - irCharLoaded.load()) > 0.02f))))
            triggerAsyncUpdate();

        RumbleEngine::Settings rs;
        rs.type = type; rs.size = size; rs.character = rch; rs.preMs = param ("rumblePre"); rs.driveDb = param ("rumbleDrive");
        rs.tone = param ("rumbleTone"); rs.depth = param ("rumbleDuck") * 0.01f; rs.level = juce::Decibels::decibelsToGain (param ("rumbleLevel"));
        rs.satPre = (int) param ("rumbleSat") == 1;
        rs.keyHz = 32.7032f * std::exp2 ((float) juce::jlimit (0, 11, (int) param ("resoKey")) / 12.0f);   // Key, ottava 1
        {
            // il volume del rumble segue la curva disegnata, dal colpo in poi
            static const double lenBeats[] = { 1.0, 2.0, 4.0 };
            const double lenS = lenBeats[juce::jlimit (0, 2, (int) param ("rumbleDrawLen"))] * 60.0 / hostBpm;
            const auto& L = rcLut[(size_t) rcIndex.load()];
            for (int i = 0; i < len; ++i)
            {
                const float x = (float) juce::jmin (1.0, (double) ageForRumble[i] / sr / lenS);
                const float fi = x * (float) rcSize; const int i0 = juce::jmin (rcSize - 1, (int) fi);
                drawGain[(size_t) i] = L[(size_t) i0] + (L[(size_t) i0 + 1] - L[(size_t) i0]) * (fi - (float) i0);
            }
            rs.drawGain = drawGain.data();
        }
        rumblePitchShift.process (rumbleIn.data(), ageForRumble, len, param ("rumblePitch"));   // intonazione del suono che entra
        if (! (modActive (mod::RumbleDrive) || modActive (mod::RumbleTone) || modActive (mod::RumbleDepth)))
            rumble.process (rumbleIn.data(), rumbleOut.data(), ageForRumble, len, rs);
        else
        {
            const auto base = rs;
            for (int s0 = 0; s0 < len; s0 += 32)
            {
                const int m = juce::jmin (32, len - s0);
                auto rc = base;
                rc.driveDb  = juce::jlimit (0.0f, 48.0f, base.driveDb + 24.0f * modAvg (mod::RumbleDrive, s0, m));
                rc.tone     = juce::jlimit (40.0f, 8000.0f, base.tone * std::exp2 (3.0f * modAvg (mod::RumbleTone, s0, m)));
                rc.depth    = juce::jlimit (0.0f, 1.0f, base.depth + modAvg (mod::RumbleDepth, s0, m));
                rc.drawGain = base.drawGain + s0;
                rumble.process (rumbleIn.data() + s0, rumbleOut.data() + s0, ageForRumble + s0, m, rc);
            }
        }
        float rp = 0.0f; for (int i = 0; i < len; ++i) rp = juce::jmax (rp, std::abs (rumbleOut[(size_t) i]));
        rumblePeak.store (juce::jmax (rp, rumblePeak.load() * 0.9f));
    }

    rumbleSignS.setTargetValue (param ("rumbleInv") > 0.5f ? -1.0f : 1.0f);
    const bool trackEnv = rumbleOn;
    for (int i = 0; i < len; ++i) rumbleGainNow[(size_t) i] = rumbleSignS.getNextValue() * rumbleFadeS.getNextValue();
    if (modActive (mod::RumbleLevel))   // Rumble Level modulato: ±24 dB, al massimo +12 dB sopra il knob
        for (int i = 0; i < len; ++i)
            rumbleGainNow[(size_t) i] *= juce::Decibels::decibelsToGain (juce::jmin (12.0f, 24.0f * modBuf[mod::RumbleLevel][(size_t) i]));
    // ---- somma, mix, uscita, bypass
    for (int i = 0; i < len; ++i)
    {
        const float mix = juce::jlimit (0.0f, 1.0f, sMix.getNextValue() + modBuf[mod::Mix][(size_t) i]);
        const float outG = sOut.getNextValue(), hg = sHigh.getNextValue(), bp = sBypass.getNextValue();
        for (int ch = 0; ch < nch; ++ch)
        {
            dryDelay.pushSample (ch, dryBuf.getSample (ch, i));
            const float dry = dryDelay.popSample (ch);
            rawDelay.pushSample (ch, rawBuf.getSample (ch, i));
            const float raw = rawDelay.popSample (ch);
            float wet = highBuf.getSample (ch, i) * hg;
            if (useSub) { lowDelay.pushSample (ch, lowBuf.getSample (ch, i)); wet += lowDelay.popSample (ch); }
            float y = dry + (wet - dry) * mix;
            if (rumbleOn)
            {
                const float r = rumbleOut[(size_t) i] * rumbleGainNow[(size_t) i];
                if (ch == 0)
                {
                    // fase tra kick e rumble sulle basse (sotto ~150 Hz): +1 = in fase, -1 = si cancellano
                    corrA += corrLp * (y - corrA); corrB += corrLp * (r - corrB);
                    corrAB += corrAv * (corrA * corrB - corrAB);
                    corrAA += corrAv * (corrA * corrA - corrAA);
                    corrBB += corrAv * (corrB * corrB - corrBB);
                }
                y += r;
            }
            y *= outG;
            if (clipMode == 1) y = std::tanh (y);
            else if (clipMode == 2) y = juce::jlimit (-1.0f, 1.0f, y);
            buffer.setSample (ch, start + i, y + (raw - y) * bp);
            if (ch == 0 && trackEnv)
            {
                const float r = rumbleOut[(size_t) i] * rumbleGainNow[(size_t) i] * outG;
                envK = juce::jmax (envK, std::abs (y - r));   // kick (senza rumble)
                envR = juce::jmax (envR, std::abs (r));
            }
        }
        if (trackEnv)
        {
            // un nuovo colpo (nella stessa linea temporale del rumble) riparte da sinistra
            if (ageForRumble[i] == 0) { envIdx = 0; envPos = 0; envK = envR = 0.0f; envCount.store (0); }
            if (++envPos >= envBucketLen && envIdx < envBuckets)
            {
                kickEnv[(size_t) envIdx].store (envK); rumEnv[(size_t) envIdx].store (envR);
                envCount.store (++envIdx); envPos = 0; envK = envR = 0.0f;
            }
        }
    }
    if (rumbleOn && corrBB > 1.0e-9f && corrAA > 1.0e-9f)
        rumbleCorr.store (juce::jlimit (-1.0f, 1.0f, corrAB / std::sqrt (corrAA * corrBB)));
    else if (! rumbleOn) rumbleCorr.store (2.0f);   // 2 = niente da misurare
}

void FoldProcessor::handleAsyncUpdate()
{
    // debounce: mentre giri Size o cambi tipo non si caricano decine di IR al secondo
    // (la coda del motore di convoluzione si riempirebbe e potrebbe rompersi).
    // Il thread audio chiede l'aggiornamento a ogni blocco finché la IR non è caricata: il timer riparte
    // solo se il valore voluto è cambiato davvero, altrimenti non scatterebbe mai.
    const int t = irTypeWanted.load(); const float sz = irSizeWanted.load(), ch = irCharWanted.load();
    if (t != irQueuedType || std::abs (sz - irQueuedSize) > 1.0e-4f || std::abs (ch - irQueuedChar) > 1.0e-4f)
    {
        irQueuedType = t; irQueuedSize = sz; irQueuedChar = ch;
        startTimer (t != irTypeLoaded.load() ? 60 : 250);   // cambio di tipo: subito; Size/Character: dopo una pausa
    }
    else if (! isTimerRunning()) startTimer (60);
}

void FoldProcessor::timerCallback()
{
    stopTimer();
    loadIRNow();
}

void FoldProcessor::loadIRNow()
{
    const int type = irTypeWanted.load(); const float size = irSizeWanted.load(), chr = irCharWanted.load();
    if (! rumbleir::usesIR (type)) return;
    if (type == rumbleir::userType)
    {
        juce::String path; { const juce::ScopedLock sl (irLock); path = irPath; }
        juce::File f (path);
        if (path.isNotEmpty() && f.existsAsFile()) rumble.loadFile (f);
        else rumble.loadGenerated (rumbleir::Room, size, chr);   // nessuna IR scelta: Room
    }
    else rumble.loadGenerated (type, size, chr);
    irTypeLoaded = type; irSizeLoaded = size; irCharLoaded = chr;
}

void FoldProcessor::loadUserIR (const juce::File& f)
{
    { const juce::ScopedLock sl (irLock); irPath = f.getFullPathName(); }
    if (auto* prm = apvts.getParameter ("rumbleType"))
        prm->setValueNotifyingHost (prm->convertTo0to1 ((float) rumbleir::userType));
    irTypeWanted = rumbleir::userType; irTypeLoaded = -1;
    loadIRNow();
}

void FoldProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", 2, nullptr);
    state.setProperty ("program", currentProgram, nullptr);
    state.setProperty ("nFactory", numFactoryPresets(), nullptr);
    state.setProperty ("uiPage", uiPage.load(), nullptr);
    state.setProperty ("curve", curve::toString (getCurve()), nullptr);
    state.setProperty ("rumbleCurve", curve::toString (getRumbleCurve()), nullptr);
    { const juce::ScopedLock sl (irLock); state.setProperty ("irPath", irPath, nullptr); }
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void FoldProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto vt = juce::ValueTree::fromXml (*xml);
            migrateState (vt);
            {
                // i progetti vecchi contavano 14 preset di fabbrica prima di quelli utente
                const int nf = (int) vt.getProperty ("nFactory", 14);
                int prog = (int) vt.getProperty ("program", 0);
                prog = prog < nf ? 0 : prog - nf + numFactoryPresets();
                currentProgram = juce::jlimit (0, juce::jmax (0, getNumPrograms() - 1), prog);
            }
            uiPage = juce::jlimit (0, 5, (int) vt.getProperty ("uiPage", 0));
            apvts.replaceState (vt);
            { const juce::ScopedLock sl (irLock); irPath = vt.getProperty ("irPath", "").toString(); }
            setCurve (curve::fromString (vt.getProperty ("curve", curve::toString (curve::flat())).toString()));
            setRumbleCurve (curve::fromString (vt.getProperty ("rumbleCurve", curve::toString (defaultRumbleCurve())).toString()));
            irTypeLoaded = -1; triggerAsyncUpdate();
            setLatencySamples (expectedLatency());          // l'host la conosce subito
            history.undo.clear(); history.redo.clear();     // Cmd+Z non torna a uno stato di un altro progetto
        }
}

juce::AudioProcessorEditor* FoldProcessor::createEditor()
{
   #if JUCE_WEB_BROWSER
    return new WebEditor (*this);
   #else
    return new FoldEditor (*this);
   #endif
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FoldProcessor(); }


// ---------- misuratori di fase sulle basse (< 150 Hz) ----------
// L/R: correlazione tra sinistra e destra dell'uscita (+1 mono solido, 0 largo, -1 si cancella in mono).
// In/Out: correlazione tra l'ingresso (ritardato della latenza) e l'uscita: dice se il plugin ha spostato la fase del low end.
void FoldProcessor::phaseMeterIn (const juce::AudioBuffer<float>& buffer)
{
    const int n = buffer.getNumSamples(), nch = juce::jmin (2, buffer.getNumChannels());
    if (nch == 0) return;
    for (int i = 0; i < n; ++i)
    {
        float m = buffer.getSample (0, i); if (nch > 1) m = 0.5f * (m + buffer.getSample (1, i));
        pmIn1 += pmA * (m - pmIn1); pmIn2 += pmA * (pmIn1 - pmIn2);
        pmRing[(size_t) (pmW & (pmRingSize - 1))] = pmIn2; ++pmW;
    }
}

void FoldProcessor::phaseMeterOut (const juce::AudioBuffer<float>& buffer)
{
    const int n = buffer.getNumSamples(), nch = juce::jmin (2, buffer.getNumChannels());
    if (nch == 0) return;
    const int lat = juce::jlimit (0, pmRingSize - 1, getLatencySamples());
    const auto base = pmW - (juce::int64) n - lat;      // campione d'ingresso che corrisponde al primo d'uscita
    for (int i = 0; i < n; ++i)
    {
        const float l = buffer.getSample (0, i), r = nch > 1 ? buffer.getSample (1, i) : l;
        pmL1 += pmA * (l - pmL1); pmL2 += pmA * (pmL1 - pmL2);
        pmR1 += pmA * (r - pmR1); pmR2 += pmA * (pmR1 - pmR2);
        const float o = 0.5f * (pmL2 + pmR2);
        const float in = base + i >= 0 ? pmRing[(size_t) ((base + i) & (pmRingSize - 1))] : 0.0f;
        pmLR += pmAv * (pmL2 * pmR2 - pmLR); pmLL += pmAv * (pmL2 * pmL2 - pmLL); pmRR += pmAv * (pmR2 * pmR2 - pmRR);
        paLR += pmAv * (l * r - paLR); paLL += pmAv * (l * l - paLL); paRR += pmAv * (r * r - paRR);
        pmIO += pmAv * (in * o - pmIO); pmII += pmAv * (in * in - pmII); pmOO += pmAv * (o * o - pmOO);
    }
    const float floor = 1.0e-7f;   // circa -70 dB: sotto non c'è niente da misurare
    phaseLR.store (pmLL > floor && pmRR > floor ? juce::jlimit (-1.0f, 1.0f, pmLR / std::sqrt (pmLL * pmRR)) : 2.0f);
    phaseLRall.store (paLL > floor && paRR > floor ? juce::jlimit (-1.0f, 1.0f, paLR / std::sqrt (paLL * paRR)) : 2.0f);
    phaseIO.store (pmII > floor && pmOO > floor ? juce::jlimit (-1.0f, 1.0f, pmIO / std::sqrt (pmII * pmOO)) : 2.0f);
}
