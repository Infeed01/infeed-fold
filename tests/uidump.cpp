#include "../Source/PluginProcessor.h"
#include "../Source/UiBridge.h"
#include <cstdio>

// stampa i messaggi "init" e "tick" dell'interfaccia (per provare la pagina in un browser normale)
int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    if (juce::SystemStats::getEnvironmentVariable ("METAL", "").isNotEmpty())
    {
        // Metal vs Metal Lock su un kick che scende da 180 a 45 Hz: scrive le due uscite per l'analisi
        const float fs = 44100.0f * 4; const int n = (int) (fs * 0.4f);
        for (int model : { (int) fold::Metal, (int) fold::MetalLock })
        {
            fold::State st; st.lockWant = 349.23f; std::vector<float> y ((size_t) n); double ph = 0;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / (double) fs; ph += 2 * M_PI * (45 + 135 * std::exp (-t * 20)) / fs;
                y[(size_t) i] = fold::process (model, (float) (2.5 * std::sin (ph) * std::exp (-t * 3)), 0.5f, st, fs);
            }
            juce::File ("/tmp/metal_" + juce::String (model) + ".raw").replaceWithData (y.data(), y.size() * 4);
        }
        return 0;
    }
    if (juce::SystemStats::getEnvironmentVariable ("CLICKS", "").isNotEmpty())
    {
        // misura dei click del Re-pitch: seconda differenza dell'uscita rispetto a quella dell'ingresso
        const double sr = 44100; const int B = 256, L = (int) (0.03 * sr), per = (int) (sr * 0.4), nk = 12;
        double worst = 0;
        for (int variant = 0; variant < 4; ++variant)
        for (float semis : { -12.0f, -7.0f, -3.0f, 3.0f, 7.0f, 12.0f })
        for (float glide : { 0.0f, 80.0f })
        {
            pitch::PunchPitch pp; pp.prepare (sr, L);
            std::vector<float> x ((size_t) (per * nk)), y (x.size());
            std::vector<juce::uint8> h (x.size(), 0);
            juce::Random rnd (variant * 100 + (int) semis);
            double ph = 0;
            for (int k = 0; k < nk; ++k)
            {
                const double f0 = 120 + rnd.nextFloat() * 120, fe = 38 + rnd.nextFloat() * 20, dec = 1.5 + rnd.nextFloat() * 4;
                for (int i = 0; i < per; ++i)
                {
                    const double t = i / sr; ph += 2 * M_PI * (fe + (f0 - fe) * std::exp (-t * 30)) / sr;
                    double v = 0.8 * std::sin (ph) * std::exp (-t * dec);
                    if (variant >= 2) v = std::tanh (4 * v) * 0.8;          // kick saturato: armoniche
                    x[(size_t) (k * per + i)] += (float) v;
                }
                h[(size_t) (k * per)] = 1;
                if (variant == 1 || variant == 3)                            // secondo colpo falso (coda/clap) mentre il primo suona
                    h[(size_t) (k * per + (int) (sr * (0.02 + 0.08 * rnd.nextFloat())))] = 1;
            }
            for (size_t s = 0; s < x.size(); s += B)
            {
                const int n = (int) std::min ((size_t) B, x.size() - s);
                const float* in[2] = { x.data() + s, x.data() + s }; float* o[2] = { y.data() + s, y.data() + s };
                pp.push (in, 1, n, h.data() + s, nullptr);
                pp.renderRepitch (o, 1, n, semis, nullptr, glide, 1.0f);
            }
            // click = picco di 2a differenza dell'uscita rispetto a quella dell'ingresso nei 15 ms intorno
            const int W = (int) (0.002 * sr); const size_t nb = x.size() / (size_t) W + 1;
            std::vector<float> bx (nb, 0.0f);
            for (size_t i = 2; i < x.size(); ++i) bx[i / (size_t) W] = std::max (bx[i / (size_t) W], std::abs (x[i] - 2 * x[i - 1] + x[i - 2]));
            const double rate2 = std::max (1.0, std::exp2 (semis / 6.0));
            double r = 0; int worstAt = 0;
            for (size_t i = 2000; i + (size_t) L < x.size(); ++i)
            {
                const size_t j = i + (size_t) L, b = i / (size_t) W;
                float lm = 0; for (size_t q = b > 8 ? b - 8 : 0; q <= std::min (nb - 1, b + 8); ++q) lm = std::max (lm, bx[q]);
                const double c = std::abs (y[j] - 2 * y[j - 1] + y[j - 2]) / (lm * rate2 + 2e-4);
                if (c > r) { r = c; worstAt = (int) (i % (size_t) per); }
            }
            worst = std::max (worst, r);
            if (variant == 1 && semis == 12.0f && glide == 0.0f)
            {
                juce::File ("/tmp/ck_x.raw").replaceWithData (x.data(), x.size() * 4);
                juce::File ("/tmp/ck_y.raw").replaceWithData (y.data() + L, (y.size() - (size_t) L) * 4);
                juce::String hs; for (size_t q = 0; q < h.size(); ++q) if (h[q]) hs << (int) q << " ";
                juce::File ("/tmp/ck_h.txt").replaceWithText (hs);
            }
            if (r > 1.3) fprintf (stderr, "  variant %d semis %+.0f glide %.0f: click ratio %.2f at %.1f ms\n", variant, semis, glide, r, worstAt * 1000.0 / sr);
        }
        fprintf (stderr, "  worst click ratio %.2f\n", worst);
        return 0;
    }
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
    {
        // frecce e Cmd+Z
        auto send = [&] (std::initializer_list<std::pair<const char*, juce::var>> kv)
        { juce::var m2 (new juce::DynamicObject()); for (auto& [k, v] : kv) m2.getDynamicObject()->setProperty (k, v); br.handle (m2); };
        auto txt = [&] (const char* id) { return p.apvts.getParameter (id)->getCurrentValueAsText(); };
        const auto d0 = txt ("drive");
        send ({ {"t","nudge"},{"id","drive"},{"d",1} }); send ({ {"t","nudge"},{"id","drive"},{"d",1} });
        const auto d2 = txt ("drive");
        send ({ {"t","nudge"},{"id","rumbleTone"},{"d",-1} });
        const auto rt = txt ("rumbleTone");
        send ({ {"t","begin"},{"id","out"} }); send ({ {"t","set"},{"id","out"},{"n",0.2} }); send ({ {"t","end"},{"id","out"} });
        const auto o1 = txt ("out");
        send ({ {"t","undo"} }); const auto u1 = txt ("out");
        send ({ {"t","undo"} }); const auto u2 = txt ("rumbleTone");
        send ({ {"t","undo"} }); const auto u3 = txt ("drive");
        send ({ {"t","redo"} }); const auto r1 = txt ("drive");
        fprintf (stderr, "  nudge drive %s -> %s, tone -> %s, out -> %s | undo out %s, tone %s, drive %s | redo drive %s\n",
                 d0.toRawUTF8(), d2.toRawUTF8(), rt.toRawUTF8(), o1.toRawUTF8(), u1.toRawUTF8(), u2.toRawUTF8(), u3.toRawUTF8(), r1.toRawUTF8());
    }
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
    // livello e differenze tra i tipi del rumble (motore da solo): kick a 150 BPM, 8 colpi
    {
        const bool calib = juce::SystemStats::getEnvironmentVariable ("RT_CALIB", "").isNotEmpty();
        std::vector<std::vector<float>> specs[2];
        for (int sat = 0; sat < 2; ++sat)
        for (int type = 0; type < rumbleir::numTypes; ++type)
        {
            RumbleEngine re; re.prepare (sr, B);
            if (rumbleir::usesIR (type)) re.loadGenerated (type == rumbleir::userType ? 0 : type, 0.7f, 0.5f);
            std::vector<float> in ((size_t) B), out ((size_t) B); std::vector<int> age ((size_t) B);
            RumbleEngine::Settings st; st.type = type; st.size = .7f; st.character = .5f; st.tone = 260; st.level = 1; st.satPre = sat == 1;
            st.driveDb = calib ? -60.0f : (float) juce::SystemStats::getEnvironmentVariable ("RT_DRIVE", "12").getDoubleValue();
            for (int k = 0; k < 60; ++k) { std::fill (in.begin(), in.end(), 0.0f); std::fill (age.begin(), age.end(), 1 << 20); re.process (in.data(), out.data(), age.data(), B, st); juce::Thread::sleep (10); }
            re.reset();
            double e = 0; double ph5 = 0; const int per = (int) (sr * 0.4); long n = 0; std::vector<float> dumpv;
            for (int s = 0; s < per * 8; s += B)
            {
                for (int i = 0; i < B; ++i, ++n)
                {
                    const int kk = (int) (n % per); const double t = kk / sr; if (kk == 0) ph5 = 0;
                    ph5 += 2 * M_PI * (45 + 150 * std::exp (-t * 30)) / sr;
                    in[(size_t) i] = (float) (0.9 * std::sin (ph5) * std::exp (-t * 3.0)); age[(size_t) i] = kk;
                }
                re.process (in.data(), out.data(), age.data(), B, st);
                if (s > per * 2) for (float v : out) e += v * v;
                if (s >= per * 6 && s < per * 7) dumpv.insert (dumpv.end(), out.begin(), out.end());
            }
            if (calib) { for (auto& v : dumpv) v *= 1000.0f; e *= 1.0e6; }   // a drive -60 dB la tanh è lineare: misura il motore
            juce::File ("/tmp/rt_" + juce::String (sat) + "_" + juce::String (type) + ".raw").replaceWithData (dumpv.data(), dumpv.size() * sizeof (float));
            fprintf (stderr, "  rumble %s %-10s rms %.1f dB\n", rumbleir::satNames[sat], rumbleir::typeNames[type], 10 * std::log10 (e / (per * 6) + 1e-12));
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
