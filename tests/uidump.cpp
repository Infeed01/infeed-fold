#include "../Source/PluginProcessor.h"
#include "../Source/UiBridge.h"
#include <cstdio>

// stampa i messaggi "init" e "tick" dell'interfaccia (per provare la pagina in un browser normale)
int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    FoldProcessor p; p.setCurrentProgram (1);
    const double sr = 44100; const int B = 512;
    p.prepareToPlay (sr, B);
    UiBridge br (p);
    auto initJson = juce::JSON::toString (br.makeInit(), true);
    juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer m; double ph = 0;
    const int total = (int) (sr * 0.62);   // un kick + 0.12 s
    juce::String tick;
    for (int s = 0; s < total; s += B)
    {
        for (int i = 0; i < B; ++i)
        {
            const int k = s + i; const double t = k / sr;
            const double f = 45 + 150 * std::exp (-t * 30); ph += 2 * M_PI * f / sr;
            const float v = (float) (0.9 * std::sin (ph) * std::exp (-t * 4.0));
            buf.setSample (0, i, v); buf.setSample (1, i, v);
        }
        p.processBlock (buf, m);
        if (s >= (int) (sr * 0.25) && tick.isEmpty()) tick = juce::JSON::toString (br.makeTick(), true);
    }
    // valida anche la gestione dei messaggi
    juce::var msg (new juce::DynamicObject()); msg.getDynamicObject()->setProperty ("t", "set");
    msg.getDynamicObject()->setProperty ("id", "drive"); msg.getDynamicObject()->setProperty ("n", 0.5);
    br.handle (msg);
    auto t2 = juce::JSON::toString (br.makeTick(), true);
    // appena inserito: l'uscita deve essere identica all'ingresso (ritardata della latenza)
    {
        FoldProcessor q; q.prepareToPlay (sr, B);
        juce::AudioBuffer<float> b4 (2, B); std::vector<float> in, out; double ph4 = 0;
        for (int s = 0; s < (int) (sr * 1.0); s += B)
        {
            for (int i = 0; i < B; ++i)
            {
                const int kk = (s + i) % 17640; const double t = kk / sr; if (kk == 0) ph4 = 0;
                ph4 += 2 * M_PI * (45 + 150 * std::exp (-t * 30)) / sr;
                const float v = (float) (0.95 * std::sin (ph4) * std::exp (-t * 3.0)); in.push_back (v);
                b4.setSample (0, i, v); b4.setSample (1, i, v);
            }
            q.processBlock (b4, m);
            for (int i = 0; i < B; ++i) out.push_back (b4.getSample (0, i));
        }
        const int L = q.getLatencySamples(); double maxd = 0;
        for (size_t i = (size_t) L + 2000; i < out.size(); ++i) maxd = std::max (maxd, (double) std::abs (out[i] - in[i - (size_t) L]));
        fprintf (stderr, "  default: latency %d, max difference %.9f\n", L, maxd);
    }
    rumbleir::generatedMakeup = (float) juce::SystemStats::getEnvironmentVariable ("RT_MK", "0.003").getDoubleValue();
    // livello del rumble per tipo (motore da solo): kick a 150 BPM, 8 colpi
    {
        for (int type = 0; type < rumbleir::numTypesAll; ++type)
        {
            if (type == rumbleir::userType) continue;
            RumbleEngine re; re.prepare (sr, B);
            if (type != 0) re.loadGenerated (type, 0.7f, 0.5f);
            std::vector<float> in ((size_t) B), out ((size_t) B); std::vector<int> age ((size_t) B);
            // lascia caricare la IR (avviene in background)
            for (int k = 0; k < 60; ++k) { std::fill (in.begin(), in.end(), 0.0f); RumbleEngine::Settings st {}; st.type = type; st.size = .7f; st.tone = 260; st.level = 1; st.duckSeconds = .4f;
                st.duckAttS = .001f; st.smooth = .08f; re.process (in.data(), out.data(), age.data(), B, st); juce::Thread::sleep (10); }
            double e = 0; double ph5 = 0; const int per = (int) (sr * 0.4); long n = 0; std::vector<float> dumpv;
            for (int s = 0; s < per * 8; s += B)
            {
                for (int i = 0; i < B; ++i, ++n)
                {
                    const int kk = (int) (n % per); const double t = kk / sr; if (kk == 0) ph5 = 0;
                    ph5 += 2 * M_PI * (45 + 150 * std::exp (-t * 30)) / sr;
                    in[(size_t) i] = (float) (0.9 * std::sin (ph5) * std::exp (-t * 3.0)); age[(size_t) i] = kk;
                }
                RumbleEngine::Settings st {}; st.type = type; st.size = .7f; st.preMs = 0; st.driveDb = (float) juce::SystemStats::getEnvironmentVariable ("RT_DRIVE", "12").getDoubleValue(); st.tone = 260; st.duckDepth = 0; st.duckSeconds = .4f;
                st.level = 1; st.bounce = 0; st.pulsePhase = nullptr; st.duckAttS = .001f; st.smooth = .08f;
                re.process (in.data(), out.data(), age.data(), B, st);
                if (s > per * 2) for (float v : out) e += v * v;
                if (s >= per * 6 && s < per * 7) dumpv.insert (dumpv.end(), out.begin(), out.end());
            }
            juce::File ("/tmp/rt_" + juce::String (type) + ".raw").replaceWithData (dumpv.data(), dumpv.size() * sizeof (float));
            fprintf (stderr, "  rumble type %2d %-14s rms %.1f dB\n", type, rumbleir::typeNames[type], 10 * std::log10 (e / (per * 6) + 1e-12));
        }
    }
    // plugin appena inserito (e Init da un altro preset): l'uscita deve essere identica all'ingresso ritardato
    for (int scenario = 0; scenario < 2; ++scenario)
    {
        FoldProcessor q; if (scenario == 1) { q.setCurrentProgram (3); q.setCurrentProgram (0); }
        q.prepareToPlay (sr, B);
        juce::AudioBuffer<float> b4 (2, B); std::vector<float> in, out; double ph4 = 0; const int per = (int) (sr * 0.4);
        for (int s = 0; s < per * 3; s += B)
        {
            for (int i = 0; i < B; ++i)
            {
                const int kk = (s + i) % per; const double t = kk / sr; if (kk == 0) ph4 = 0;
                ph4 += 2 * M_PI * (45 + 150 * std::exp (-t * 30)) / sr;
                const float v = (float) (0.9 * std::sin (ph4) * std::exp (-t * 3.0)); b4.setSample (0, i, v); b4.setSample (1, i, v); in.push_back (v);
            }
            q.processBlock (b4, m);
            for (int i = 0; i < B; ++i) out.push_back (b4.getSample (0, i));
        }
        const int L = q.getLatencySamples(); double mx = 0;
        for (size_t i = (size_t) L + 4096; i < out.size(); ++i) mx = std::max (mx, (double) std::abs (out[i] - in[i - (size_t) L]));
        fprintf (stderr, "  default scenario %d: latency %d, max diff %.2e\n", scenario, L, mx);
    }
    // valori scritti a mano
    for (auto [id, txt] : std::vector<std::pair<const char*, const char*>> { {"drive","12"},{"drive","12 dB"},{"tone","9k"},{"tone","4500"},{"focusFreq","120"},{"charA","35"},{"gate","off"},{"gate","-40"},{"out","-6"},{"envDec","250"},{"lfoRate","2.5"},{"rumbleSize","80"} })
    {
        auto* r = p.apvts.getParameter (id);
        UiBridge::setFromText (*r, txt);
        fprintf (stderr, "  %-10s typed %-6s -> %s\n", id, txt, r->getCurrentValueAsText().toRawUTF8());
    }
    // preset personali
    {
        const int before = p.getNumPrograms();
        const bool ok = p.saveUserPreset ("Test Kick ÜBER/1");
        fprintf (stderr, "  save=%d programs %d -> %d, current=%d name=%s\n", ok, before, p.getNumPrograms(), p.getCurrentProgram(), p.getProgramName (p.getCurrentProgram()).toRawUTF8());
        p.setCurrentProgram (0); p.setCurrentProgram (before);
        fprintf (stderr, "  reload drive=%s tone=%s\n", p.apvts.getParameter ("drive")->getCurrentValueAsText().toRawUTF8(), p.apvts.getParameter ("tone")->getCurrentValueAsText().toRawUTF8());
        const bool del = p.deleteUserPreset (before);
        fprintf (stderr, "  delete=%d programs=%d current=%d\n", del, p.getNumPrograms(), p.getCurrentProgram());
    }
    // Punch Pitch: con pitch 0 il Re-pitch deve dare lo stesso suono, solo ritardato della latenza aggiunta
    {
        auto run = [&] (bool on, int mode, int pos, float semis, std::vector<float>& outL, int& lat)
        {
            FoldProcessor q; q.setCurrentProgram (1); q.prepareToPlay (sr, B);
            auto setp = [&] (const char* id, float v) { auto* r = q.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
            setp ("pitchOn", on ? 1.0f : 0.0f); setp ("pitchMode", (float) mode); setp ("pitchPos", (float) pos); setp ("pitchSemi", semis);
            juce::AudioBuffer<float> b3 (2, B); double ph3 = 0; const int per = (int) (sr * 0.4);
            outL.clear();
            for (int s = 0; s < per * 4; s += B)
            {
                for (int i = 0; i < B; ++i)
                {
                    const int kk = (s + i) % per; const double t = kk / sr; if (kk == 0) ph3 = 0;
                    const double f = 45 + 150 * std::exp (-t * 30); ph3 += 2 * M_PI * f / sr;
                    const float v = (float) (0.8 * std::sin (ph3) * std::exp (-t * 3.0));
                    b3.setSample (0, i, v); b3.setSample (1, i, v);
                }
                q.processBlock (b3, m);
                for (int i = 0; i < B; ++i) outL.push_back (b3.getSample (0, i));
            }
            lat = q.getLatencySamples();
        };
        std::vector<float> ref, o; int lr = 0, lo = 0;
        run (false, 0, 0, 0, ref, lr);
        juce::File ("/tmp/pp_ref.raw").replaceWithData (ref.data(), ref.size() * sizeof (float));
        for (auto [mode, pos, semis, name] : std::vector<std::tuple<int,int,float,const char*>> {
                 {0,0,0.0f,"re-pitch pre 0st"}, {0,1,0.0f,"re-pitch post 0st"}, {0,0,7.0f,"re-pitch pre +7"}, {0,1,-7.0f,"re-pitch post -7"},
                 {0,0,12.0f,"re-pitch pre +12"}, {1,0,5.0f,"freq shift pre +5"}, {1,1,-12.0f,"freq shift post -12"} })
        {
            run (true, mode, pos, semis, o, lo);
            const int d = lo - lr; double err = 0, en = 0, peak = 0; bool finite = true;
            for (size_t i = (size_t) d + 2000; i < ref.size(); ++i)
            {
                const double a = ref[i - (size_t) d], b = o[i];
                if (! std::isfinite (b)) finite = false;
                err += (a - b) * (a - b); en += a * a; peak = std::max (peak, std::abs (b));
            }
            { juce::String fn = juce::String ("/tmp/pp_") + juce::String (name).replaceCharacters (" +-", "_pm") + ".raw";
              juce::File (fn).replaceWithData (o.data() + d, (o.size() - (size_t) d) * sizeof (float)); }
            fprintf (stderr, "  %-20s latency +%d, diff %.1f dB, peak %.2f, finite %d\n", name, d, 10 * std::log10 (err / en + 1e-30), peak, (int) finite);
        }
    }
    // conteggio colpi su kick lunghi e saturati (8 colpi a 150 BPM)
    {
        FoldProcessor q; q.prepareToPlay (sr, B); juce::AudioBuffer<float> b2 (2, B); double ph2 = 0; const int per = (int) (sr * 0.4);
        for (int s = 0; s < per * 8; s += B)
        {
            for (int i = 0; i < B; ++i)
            {
                const int k = (s + i) % per; const double t = k / sr; if (k == 0) ph2 = 0;
                const double f = 45 + 150 * std::exp (-t * 30); ph2 += 2 * M_PI * f / sr;
                const float v = (float) (std::tanh (6.0 * std::sin (ph2) * std::exp (-t * 1.0)) * 0.9);
                b2.setSample (0, i, v); b2.setSample (1, i, v);
            }
            const int before = q.hitCount.load(); q.processBlock (b2, m);
            if (q.hitCount.load() != before) fprintf (stderr, "  hit near %.3f beats\n", (s + B - q.sinceHit.load() * sr) / per);
        }
        fprintf (stderr, "hits on 8 long saturated kicks: %d\n", q.hitCount.load());
    }
    printf ("{\"init\":%s,\"tick\":%s,\"tick2\":%s}\n", initJson.toRawUTF8(), tick.toRawUTF8(), t2.toRawUTF8());
    return 0;
}
