#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <functional>

// render offline di un kick finto con varie impostazioni + screenshot dell'interfaccia
static void setP (FoldProcessor& p, const char* id, float v) { auto* par = p.apvts.getParameter (id); par->setValueNotifyingHost (par->convertTo0to1 (v)); }

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 44100; const int N = 44100 * 2, B = 512;
    std::vector<float> kick (N);
    double ph = 0;
    for (int i = 0; i < N; i++)
    {
        const int k = i % 22050; const double t = k / sr;            // due kick a 120 BPM sui quarti
        const double f = 45 + 150 * std::exp (-t * 30); ph += 2 * M_PI * f / sr;
        kick[(size_t) i] = (float) (0.9 * std::sin (ph) * std::exp (-t * (getenv ("SHORT") ? 25.0 : 4.0))) + 1e-4f * (float) ((i * 7919 % 2000) / 1000.0 - 1.0);
    }

    auto run = [&] (const std::string& name, std::function<void (FoldProcessor&)> cfg, std::vector<float>* outv = nullptr, bool quiet = false)
    {
        FoldProcessor p; cfg (p); p.prepareToPlay (sr, B); juce::Thread::sleep (getenv ("WAITIR") ? 400 : 0);
        juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer m; std::vector<float> o ((size_t) N);
        double peak = 0, rms = 0; bool bad = false;
        for (int s = 0; s < N; s += B)
        {
            int n = std::min (B, N - s); buf.setSize (2, n, false, false, true);
            for (int c = 0; c < 2; c++) for (int i = 0; i < n; i++) buf.setSample (c, i, kick[(size_t) (s + i)]);
            p.processBlock (buf, m);
            for (int i = 0; i < n; i++) { float y = buf.getSample (0, i); if (! std::isfinite (y)) bad = true; o[(size_t) (s + i)] = y; peak = std::max (peak, (double) std::abs (y)); rms += y * y; }
        }
        if (! quiet) printf ("%-28s lat=%d peak=%.3f rms=%.3f %s\n", name.c_str(), p.getLatencySamples(), peak, std::sqrt (rms / N), bad ? "NaN!" : "ok");
        if (outv) *outv = o;
        juce::File f ("/tmp/fold2_" + name + ".wav"); f.deleteFile();
        juce::WavAudioFormat wf; auto os = f.createOutputStream();
        std::unique_ptr<juce::AudioFormatWriter> w (wf.createWriterFor (os.release(), sr, 1, 24, {}, 0));
        juce::AudioBuffer<float> ob (1, N); ob.copyFrom (0, 0, o.data(), N); w->writeFromAudioSampleBuffer (ob, 0, N);
        return p.getLatencySamples();
    };

    for (int mdl = 0; mdl < fold::NumModels; ++mdl)
        for (float c : { 0.0f, 0.5f, 1.0f })
            run (std::string ("A_") + fold::modelNames[mdl] + "_c" + std::to_string ((int) (c * 10)),
                 [&] (FoldProcessor& p) { setP (p, "shape", (float) mdl); setP (p, "charA", c); setP (p, "drive", 18); setP (p, "out", 0); });

    for (int i = 0; i < (int) FoldProcessor::presets().size(); ++i)
        run (std::string ("preset_") + FoldProcessor::presets()[(size_t) i].name, [&] (FoldProcessor& p) { p.setCurrentProgram (i); });

    std::vector<float> o; int L = run ("mix0_sub_check", [&] (FoldProcessor& p) { setP (p, "mix", 0); setP (p, "out", 0); setP (p, "sub", 0); }, &o);
    double err = 0; for (int i = L; i < N; i++) err = std::max (err, (double) std::abs (o[(size_t) i] - kick[(size_t) (i - L)]));
    printf ("  mix0 max err vs input delayed: %.6f\n", err);
    run ("autogain_on", [&] (FoldProcessor& p) { p.setCurrentProgram (1); setP (p, "autoGain", 1); setP (p, "out", 0); });
    run ("autogain_off", [&] (FoldProcessor& p) { p.setCurrentProgram (1); setP (p, "out", 0); });
    run ("tail+100", [&] (FoldProcessor& p) { setP (p, "tail", 100); setP (p, "out", 0); });
    run ("transient+100_os8", [&] (FoldProcessor& p) { setP (p, "transient", 100); setP (p, "os", 3); setP (p, "out", 0); });
    run ("gate-40", [&] (FoldProcessor& p) { setP (p, "gate", -40); setP (p, "drive", 40); setP (p, "out", 0); setP (p, "clipMode", 2); });

    run ("rumble_on", [&] (FoldProcessor& p) { setP (p, "rumbleOn", 1); setP (p, "out", 0); });
    for (int t = 0; t < 7; ++t)
        run ("rumble_type" + std::to_string (t), [&] (FoldProcessor& p) { setP (p, "rumbleOn", 1); setP (p, "rumbleType", (float) t); setP (p, "rumblePulse", 0); setP (p, "out", 0); });
    run ("rumble_pulse16", [&] (FoldProcessor& p) { setP (p, "rumbleOn", 1); setP (p, "rumbleType", 6); setP (p, "rumblePulse", 2); setP (p, "rumbleBounce", 90); setP (p, "out", 0); });
    run ("reso_F_minor", [&] (FoldProcessor& p) { setP (p, "resoOn", 1); setP (p, "resoChord", 3); setP (p, "resoAmount", 100); setP (p, "resoDecay", 4000); setP (p, "resoDamp", 0); setP (p, "out", 0); });
    run ("curve_ramp", [&] (FoldProcessor& p) { setP (p, "curveOn", 1); p.setCurve (curve::shape (1)); setP (p, "out", 0); });
    for (int d = 0; d < 4; ++d)
        run ("curve_dest" + std::to_string (d), [&] (FoldProcessor& p) { setP (p, "curveOn", 1); setP (p, "curveDest", (float) d); setP (p, "stageB", 1); p.setCurve (curve::shape (5)); setP (p, "out", 0); });
    {   // la curva si salva e si ricarica con il progetto?
        FoldProcessor a; a.setCurve (curve::shape (4)); juce::MemoryBlock mb; a.getStateInformation (mb);
        FoldProcessor b; b.setStateInformation (mb.getData(), (int) mb.getSize());
        printf ("curva salvata/ricaricata: %s\n", curve::toString (a.getCurve()) == curve::toString (b.getCurve()) ? "ok" : "DIVERSA");
    }
    {   // il rilevatore trova i 4 kick?
        FoldProcessor p; p.prepareToPlay (sr, B); juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer m; int hits = 0;
        for (int s = 0; s < N; s += B) { int n = std::min (B, N - s); buf.setSize (2, n, false, false, true);
            for (int c = 0; c < 2; c++) for (int i = 0; i < n; i++) buf.setSample (c, i, kick[(size_t) (s + i)]);
            p.processBlock (buf, m); if (p.hitFlash.load() > 0.5f) { hits++; p.hitFlash.store (0.0f); } }
        printf ("colpi rilevati: %d (attesi 4)\n", hits);
    }

    // screenshot interfaccia
    {
        FoldProcessor p; p.setCurrentProgram (1); p.prepareToPlay (sr, B);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setVisible (true);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::File f ("/tmp/fold2_ui.png"); f.deleteFile();
        juce::PNGImageFormat png; auto os = f.createOutputStream(); png.writeImageToStream (img, *os);
        printf ("ui %dx%d\n", img.getWidth(), img.getHeight());
        p.setCurrentProgram (12);
        if (auto* fe = dynamic_cast<FoldEditor*> (ed.get())) fe->showPage (2);
        auto img2 = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::File f2 ("/tmp/fold3_special.png"); f2.deleteFile(); auto os2 = f2.createOutputStream(); png.writeImageToStream (img2, *os2);
    }
    return 0;
}
