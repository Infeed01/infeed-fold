#include "../Source/PluginProcessor.h"
#include <cstdio>
#include <functional>

// Prova del Layer Lock: un layer "mid punch" sfasato rispetto al sub (passa-alto, polarità, ritardo).
// Misura il low end (sotto 250 Hz) di sub + layer prima e dopo LEARN.
static void setP (FoldProcessor& p, const char* id, float v) { auto* r = p.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); }

static std::vector<float> biquadChain (std::vector<float> x, double sr, double f, bool hp, int stages)
{
    for (int s = 0; s < stages; ++s)
    {
        auto c = hp ? juce::IIRCoefficients::makeHighPass (sr, f, 0.7071) : juce::IIRCoefficients::makeLowPass (sr, f, 0.7071);
        juce::IIRFilter fl; fl.setCoefficients (c); fl.processSamples (x.data(), (int) x.size());
    }
    return x;
}

static double lowEnergy (const std::vector<float>& x, double sr, size_t from)
{
    auto y = biquadChain (x, sr, 250.0, false, 2);
    double e = 0; for (size_t i = from; i < y.size(); ++i) e += (double) y[i] * y[i];
    return e;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    int fails = 0;
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const int B = 512, per = (int) (sr * 0.4), nk = 30, N = per * nk;
        // sub: kick sinusoidale (scende da 160 a 48 Hz)
        std::vector<float> sub ((size_t) N), body ((size_t) N), click ((size_t) N);
        juce::Random rnd (5);
        for (int k = 0; k < nk; ++k)
        {
            double ph = 0;
            for (int i = 0; i < per; ++i)
            {
                const double t = i / sr; ph += 2 * M_PI * (48 + 112 * std::exp (-t * 28)) / sr;
                sub[(size_t) (k * per + i)] = (float) (0.8 * std::sin (ph) * std::exp (-t * 3.0));
                body[(size_t) (k * per + i)] = (float) (0.9 * std::sin (ph + 0.3) * std::exp (-t * 8.0));
                click[(size_t) (k * per + i)] = i < (int) (0.003 * sr) ? 0.5f * (rnd.nextFloat() * 2 - 1) * (1.0f - (float) i / (float) (0.003 * sr)) : 0.0f;
            }
        }
        // layer mid: corpo passato da un passa-alto a 90 Hz (sfasa le basse), invertito, ritardato 1.3 ms, + click
        auto lay = biquadChain (body, sr, 90.0, true, 1);
        const int dl = (int) std::lround (0.0013 * sr);
        std::vector<float> layer ((size_t) N, 0.0f);
        for (int i = dl; i < N; ++i) layer[(size_t) i] = -lay[(size_t) (i - dl)] + click[(size_t) i];

        auto run = [&] (std::function<void (FoldProcessor&)> cfg, bool learn, float* outInv = nullptr, float* outRot = nullptr, float* outDel = nullptr)
        {
            FoldProcessor p; p.enableAllBuses(); cfg (p); p.prepareToPlay (sr, B);
            juce::AudioBuffer<float> buf (4, B); juce::MidiBuffer mm;
            std::vector<float> o ((size_t) N);
            auto pass = [&] (bool keep)
            {
                for (int s = 0; s < N; s += B)
                {
                    const int n = std::min (B, N - s); buf.setSize (4, n, false, false, true);
                    for (int i = 0; i < n; ++i)
                    {
                        buf.setSample (0, i, layer[(size_t) (s + i)]); buf.setSample (1, i, layer[(size_t) (s + i)]);
                        buf.setSample (2, i, sub[(size_t) (s + i)]); buf.setSample (3, i, sub[(size_t) (s + i)]);
                    }
                    p.processBlock (buf, mm);
                    if (keep) for (int i = 0; i < n; ++i) o[(size_t) (s + i)] = buf.getSample (0, i);
                }
            };
            if (learn)
            {
                p.requestLearn(); pass (false);
                printf ("   learn state=%d progress=%.2f\n", p.lock.learnState.load(), p.lock.learnProgress.load());
                p.applyLearn();
                if (outInv) *outInv = p.apvts.getRawParameterValue ("lockInv")->load();
                if (outRot) *outRot = p.apvts.getRawParameterValue ("lockRot")->load();
                if (outDel) *outDel = p.apvts.getRawParameterValue ("lockDelay")->load();
            }
            pass (true);
            const int L = p.getLatencySamples();
            std::vector<float> c ((size_t) N, 0.0f);            // uscita compensata (come fa l'host)
            for (int i = 0; i + L < N; ++i) c[(size_t) i] = o[(size_t) (i + L)];
            printf ("   latency %d (%.1f ms)  meter now %+.2f dB best %+.2f dB rho %+.2f\n", L, 1000.0 * L / sr,
                    p.lock.nowDb.load(), p.lock.bestDb.load(), p.lock.corrNow.load());
            return c;
        };

        printf ("sr %.0f\n", sr);
        const size_t from = (size_t) (sr * 0.5);
        const double eSub = lowEnergy (sub, sr, from);
        std::vector<float> sum ((size_t) N);
        for (int i = 0; i < N; ++i) sum[(size_t) i] = sub[(size_t) i] + layer[(size_t) i];
        const double eRaw = lowEnergy (sum, sr, from);
        printf ("  sub alone low end: 0 dB, sub + layer as is: %+.2f dB\n", 10 * std::log10 (eRaw / eSub));

        // 0) Lock spento: riferimento
        {
            auto c = run ([] (FoldProcessor&) {}, false);
            double err = 0; size_t at = 0; for (int i = (int) (0.1 * sr); i < N - 4000; ++i) { const double e = std::abs (c[(size_t) i] - layer[(size_t) i]); if (e > err) { err = e; at = (size_t) i; } }
            printf ("  lock off max err %.2e at %zu\n", err, at);
        }
        // 1) Lock acceso a zero: identico all'ingresso (ritardato)
        {
            auto c = run ([] (FoldProcessor& p) { setP (p, "lockOn", 1); }, false);
            double err = 0; for (int i = (int) (0.1 * sr); i < N - 4000; ++i) err = std::max (err, (double) std::abs (c[(size_t) i] - layer[(size_t) i]));
            printf ("  neutral max err %.2e %s\n", err, err < 1e-4 ? "ok" : "FAIL");
            if (err >= 1e-4) ++fails;
        }
        // 2) LEARN
        float inv = 0, rot = 0, del = 0;
        auto c = run ([] (FoldProcessor& p) { setP (p, "lockOn", 1); }, true, &inv, &rot, &del);
        for (int i = 0; i < N; ++i) sum[(size_t) i] = sub[(size_t) i] + c[(size_t) i];
        const double eL = lowEnergy (sum, sr, from);
        printf ("  learn -> polarity %s, rotate %+.1f deg, delay %+.2f ms\n", inv > 0.5f ? "INV" : "norm", rot, del);
        printf ("  sub + layer locked: %+.2f dB  (gain vs as-is %+.2f dB) %s\n", 10 * std::log10 (eL / eSub), 10 * std::log10 (eL / eRaw),
                eL > eRaw * 1.5 && eL > eSub ? "ok" : "FAIL");
        if (! (eL > eRaw * 1.5 && eL > eSub)) ++fails;
        // 3) LEARN senza ritardo (solo fase)
        c = run ([] (FoldProcessor& p) { setP (p, "lockOn", 1); setP (p, "lockLearnTime", 0); }, true, &inv, &rot, &del);
        for (int i = 0; i < N; ++i) sum[(size_t) i] = sub[(size_t) i] + c[(size_t) i];
        const double eP = lowEnergy (sum, sr, from);
        printf ("  phase-only learn -> %s %+.1f deg %+.2f ms: %+.2f dB\n", inv > 0.5f ? "INV" : "norm", rot, del, 10 * std::log10 (eP / eSub));
        // 4) senza sidechain: niente misure, il plugin suona lo stesso
        {
            FoldProcessor p; setP (p, "lockOn", 1); setP (p, "lockRot", 45); p.prepareToPlay (sr, B);
            juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer mm; bool bad = false;
            for (int s = 0; s + B <= N; s += B)
            {
                for (int i = 0; i < B; ++i) { buf.setSample (0, i, layer[(size_t) (s + i)]); buf.setSample (1, i, layer[(size_t) (s + i)]); }
                p.processBlock (buf, mm);
                for (int i = 0; i < B; ++i) if (! std::isfinite (buf.getSample (0, i))) bad = true;
            }
            printf ("  no sidechain: meter %.0f (99 = none) %s\n", p.lock.nowDb.load(), bad ? "NaN FAIL" : "ok");
            if (bad) ++fails;
        }
    }
    // ---- latenza fissa con il sidechain collegato, Learn che sopravvive a un riavvio della DAW
    {
        const double sr = 48000; const int B = 512, N = (int) (sr * 8);
        std::vector<float> sub ((size_t) N), lay ((size_t) N);
        const int per = (int) (sr * 0.4);
        for (int k = 0; k * per < N; ++k)
        {
            double ph = 0;
            for (int i = 0; i < per && k * per + i < N; ++i)
            {
                const double t = i / sr; ph += 2 * M_PI * (48 + 112 * std::exp (-t * 28)) / sr;
                sub[(size_t) (k * per + i)] = (float) (0.8 * std::sin (ph) * std::exp (-t * 3.0));
                lay[(size_t) (k * per + i)] = (float) (-0.7 * std::sin (ph + 0.9) * std::exp (-t * 8.0));
            }
        }
        FoldProcessor p; p.enableAllBuses(); p.prepareToPlay (sr, B);
        juce::AudioBuffer<float> buf (4, B); juce::MidiBuffer mm;
        std::vector<float> outOff;
        int s0 = 0;
        auto pass = [&] (int samples, std::vector<float>* keep)
        {
            for (int s = 0; s < samples; s += B)
            {
                for (int i = 0; i < B; ++i)
                {
                    const size_t k = (size_t) ((s0 + s + i) % N);
                    buf.setSample (0, i, lay[k]); buf.setSample (1, i, lay[k]); buf.setSample (2, i, sub[k]); buf.setSample (3, i, sub[k]);
                }
                p.processBlock (buf, mm);
                if (keep) for (int i = 0; i < B; ++i) keep->push_back (buf.getSample (0, i));
            }
            s0 += samples;
        };
        pass (B * 8, &outOff);
        const int latOff = p.getLatencySamples();
        // spento: identico allo stesso plugin senza sidechain, solo ritardato della latenza del Layer Lock
        std::vector<float> ref;
        {
            FoldProcessor q; q.prepareToPlay (sr, B);
            juce::AudioBuffer<float> b2 (2, B);
            for (int s = 0; s < B * 8; s += B)
            {
                for (int i = 0; i < B; ++i) { b2.setSample (0, i, lay[(size_t) (s + i)]); b2.setSample (1, i, lay[(size_t) (s + i)]); }
                q.processBlock (b2, mm);
                for (int i = 0; i < B; ++i) ref.push_back (b2.getSample (0, i));
            }
            const int dl = latOff - q.getLatencySamples();
            ref.insert (ref.begin(), (size_t) dl, 0.0f);
        }
        double err = 0;
        for (int i = latOff; i < (int) outOff.size(); ++i) err = std::max (err, (double) std::abs (outOff[(size_t) i] - ref[(size_t) i]));
        setP (p, "lockOn", 1); pass (B * 4, nullptr);
        const int latOn = p.getLatencySamples();
        const bool latOk = latOff == latOn && latOn > 100;
        printf ("  sidechain collegato: latenza spento %d, acceso %d %s; spento = solo ritardo (err %.1e) %s\n",
                latOff, latOn, latOk ? "ok" : "FAIL", err, err < 1e-6 ? "ok" : "FAIL");
        if (! latOk || err >= 1e-6) ++fails;
        // Learn, poi la DAW riavvia il plugin a meta' ascolto: il Learn deve arrivare in fondo lo stesso
        p.requestLearn(); pass (B * 40, nullptr);
        const int stMid = p.lock.learnState.load();
        p.prepareToPlay (sr, B);
        for (int k = 0; k < 60 && p.lock.learnState.load() != 2; ++k) pass (B * 10, nullptr);
        const bool learnOk = stMid == 1 && p.lock.learnState.load() == 2;
        printf ("  Learn interrotto da un riavvio: stato a meta' %d, alla fine %d %s\n", stMid, p.lock.learnState.load(), learnOk ? "ok" : "FAIL");
        if (! learnOk) ++fails;
        // Learn a brano gia' avviato: risultato subito (stesso blocco), uguale a quello ascoltato
        p.applyLearn();
        const float rot1 = p.apvts.getRawParameterValue ("lockRot")->load(), del1 = p.apvts.getRawParameterValue ("lockDelay")->load();
        const float inv1 = p.apvts.getRawParameterValue ("lockInv")->load();
        pass ((int) (sr * 2), nullptr);
        p.lock.learnState.store (0);
        p.requestLearn(); pass (B, nullptr);
        const bool inst = p.lock.learnState.load() == 2;
        p.applyLearn();
        const float rot2 = p.apvts.getRawParameterValue ("lockRot")->load(), del2 = p.apvts.getRawParameterValue ("lockDelay")->load();
        const float inv2 = p.apvts.getRawParameterValue ("lockInv")->load();
        const bool same = inv1 == inv2 && std::abs (rot1 - rot2) < 8.0f && std::abs (del1 - del2) < 0.4f;
        printf ("  Learn a brano avviato: immediato %s; ascolto %s%+.1f deg %+.2f ms, immediato %s%+.1f deg %+.2f ms %s\n", inst ? "ok" : "FAIL",
                inv1 > 0.5f ? "INV " : "", rot1, del1, inv2 > 0.5f ? "INV " : "", rot2, del2, same ? "ok" : "FAIL");
        if (! inst || ! same) ++fails;
    }
    printf (fails ? "FAILED %d\n" : "ALL OK\n", fails);
    return fails ? 1 : 0;
}
