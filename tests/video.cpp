#include "../Source/PluginProcessor.h"
#include "../Source/UiBridge.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <map>

// Render per i video: fa suonare un wav dentro FORGE KICK con i parametri animati nel tempo.
// Scrive l'audio processato e, per ogni fotogramma, il messaggio "tick" che riceve l'interfaccia.
// uso: FoldVideo script.json outdir
// script: { "wav": "...", "fps": 30, "dur": 8,
//           "keys": { "drive": [[0,0],[1.6,0],[4,24]], "bypass": [[0,1],[1.6,0]] },
//           "curve": "x,y,t;...", "rumbleCurve": "..." }
// i valori fra due chiavi sono interpolati; per scelte e interruttori vale la chiave precedente

static float valueAt (const juce::Array<juce::var>& keys, double t, bool stepped)
{
    float v = (float) (double) (*keys[0].getArray())[1];
    for (int i = 0; i < keys.size(); ++i)
    {
        auto& k = *keys[i].getArray(); const double kt = k[0]; const float kv = (float) (double) k[1];
        if (t < kt)
        {
            if (stepped || i == 0) return v;
            auto& pk = *keys[i - 1].getArray(); const double pt = pk[0];
            const double a = juce::jlimit (0.0, 1.0, (t - pt) / juce::jmax (1e-9, kt - pt));
            const double s = a * a * (3 - 2 * a);                // morbido all'inizio e alla fine
            return (float) (v + (kv - v) * s);
        }
        v = kv;
    }
    return v;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc < 3) { fprintf (stderr, "uso: FoldVideo script.json outdir\n"); return 1; }
    auto script = juce::JSON::parse (juce::File (argv[1]).loadFileAsString());
    juce::File outDir (argv[2]); outDir.createDirectory();

    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (juce::File (script["wav"].toString())));
    if (! rd) { fprintf (stderr, "wav non letto\n"); return 1; }
    const double sr = rd->sampleRate;
    const double fps = script.getProperty ("fps", 30.0);
    const double dur = script.getProperty ("dur", 8.0);
    const int total = (int) (dur * sr);
    juce::AudioBuffer<float> in (2, (int) rd->lengthInSamples);
    rd->read (&in, 0, (int) rd->lengthInSamples, 0, true, true);

    FoldProcessor p;
    // sidechain facoltativo (Layer Lock): un secondo wav che arriva sul bus sidechain
    juce::AudioBuffer<float> sc;
    const bool hasSc = script.hasProperty ("sidechain");
    if (hasSc)
    {
        std::unique_ptr<juce::AudioFormatReader> r2 (fm.createReaderFor (juce::File (script["sidechain"].toString())));
        if (! r2) { fprintf (stderr, "sidechain non letto\n"); return 1; }
        sc.setSize (2, (int) r2->lengthInSamples); r2->read (&sc, 0, (int) r2->lengthInSamples, 0, true, true);
        p.enableAllBuses();
    }
    const double learnAt = script.getProperty ("learnAt", -1.0);
    bool learnAsked = false, learnApplied = false;
    if (script.hasProperty ("curve")) p.setCurve (curve::fromString (script["curve"].toString()));
    if (script.hasProperty ("rumbleCurve")) p.setRumbleCurve (curve::fromString (script["rumbleCurve"].toString()));
    const int B = (int) std::round (sr / fps);
    p.prepareToPlay (sr, B);
    UiBridge br (p);

    std::map<juce::String, std::pair<juce::RangedAudioParameter*, juce::Array<juce::var>>> keys;
    if (auto* o = script["keys"].getDynamicObject())
        for (auto& nv : o->getProperties())
            if (auto* r = p.apvts.getParameter (nv.name.toString()))
                keys[nv.name.toString()] = { r, *nv.value.getArray() };
    auto apply = [&] (double t)
    {
        for (auto& [id, pk] : keys)
        {
            auto* r = pk.first;
            const bool stepped = dynamic_cast<juce::AudioParameterChoice*> (r) || dynamic_cast<juce::AudioParameterBool*> (r);
            const float n = r->convertTo0to1 (valueAt (pk.second, t, stepped));
            if (std::abs (r->getValue() - n) > 1e-6f) r->setValueNotifyingHost (n);
        }
    };
    apply (0);
    juce::File (outDir.getChildFile ("init.json")).replaceWithText (juce::JSON::toString (br.makeInit(), true));

    juce::AudioBuffer<float> out (2, total), blk (hasSc ? 4 : 2, B);
    juce::MidiBuffer midi;
    juce::FileOutputStream ticks (outDir.getChildFile ("ticks.jsonl"));
    ticks.setPosition (0); ticks.truncate();
    const int n = (int) in.getNumSamples();
    for (int s = 0, f = 0; s < total; s += B, ++f)
    {
        apply (s / sr);
        const int len = juce::jmin (B, total - s);
        blk.clear();
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < len; ++i) blk.setSample (c, i, in.getSample (juce::jmin (c, in.getNumChannels() - 1), (s + i) % n));
        if (hasSc)
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < len; ++i) blk.setSample (2 + c, i, sc.getSample (juce::jmin (c, sc.getNumChannels() - 1), (s + i) % sc.getNumSamples()));
        if (learnAt >= 0 && ! learnAsked && s / sr >= learnAt) { p.requestLearn(); learnAsked = true; }
        p.processBlock (blk, midi);
        if (learnAsked && ! learnApplied && p.lock.learnState.load() == 2) { p.applyLearn(); learnApplied = true; fprintf (stderr, "learn at %.2f s\n", s / sr); }
        for (int c = 0; c < 2; ++c) out.copyFrom (c, s, blk, c, 0, len);
        ticks << juce::JSON::toString (br.makeTick(), true) << "\n";
    }
    ticks.flush();
    // la latenza del plugin: l'audio va anticipato per stare a tempo con l'immagine
    const int lat = p.getLatencySamples();
    juce::AudioBuffer<float> al (2, total); al.clear();
    for (int c = 0; c < 2; ++c) al.copyFrom (c, 0, out, c, lat, total - lat);
    // come nel mixer della DAW: il sub in sidechain suona insieme a questo layer
    if (hasSc && (bool) script.getProperty ("mixSidechain", false))
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < total; ++i) al.addSample (c, i, sc.getSample (juce::jmin (c, sc.getNumChannels() - 1), i % sc.getNumSamples()));
    juce::WavAudioFormat wf;
    outDir.getChildFile ("audio.wav").deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w (wf.createWriterFor (new juce::FileOutputStream (outDir.getChildFile ("audio.wav")), sr, 2, 32, {}, 0));
    w->writeFromAudioSampleBuffer (al, 0, total);
    fprintf (stderr, "frames=%d lat=%d peak=%.3f\n", (total + B - 1) / B, lat, al.getMagnitude (0, total));
    return 0;
}
