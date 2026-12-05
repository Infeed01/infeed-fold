#include "../Source/PluginProcessor.h"
#include "../Source/UiBridge.h"
#include <cstdio>

// stampa i messaggi "init" e "tick" dell'interfaccia (per provare la pagina in un browser normale)
static void setParam (FoldProcessor& p, const char* id, float v) { auto* r = p.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); }

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    if (juce::SystemStats::getEnvironmentVariable ("FULL", "").isNotEmpty())
    {
        // processore completo: kick realistici (diversi tra loro) a 150 BPM
        const double sr = 48000; const int B = 256, per = (int) (sr * 0.4), nk = 16, N = per * nk;
        std::vector<float> kick ((size_t) N);
        juce::Random rnd (7); double ph = 0;
        for (int k = 0; k < nk; ++k)
        {
            const double f0 = 140 + rnd.nextFloat() * 160, fe = 40 + rnd.nextFloat() * 15, dec = 2 + rnd.nextFloat() * 5, sw = 20 + rnd.nextFloat() * 30;
            for (int i = 0; i < per; ++i)
            {
                const double t = i / sr; ph += 2 * M_PI * (fe + (f0 - fe) * std::exp (-t * sw)) / sr;
                double v = std::tanh (3 * std::sin (ph)) * std::exp (-t * dec) * 0.7;
                if (i < (int) (0.004 * sr)) v += 0.4 * (rnd.nextFloat() * 2 - 1) * (1 - i / (0.004 * sr));   // click d'attacco
                kick[(size_t) (k * per + i)] = (float) v;
            }
        }
        auto render = [&] (std::function<void (FoldProcessor&)> cfg, bool switchAfter, int newType = 0)
        {
            FoldProcessor p; cfg (p); p.prepareToPlay (sr, B);
            if (switchAfter) { setParam (p, "rumbleType", (float) newType); }
            std::vector<float> o ((size_t) N); juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm;
            for (int warm = 0; warm < 2; ++warm)
            for (int s = 0; s < N; s += B)
            {
                for (int c = 0; c < 2; ++c) for (int i = 0; i < B; ++i) buf.setSample (c, i, kick[(size_t) (s + i)]);
                p.processBlock (buf, mm);
                if (warm == 0 && s == B * 8) { if (switchAfter) p.reloadIRForTest(); juce::Thread::sleep (300); }
                if (warm == 1) for (int i = 0; i < B; ++i) o[(size_t) (s + i)] = buf.getSample (0, i);
            }
            return std::make_pair (o, p.getLatencySamples());
        };
        if (juce::SystemStats::getEnvironmentVariable ("IMG", "").isNotEmpty())
        {
            // segnale stereo: kick al centro + lato largo (rumore filtrato diverso a sinistra e destra)
            juce::Random rr (3); std::vector<float> sL ((size_t) N), sR ((size_t) N); float a = 0, b2 = 0;
            for (int i = 0; i < N; ++i) { a = 0.97f * a + 0.2f * (rr.nextFloat() - 0.5f); b2 = 0.97f * b2 + 0.2f * (rr.nextFloat() - 0.5f);
                                          sL[(size_t) i] = kick[(size_t) i] + a + 0.1f * (rr.nextFloat() - 0.5f); sR[(size_t) i] = kick[(size_t) i] + b2 + 0.1f * (rr.nextFloat() - 0.5f); }
            auto run = [&] (std::array<float, 4> w)
            {
                FoldProcessor p; for (int b = 0; b < 4; ++b) setParam (p, ("imgW" + juce::String (b + 1)).toRawUTF8(), w[(size_t) b]);
                p.prepareToPlay (sr, B); juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm; std::vector<float> oL, oR;
                for (int s0 = 0; s0 < N; s0 += B)
                {
                    for (int i = 0; i < B; ++i) { buf.setSample (0, i, sL[(size_t) (s0 + i)]); buf.setSample (1, i, sR[(size_t) (s0 + i)]); }
                    p.processBlock (buf, mm); for (int i = 0; i < B; ++i) { oL.push_back (buf.getSample (0, i)); oR.push_back (buf.getSample (1, i)); }
                }
                // energia del lato in 4 bande (filtri semplici) rispetto all'ingresso
                auto sideBands = [&] (const std::vector<float>& l, const std::vector<float>& r, size_t off)
                {
                    std::array<double, 4> e {}; float s1 = 0, s2 = 0, s3 = 0;
                    const float k1 = 1 - std::exp (-6.283f * 150 / (float) sr), k2 = 1 - std::exp (-6.283f * 800 / (float) sr), k3 = 1 - std::exp (-6.283f * 5000 / (float) sr);
                    for (size_t i = (size_t) per; i + off < l.size(); ++i)
                    {
                        const float sd = 0.5f * (l[i + off] - r[i + off]);
                        s1 += k1 * (sd - s1); s2 += k2 * (sd - s2); s3 += k3 * (sd - s3);
                        const float v[4] = { s1, s2 - s1, s3 - s2, sd - s3 };
                        for (int q = 0; q < 4; ++q) e[(size_t) q] += v[q] * v[q];
                    }
                    return e;
                };
                const auto ei = sideBands (sL, sR, 0), eo = sideBands (oL, oR, (size_t) p.getLatencySamples());
                // il centro (mono) deve restare identico all'ingresso
                double merr = 0; const size_t lat = (size_t) p.getLatencySamples();
                for (size_t i = (size_t) per; i + lat < oL.size(); ++i) merr = std::max (merr, (double) std::abs (0.5f * (oL[i + lat] + oR[i + lat]) - 0.5f * (sL[i] + sR[i])));
                fprintf (stderr, "  imager mono part max error %.2e, pre/post %.3f\n", merr, p.phaseIO.load());
                fprintf (stderr, "  imager widths %3.0f %3.0f %3.0f %3.0f -> side change per band: %+.1f %+.1f %+.1f %+.1f dB | L/R low %.2f all %.2f\n",
                         w[0], w[1], w[2], w[3], 10 * std::log10 (eo[0] / ei[0]), 10 * std::log10 (eo[1] / ei[1]), 10 * std::log10 (eo[2] / ei[2]), 10 * std::log10 (eo[3] / ei[3]),
                         p.phaseLR.load(), p.phaseLRall.load());
            };
            run ({ 100, 100, 100, 100 }); run ({ 100, 100, 100, 101 }); run ({ 0, 100, 100, 100 }); run ({ 0, 50, 150, 200 }); run ({ 0, 0, 0, 0 });
            return 0;
        }
        if (juce::SystemStats::getEnvironmentVariable ("RPITCH", "").isNotEmpty())
        {
            // pitch del rumble: frequenza dominante del contributo del rumble (on - off)
            auto run = [&] (bool on, float st)
            {
                FoldProcessor p; setParam (p, "rumbleOn", on ? 1.0f : 0.0f); setParam (p, "rumbleType", 1); setParam (p, "rumblePitch", st); setParam (p, "rumbleTone", 600);
                p.prepareToPlay (sr, B); std::vector<float> o; juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm;
                for (int s0 = 0; s0 < N; s0 += B)
                {
                    for (int c = 0; c < 2; ++c) for (int i = 0; i < B; ++i) buf.setSample (c, i, kick[(size_t) (s0 + i)]);
                    p.processBlock (buf, mm); for (int i = 0; i < B; ++i) o.push_back (buf.getSample (0, i));
                }
                return o;
            };
            const auto off = run (false, 0);
            for (float st : { -7.0f, 0.0f, 7.0f, 12.0f })
            {
                const auto on = run (true, st);
                // spettro del contributo, 4 battute, risoluzione 1 Hz circa (DFT diretta 20..400 Hz)
                const size_t a = (size_t) per * 6, len = (size_t) per * 4;
                double best = 0; int bf = 0;
                for (int f = 20; f <= 400; ++f)
                {
                    double re = 0, im = 0;
                    for (size_t i = 0; i < len; i += 4) { const double d = on[a + i] - off[a + i], ph = 2 * M_PI * f * (double) i / sr; re += d * std::cos (ph); im += d * std::sin (ph); }
                    const double m = re * re + im * im; if (m > best) { best = m; bf = f; }
                }
                fprintf (stderr, "  rumble pitch %+5.1f st: dominant %d Hz\n", st, bf);
            }
            return 0;
        }
        if (juce::SystemStats::getEnvironmentVariable ("RESOLIVE", "").isNotEmpty())
        {
            if (juce::SystemStats::getEnvironmentVariable ("CLEANKICK", "").isNotEmpty())
            {
                // kick pulito, sinusoide che scende 160 -> 48 Hz, senza saturazione né click (poche armoniche)
                double ph2 = 0;
                for (int k = 0; k < nk; ++k)
                    for (int i = 0; i < per; ++i)
                    {
                        const double t = i / sr; ph2 += 2 * M_PI * (48 + 112 * std::exp (-t * 25)) / sr;
                        kick[(size_t) (k * per + i)] = (float) (0.9 * std::sin (ph2) * std::exp (-t * 4));
                    }
            }
            // come in Ableton: Resonance accesa con String, poi cambio materiale mentre suona
            FoldProcessor p; setParam (p, "drive", 12); setParam (p, "sub", 80); setParam (p, "resoOn", 1); setParam (p, "resoAmount", 50);
            p.prepareToPlay (sr, B); juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm; int pos = 0;
            FoldProcessor q; setParam (q, "drive", 12); setParam (q, "sub", 80); q.prepareToPlay (sr, B);
            for (int m : { 0, 1, 2, 3, 4, 5, 0 })
            {
                setParam (p, "resoMaterial", (float) m);
                double e = 0, eh = 0; float h1 = 0, h2 = 0;
                for (int b = 0; b < per / B * 6; ++b)
                {
                    for (int c = 0; c < 2; ++c) for (int i = 0; i < B; ++i) buf.setSample (c, i, kick[(size_t) ((pos + i) % N)]);
                    juce::AudioBuffer<float> ref (buf);
                    p.processBlock (buf, mm); q.processBlock (ref, mm); pos += B;
                    if (b > per / B * 2) for (int i = 0; i < B; ++i)
                    {
                        const float d = buf.getSample (0, i) - ref.getSample (0, i); e += d * d;
                        // "si sente?": energia sopra ~300 Hz (dove non la copre il corpo del kick)
                        h1 += 0.04f * (d - h1); h2 += 0.04f * ((d - h1) - h2); const float hpd = (d - h1) - h2; eh += hpd * hpd;
                    }
                }
                fprintf (stderr, "  live reso %-7s contribution %.1f dB above300 %.1f dB\n", reso::materialNames[m], 10 * std::log10 (e / (per * 4) + 1e-15), 10 * std::log10 (eh / (per * 4) + 1e-15));
            }
            return 0;
        }
        if (juce::SystemStats::getEnvironmentVariable ("RESO", "").isNotEmpty())
        {
            // livello della risonanza per materiale (contributo = uscita con Reso - uscita senza)
            auto run = [&] (int mat, bool on, float inh, float strike, float clean)
            {
                FoldProcessor p; setParam (p, "drive", 12); setParam (p, "sub", 80);
                setParam (p, "resoOn", on ? 1.0f : 0.0f); setParam (p, "resoMaterial", (float) mat); setParam (p, "resoAmount", 50);
                setParam (p, "resoInharm", inh); setParam (p, "resoStrike", strike); setParam (p, "resoClean", clean);
                p.prepareToPlay (sr, B); std::vector<float> o; juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm;
                for (int s0 = 0; s0 < N; s0 += B)
                {
                    for (int c = 0; c < 2; ++c) for (int i = 0; i < B; ++i) buf.setSample (c, i, kick[(size_t) (s0 + i)]);
                    p.processBlock (buf, mm); for (int i = 0; i < B; ++i) o.push_back (buf.getSample (0, i));
                }
                return o;
            };
            const auto off = run (0, false, 0, 50, 0);
            auto lvl = [&] (const std::vector<float>& a) { double e = 0; for (size_t i = per * 2; i < a.size(); ++i) e += (a[i] - off[i]) * (a[i] - off[i]); return 10 * std::log10 (e / (a.size() - per * 2) + 1e-15); };
            for (int m = 0; m < reso::numMaterials; ++m)
            {
                const auto a = run (m, true, 0, 50, 0);
                juce::File ("/tmp/reso_" + juce::String (m) + ".raw").replaceWithData (a.data(), a.size() * 4);
                fprintf (stderr, "  reso %-7s level %.1f dB | inharm 100: %.1f | strike 0: %.1f, 100: %.1f | clean 100: %.1f\n", reso::materialNames[m], lvl (a),
                         lvl (run (m, true, 100, 50, 0)), lvl (run (m, true, 0, 0, 0)), lvl (run (m, true, 0, 100, 0)), lvl (run (m, true, 0, 50, 100)));
            }
            return 0;
        }
        if (juce::SystemStats::getEnvironmentVariable ("PHASE", "").isNotEmpty())
        {
            struct Cfg { const char* name; float drive, sub; bool inv; };
            for (auto cfg : { Cfg { "default", 0, 0, false }, Cfg { "R inverted", 0, 0, true }, Cfg { "sub 70 drive 0", 0, 70, false }, Cfg { "sub 120 drive 0", 0, 120, false },
                              Cfg { "sub 70 drive 24", 24, 70, false }, Cfg { "sub 120 drive 24", 24, 120, false }, Cfg { "sub 200 drive 24", 24, 200, false }, Cfg { "sub off drive 24", 24, 0, false } })
            {
                FoldProcessor p; setParam (p, "drive", cfg.drive); setParam (p, "sub", cfg.sub);
                p.prepareToPlay (sr, B);
                juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm;
                for (int s0 = 0; s0 < N; s0 += B)
                {
                    for (int i = 0; i < B; ++i) { const float v = kick[(size_t) (s0 + i)]; buf.setSample (0, i, v); buf.setSample (1, i, cfg.inv ? -v : v); }
                    p.processBlock (buf, mm);
                }
                fprintf (stderr, "  phase meters %-18s: L/R %.2f, pre/post %.3f\n", cfg.name, p.phaseLR.load(), p.phaseIO.load());
            }
            return 0;
        }
        // percorso vero dell'host: il tipo cambia mentre suona, la IR si carica dal thread dei messaggi
        if (juce::SystemStats::getEnvironmentVariable ("LIVE", "").isNotEmpty())
        {
            FoldProcessor p; setParam (p, "rumbleOn", 1); setParam (p, "rumbleType", 1); p.prepareToPlay (sr, B);
            juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm; int pos = 0;
            auto play = [&] (FoldProcessor& pr, int& ps, int blocks, std::vector<float>* rec, bool dispatch)
            {
                for (int b = 0; b < blocks; ++b)
                {
                    for (int c = 0; c < 2; ++c) for (int i = 0; i < B; ++i) buf.setSample (c, i, kick[(size_t) ((ps + i) % N)]);
                    ps += B; pr.processBlock (buf, mm);
                    if (rec) for (int i = 0; i < B; ++i) rec->push_back (buf.getSample (0, i));
                    if (dispatch) juce::MessageManager::getInstance()->runDispatchLoopUntil (2);
                }
            };
            for (int t : { 0, 4, 5, 6, 3, 0 })
            {
                setParam (p, "rumbleType", (float) t);
                play (p, pos, per / B * 3, nullptr, true);            // 3 battute: il tempo di caricare
                std::vector<float> a, r; const int start = pos;
                play (p, pos, per / B * 4, &a, true);
                FoldProcessor q; setParam (q, "rumbleOn", 1); setParam (q, "rumbleType", (float) t); q.prepareToPlay (sr, B); juce::Thread::sleep (300);
                int pq = start - per * 3; play (q, pq, per / B * 3, nullptr, false); play (q, pq, per / B * 4, &r, false);
                double ed = 0, er = 0; for (size_t i = 0; i < a.size(); ++i) { ed += (a[i] - r[i]) * (a[i] - r[i]); er += r[i] * r[i]; }
                fprintf (stderr, "  live switch -> %-9s difference from a fresh instance: %.1f dB\n", rumbleir::typeNames[t], 10 * std::log10 (ed / er + 1e-12));
            }
            return 0;
        }
        auto rms = [] (const std::vector<float>& a, const std::vector<float>& b) { double e = 0; for (size_t i = 0; i < a.size(); ++i) e += (a[i] - b[i]) * (a[i] - b[i]); return 10 * std::log10 (e / a.size() + 1e-15); };
        auto off = render ([&] (FoldProcessor& p) { setParam (p, "rumbleOn", 0); }, false).first;
        if (juce::SystemStats::getEnvironmentVariable ("NORUMBLE", "").isEmpty())
        for (int sw = 0; sw < 2; ++sw)
        for (int sat = 0; sat < 2; ++sat)
        for (int t = 0; t < rumbleir::numTypes; ++t)
        {
            auto on = render ([&] (FoldProcessor& p) { setParam (p, "rumbleOn", 1); setParam (p, "rumbleSat", (float) sat); if (! sw) setParam (p, "rumbleType", (float) t); else setParam (p, "rumbleType", 1); }, sw == 1, t).first;
            fprintf (stderr, "  full %s %s %-10s rumble rms %.1f dB\n", sw ? "switched" : "at-load ", rumbleir::satNames[sat], rumbleir::typeNames[t], rms (on, off));
        }
        // click del Re-pitch nel processore completo
        for (int pos = 0; pos < 2; ++pos)
        for (float st : { -12.0f, -7.0f, -3.0f, 3.0f, 5.0f, 7.0f, 12.0f })
        {
            auto [y, L] = render ([&] (FoldProcessor& p) { setParam (p, "pitchOn", 1); setParam (p, "pitchMode", 0); setParam (p, "pitchPos", (float) pos); setParam (p, "pitchSemi", st); }, false);
            auto [x, L0] = render ([&] (FoldProcessor& p) { setParam (p, "pitchOn", 1); setParam (p, "pitchMode", 0); setParam (p, "pitchPos", (float) pos); setParam (p, "pitchSemi", 0); }, false);
            const int W = (int) (0.002 * sr); const size_t nb = x.size() / (size_t) W + 1; std::vector<float> bx (nb, 0.0f);
            for (size_t i = 2; i < x.size(); ++i) bx[i / (size_t) W] = std::max (bx[i / (size_t) W], std::abs (x[i] - 2 * x[i - 1] + x[i - 2]));
            const double rate2 = std::max (1.0, std::exp2 (st / 6.0));
            int clicks = 0; double worst = 0; std::vector<int> at;
            for (size_t i = 2; i < y.size(); ++i)
            {
                const size_t b = i / (size_t) W; float lm = 0;
                for (size_t q = b > 8 ? b - 8 : 0; q <= std::min (nb - 1, b + 8); ++q) lm = std::max (lm, bx[q]);
                const double c = std::abs (y[i] - 2 * y[i - 1] + y[i - 2]) / (lm * rate2 + 2e-4);
                worst = std::max (worst, c);
                if (c > 3.0 && (at.empty() || (int) i - at.back() > per / 4)) { at.push_back ((int) i); ++clicks; }
            }
            // buchi di volume (cancellazione di fase) rispetto al suono senza pitch: RMS su 2 ms
            int dips = 0; double worstDip = 0;
            for (int k = 2; k < nk; ++k)
            {
                double kd = 0;
                for (int s0 = k * per; s0 + W < k * per + (int) (0.2 * sr); s0 += W)
                {
                    double ey = 0, ex = 0; for (int q = 0; q < W; ++q) { ey += y[(size_t) (s0 + q)] * y[(size_t) (s0 + q)]; ex += x[(size_t) (s0 + q)] * x[(size_t) (s0 + q)]; }
                    if (ex > 1e-6 * W) kd = std::min (kd, 10 * std::log10 ((ey + 1e-12) / ex));
                }
                worstDip = std::min (worstDip, kd); if (kd < -6) ++dips;
            }
            fprintf (stderr, "  full re-pitch %s %+3.0f st: worst %.1f, clicks %d, dips<-6dB %d/%d (worst %.1f dB)", pos ? "post" : "pre ", st, worst, clicks, dips, nk - 2, worstDip);
            for (size_t q = 0; q < std::min<size_t> (at.size(), 6); ++q) fprintf (stderr, " [k%d %.0fms]", at[q] / per, (at[q] % per) * 1000.0 / sr);
            fprintf (stderr, "\n");
            juce::File ("/tmp/fp_" + juce::String (pos) + "_" + juce::String ((int) st) + ".raw").replaceWithData (y.data(), y.size() * 4);
            juce::File ("/tmp/fp_" + juce::String (pos) + "_x.raw").replaceWithData (x.data(), x.size() * 4);
            if (pos == 0 && st == 5.0f) { juce::File ("/tmp/fp_y.raw").replaceWithData (y.data(), y.size() * 4); juce::File ("/tmp/fp_x.raw").replaceWithData (x.data(), x.size() * 4); }
        }
        return 0;
    }
    if (juce::SystemStats::getEnvironmentVariable ("GAIN", "").isNotEmpty())
    {
        // regressione del "+40": Drive 0 con modulazioni di Drive (Tail, LFO) non deve alzare il volume
        for (int drv : { 0, 3 })
        {
            FoldProcessor p; setParam (p, "drive", (float) drv); setParam (p, "tail", 100); setParam (p, "lfoOn", 1); setParam (p, "lfoDepth", 100);
            setParam (p, "envOn", 1); setParam (p, "envDepth", 100); setParam (p, "curveOn", 1); setParam (p, "curveDepth", 100);
            const double sr = 48000; const int B = 256; p.prepareToPlay (sr, B);
            juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm; float peak = 0; double ph = 0;
            for (int s0 = 0; s0 < (int) (sr * 4); s0 += B)
            {
                for (int i = 0; i < B; ++i)
                {
                    const int k = (s0 + i) % (int) (sr * 0.4); const double t = k / sr; if (k == 0) ph = 0;
                    ph += 2 * M_PI * (45 + 150 * std::exp (-t * 30)) / sr;
                    const float v = (float) (0.9 * std::sin (ph) * std::exp (-t * 3)); buf.setSample (0, i, v); buf.setSample (1, i, v);
                }
                p.processBlock (buf, mm); peak = std::max (peak, buf.getMagnitude (0, 0, B));
            }
            fprintf (stderr, "  gain test drive %d dB + all drive modulation: peak %+.1f dBFS\n", drv, juce::Decibels::gainToDecibels (peak));
        }
        return 0;
    }
    if (juce::SystemStats::getEnvironmentVariable ("MIGRATE", "").isNotEmpty())
    {
        // stato di un progetto vecchio (4.5): Warehouse, duck 1/4, pulse 1/16, bounce 55
        FoldProcessor p;
        juce::ValueTree vt (p.apvts.state.getType());
        auto add = [&] (const char* id, float v) { juce::ValueTree c ("PARAM"); c.setProperty ("id", id, nullptr); c.setProperty ("value", v, nullptr); vt.appendChild (c, nullptr); };
        add ("rumbleOn", 1); add ("rumbleType", 2); add ("rumbleSync", 2); add ("rumblePulse", 2); add ("rumbleBounce", 55); add ("drive", 12);
        juce::MemoryBlock mb; if (auto xml = vt.createXml()) juce::AudioProcessor::copyXmlToBinary (*xml, mb);
        p.setStateInformation (mb.getData(), (int) mb.getSize());
        fprintf (stderr, "  migrate: rumbleType -> %s, curve %s, drawLen %s\n", p.apvts.getParameter ("rumbleType")->getCurrentValueAsText().toRawUTF8(),
                 curve::toString (p.getRumbleCurve()).toRawUTF8(), p.apvts.getParameter ("rumbleDrawLen")->getCurrentValueAsText().toRawUTF8());
        // stato nuovo: non deve cambiare
        juce::MemoryBlock nb; p.getStateInformation (nb);
        FoldProcessor q; q.setStateInformation (nb.getData(), (int) nb.getSize());
        fprintf (stderr, "  migrate: reload new state -> %s\n", q.apvts.getParameter ("rumbleType")->getCurrentValueAsText().toRawUTF8());
        return 0;
    }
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
            if (variant == 3 && semis == -3.0f && glide == 80.0f)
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
