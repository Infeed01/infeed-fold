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
    {   // bypass: l'uscita deve essere identica all'ingresso (ritardato della latenza)
        std::vector<float> ob; int Lb = run ("bypass", [&] (FoldProcessor& p) { setP (p, "bypass", 1); setP (p, "drive", 40); setP (p, "rumbleOn", 1); }, &ob);
        double e2 = 0; for (int i = Lb + 2000; i < N; i++) e2 = std::max (e2, (double) std::abs (ob[(size_t) i] - kick[(size_t) (i - Lb)]));
        printf ("  bypass max err: %.6f\n", e2);
    }
    run ("swap_BA", [&] (FoldProcessor& p) { setP (p, "stageB", 1); setP (p, "swapStages", 1); setP (p, "shapeB", 5); setP (p, "out", 0); });
    run ("swap_AB", [&] (FoldProcessor& p) { setP (p, "stageB", 1); setP (p, "swapStages", 0); setP (p, "shapeB", 5); setP (p, "out", 0); });
    for (int d = 0; d < 7; ++d)
    {
        run ("env_dest" + std::to_string (d), [&] (FoldProcessor& p) { setP (p, "envOn", 1); setP (p, "envDest", (float) d); setP (p, "envDepth", 100); setP (p, "stageB", 1); setP (p, "out", 0); });
        run ("lfo_dest" + std::to_string (d), [&] (FoldProcessor& p) { setP (p, "lfoOn", 1); setP (p, "lfoDest", (float) d); setP (p, "lfoDepth", -100); setP (p, "lfoShape", (float) (d % 6)); setP (p, "lfoSync", (float) (d % 11)); setP (p, "out", 0); });
    }
    run ("high_-60_sub+12", [&] (FoldProcessor& p) { setP (p, "sub", 90); setP (p, "highGain", -60); setP (p, "subGain", 12); setP (p, "out", 0); });
    // auto gain: volume ponderato K di uscita vs ingresso, con distorsioni molto diverse
    for (int pr : { 1, 3, 4, 5, 7 })
    {
        std::vector<float> oa; int La = run ("ag_" + std::to_string (pr), [&] (FoldProcessor& p) { p.setCurrentProgram (pr); setP (p, "autoGain", 1); setP (p, "out", 0); }, &oa, true);
        // misura semplice in stile K (shelf alte + passa alto) sull'ultima metà
        auto kw = [&] (const std::vector<float>& v, int off) {
            juce::dsp::IIR::Filter<float> a, b; a.coefficients = juce::dsp::IIR::Coefficients<float>::makeHighShelf (sr, 1681.0, 0.7071, 1.585f);
            b.coefficients = juce::dsp::IIR::Coefficients<float>::makeHighPass (sr, 38.0, 0.5); double e = 0; int n = 0;
            for (int i = 0; i < N - off; i++) { float y = b.processSample (a.processSample (v[(size_t) (i + off)])); if (i > N / 2) { e += y * y; n++; } }
            return 10 * std::log10 (e / n + 1e-12); };
        printf ("  auto gain preset %d: ingresso %.2f dB, uscita %.2f dB (diff %.2f)\n", pr, kw (kick, 0), kw (oa, La), kw (oa, La) - kw (kick, 0));
    }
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
        if (auto* fe = dynamic_cast<FoldEditor*> (ed.get())) fe->showPage (0);
        auto img0 = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::File f0 ("/tmp/fold33_main.png"); f0.deleteFile(); auto os0 = f0.createOutputStream(); png.writeImageToStream (img0, *os0);
        setP (p, "envOn", 1); setP (p, "lfoOn", 1);
        if (auto* fe = dynamic_cast<FoldEditor*> (ed.get())) fe->showPage (3);
        auto img2 = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        juce::File f2 ("/tmp/fold3_special.png"); f2.deleteFile(); auto os2 = f2.createOutputStream(); png.writeImageToStream (img2, *os2);
    }
    return 0;
}
