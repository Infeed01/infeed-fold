#pragma once
#include "PluginProcessor.h"
#include <functional>

// Ponte tra il processore e l'interfaccia web: costruisce i messaggi "init" e "tick"
// e applica i messaggi che arrivano dall'interfaccia. Non dipende dal WebView,
// così si può provare anche nei test da console.
class UiBridge
{
public:
    explicit UiBridge (FoldProcessor& p) : proc (p)
    {
        for (auto* prm : proc.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm))
                params.push_back (r);
        lastSent.assign (params.size(), -1.0f);
    }
    // finestra chiusa a metà di un gesto: chiude il gesto, altrimenti l'automazione dell'host resta "toccata"
    ~UiBridge()
    {
        for (juce::HashMap<juce::String, float>::Iterator it (gestureStart); it.next();)
            if (auto* r = proc.apvts.getParameter (it.getKey())) r->endChangeGesture();
    }

    juce::HashMap<juce::String, float> gestureStart;   // valore all'inizio di ogni gesto (per Cmd+Z)

    juce::var makeInit()
    {
        auto* o = new juce::DynamicObject();
        juce::Array<juce::var> list;
        for (size_t i = 0; i < params.size(); ++i)
        {
            auto& r = *params[i];
            auto* p = new juce::DynamicObject();
            const auto& rg = r.getNormalisableRange();
            p->setProperty ("id", r.getParameterID());
            p->setProperty ("name", r.getName (64));
            p->setProperty ("min", rg.start);
            p->setProperty ("max", rg.end);
            p->setProperty ("def", r.getDefaultValue());
            p->setProperty ("n", r.getValue());
            p->setProperty ("v", r.convertFrom0to1 (r.getValue()));
            p->setProperty ("text", r.getCurrentValueAsText());
            if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (&r))
            {
                p->setProperty ("type", "choice");
                juce::Array<juce::var> ch;
                for (auto& s : c->choices) ch.add (s);
                p->setProperty ("choices", ch);
            }
            else if (dynamic_cast<juce::AudioParameterBool*> (&r) != nullptr) p->setProperty ("type", "bool");
            else p->setProperty ("type", "float");
            list.add (juce::var (p));
            lastSent[i] = r.getValue();
        }
        o->setProperty ("params", list);
        o->setProperty ("presets", presetList());
        o->setProperty ("banks", bankOfPresets());
        o->setProperty ("bankList", bankList());
        o->setProperty ("nFactory", proc.numFactoryPresets());
        lastPresetVersion = proc.presetListVersion.load();
        o->setProperty ("page", proc.uiPage.load());
        o->setProperty ("program", lastProgram = proc.getCurrentProgram());
        o->setProperty ("curve", curveVar (proc.getCurve()));
        lastCurveVersion = proc.curveVersion.load();
        o->setProperty ("rcurve", curveVar (proc.getRumbleCurve()));
        lastRcVersion = proc.rumbleCurveVersion.load();
        o->setProperty ("ir", lastIr = proc.getUserIRName());
        o->setProperty ("version", JucePlugin_VersionString);
        return juce::var (o);
    }

    juce::var makeTick()
    {
        auto* o = new juce::DynamicObject();
        auto* changed = new juce::DynamicObject();
        bool any = false;
        for (size_t i = 0; i < params.size(); ++i)
        {
            auto& r = *params[i];
            const float n = r.getValue();
            if (std::abs (n - lastSent[i]) > 1.0e-6f)
            {
                lastSent[i] = n;
                juce::Array<juce::var> a { n, r.convertFrom0to1 (n), r.getCurrentValueAsText() };
                changed->setProperty (r.getParameterID(), a);
                any = true;
            }
        }
        if (any) o->setProperty ("p", juce::var (changed)); else delete changed;

        auto* m = new juce::DynamicObject();
        m->setProperty ("i", round3 (proc.peakIn.load()));
        m->setProperty ("o", round3 (proc.peakOut.load()));
        m->setProperty ("g", round3 (proc.gateOpen.load()));
        m->setProperty ("h", proc.hitCount.load());
        m->setProperty ("s", round3 (proc.sinceHit.load()));
        m->setProperty ("lp", round3 (proc.lfoPhaseView.load()));
        m->setProperty ("b", round3 (proc.bpmView.load()));
        m->setProperty ("ag", round3 (proc.autoGainDb.load()));
        m->setProperty ("r", round3 (proc.rumblePeak.load()));
        m->setProperty ("rc", round3 (proc.rumbleCorr.load()));
        m->setProperty ("plr", round3 (proc.phaseLR.load()));
        m->setProperty ("pla", round3 (proc.phaseLRall.load()));
        m->setProperty ("pio", round3 (proc.phaseIO.load()));
        m->setProperty ("cpu", round3 ((float) proc.loadMeter.getLoadAsProportion()));
        o->setProperty ("m", juce::var (m));

        // Layer Lock: misure sul low end rispetto al sub in sidechain
        {
            auto& L = proc.lock;
            auto* k = new juce::DynamicObject();
            k->setProperty ("sc", proc.scConnected.load());
            k->setProperty ("now", round3 (L.nowDb.load()));
            k->setProperty ("best", round3 (L.bestDb.load()));
            k->setProperty ("rho", round3 (L.corrNow.load()));
            k->setProperty ("rel", round3 (L.layerRelDb.load()));
            k->setProperty ("st", L.learnState.load());
            k->setProperty ("pr", round3 (L.learnProgress.load()));
            k->setProperty ("lat", proc.getLatencySamples());
            if (proc.uiPage.load() == 5)
            {
                juce::Array<juce::var> pj, ev;
                const int n = L.viewN.load();
                for (int j = 0; j < n; ++j) { pj.add (round3 (L.viewProj[(size_t) j].load())); ev.add (round3 (L.viewEnv[(size_t) j].load())); }
                k->setProperty ("pj", pj); k->setProperty ("ev", ev);
                k->setProperty ("step", round3 ((float) L.lagStepMs()));
            }
            o->setProperty ("lk", juce::var (k));
        }

        // forma d'onda in ingresso dall'ultimo colpo (per lo schermo CRT)
        const int w = proc.scopeWrite.load (std::memory_order_acquire);
        const int h = proc.scopeHitPos.load();
        const int maxN = (int) (0.32 * proc.scopeRate);
        if (proc.sinceHit.load() < 0.6f && w - h >= 0 && w - h < FoldProcessor::scopeSize - 16 && w != lastScopeWrite)
        {
            lastScopeWrite = w;
            const int n = juce::jmin (w - h, maxN);
            juce::Array<juce::var> sc; sc.ensureStorageAllocated (n);
            for (int k = 0; k < n; ++k)
                sc.add (juce::roundToInt (proc.scopeRing[(size_t) ((h + k) & (FoldProcessor::scopeSize - 1))].load (std::memory_order_relaxed) * 1000.0f));
            o->setProperty ("sc", sc);
            o->setProperty ("sr", proc.scopeRate);
        }

        if (proc.presetListVersion.load() != lastPresetVersion)
        {
            lastPresetVersion = proc.presetListVersion.load();
            o->setProperty ("presets", presetList());
            o->setProperty ("banks", bankOfPresets());
            o->setProperty ("bankList", bankList());
            o->setProperty ("nFactory", proc.numFactoryPresets());
            o->setProperty ("pr", lastProgram = proc.getCurrentProgram());
        }
        if (proc.getCurrentProgram() != lastProgram) o->setProperty ("pr", lastProgram = proc.getCurrentProgram());
        if (proc.curveVersion.load() != lastCurveVersion)
        {
            lastCurveVersion = proc.curveVersion.load();
            o->setProperty ("cv", curveVar (proc.getCurve()));
        }
        if (proc.rumbleCurveVersion.load() != lastRcVersion)
        {
            lastRcVersion = proc.rumbleCurveVersion.load();
            o->setProperty ("rcv", curveVar (proc.getRumbleCurve()));
        }
        // inviluppi reali di kick e rumble dall'ultimo colpo (picchi ogni 5 ms)
        {
            const int ec = proc.envCount.load();
            if (ec != lastEnvCount)
            {
                lastEnvCount = ec;
                juce::Array<juce::var> k, r;
                for (int j = 0; j < ec; ++j)
                {
                    k.add (juce::roundToInt (proc.kickEnv[(size_t) j].load() * 1000.0f));
                    r.add (juce::roundToInt (proc.rumEnv[(size_t) j].load() * 1000.0f));
                }
                o->setProperty ("ek", k); o->setProperty ("er", r);
            }
        }
        const auto ir = proc.getUserIRName();
        if (ir != lastIr) o->setProperty ("ir", lastIr = ir);
        return juce::var (o);
    }

    // messaggi dall'interfaccia: set / begin / end / program / curve
    void handle (const juce::var& msg)
    {
        const auto t = msg.getProperty ("t", "").toString();
        auto* r = proc.apvts.getParameter (msg.getProperty ("id", "").toString());
        if (t == "set" && r != nullptr)
        {
            const float n = juce::jlimit (0.0f, 1.0f, (float) (double) msg.getProperty ("n", 0.0));
            r->setValueNotifyingHost (n);
        }
        else if (t == "begin" && r != nullptr)
        {
            if (! gestureStart.contains (r->getParameterID())) gestureStart.set (r->getParameterID(), r->getValue());
            r->beginChangeGesture();
        }
        else if (t == "end" && r != nullptr)
        {
            r->endChangeGesture();
            const auto id = r->getParameterID();
            if (gestureStart.contains (id))
            {
                recordParam (*r, gestureStart[id]);
                gestureStart.remove (id);
            }
        }
        else if (t == "undo") applyHistory (true);
        else if (t == "redo") applyHistory (false);
        else if (t == "nudge" && r != nullptr) nudge (*r, (int) msg.getProperty ("d", 1), (bool) msg.getProperty ("fine", false));
        else if (t == "program")
        {
            proc.reloadProgram ((int) msg.getProperty ("i", 0));   // anche lo stesso preset: lo ricarica
            proc.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
        }
        else if (t == "page") proc.uiPage = juce::jlimit (0, 5, (int) msg.getProperty ("i", 0));
        else if (t == "learn") proc.requestLearn();
        else if (t == "savePreset") proc.saveUserPreset (msg.getProperty ("name", "").toString(), msg.getProperty ("bank", "").toString());
        else if (t == "rescan") proc.rescanUserPresets();
        else if (t == "deletePreset") proc.deleteUserPreset ((int) msg.getProperty ("i", -1));
        else if (t == "setText" && r != nullptr)
        {
            const float before = r->getValue();
            r->beginChangeGesture(); setFromText (*r, msg.getProperty ("text", "").toString()); r->endChangeGesture();
            recordParam (*r, before);
        }
        else if (t == "rcurve")
        {
            auto nodes = parseNodes (msg);
            if (nodes.size() >= 2)
            {
                recordCurve (UndoHistory::RumbleCurve, proc.getRumbleCurve(), nodes);
                proc.setRumbleCurve (nodes); lastRcVersion = proc.rumbleCurveVersion.load();
            }
        }
        else if (t == "curve")
        {
            std::vector<curve::Node> nodes;
            if (auto* arr = msg.getProperty ("nodes", juce::var()).getArray())
                for (auto& e : *arr)
                    if (auto* a = e.getArray(); a != nullptr && a->size() >= 3)
                        nodes.push_back ({ juce::jlimit (0.0f, 1.0f, (float) (double) (*a)[0]),
                                           juce::jlimit (-1.0f, 1.0f, (float) (double) (*a)[1]),
                                           juce::jlimit (-1.0f, 1.0f, (float) (double) (*a)[2]) });
            if (nodes.size() >= 2)
            {
                std::sort (nodes.begin(), nodes.end(), [] (const curve::Node& a, const curve::Node& b) { return a.x < b.x; });
                nodes.front().x = 0.0f; nodes.back().x = 1.0f;
                recordCurve (UndoHistory::Curve, proc.getCurve(), nodes);
                proc.setCurve (nodes);
                lastCurveVersion = proc.curveVersion.load();   // niente eco verso l'interfaccia
            }
        }
    }

    // ---------- Cmd+Z ----------
    void recordParam (juce::RangedAudioParameter& r, float before)
    {
        const float after = r.getValue();
        if (std::abs (after - before) < 1.0e-6f) return;
        auto& h = proc.history;
        if (auto* e = h.mergeable (UndoHistory::Param, r.getParameterID(), 0.0)) { e->after = after; e->time = UndoHistory::now(); return; }
        UndoHistory::Edit e; e.kind = UndoHistory::Param; e.id = r.getParameterID(); e.before = before; e.after = after;
        h.push (std::move (e));
    }
    void recordCurve (UndoHistory::Kind k, std::vector<curve::Node> before, const std::vector<curve::Node>& after)
    {
        auto& h = proc.history;
        const juce::String id = k == UndoHistory::Curve ? "curve" : "rcurve";
        if (auto* e = h.mergeable (k, id)) { e->cAfter = after; e->time = UndoHistory::now(); return; }
        UndoHistory::Edit e; e.kind = k; e.id = id; e.cBefore = std::move (before); e.cAfter = after;
        h.push (std::move (e));
    }
    void applyHistory (bool isUndo)
    {
        auto& h = proc.history;
        auto& from = isUndo ? h.undo : h.redo;
        auto& to = isUndo ? h.redo : h.undo;
        if (from.empty()) return;
        auto e = from.back(); from.pop_back();
        if (e.kind == UndoHistory::Param)
        {
            if (auto* r = proc.apvts.getParameter (e.id))
            {
                r->beginChangeGesture(); r->setValueNotifyingHost (isUndo ? e.before : e.after); r->endChangeGesture();
            }
        }
        // le curve tornano anche all'interfaccia (la versione cambia e il tick la rimanda)
        else if (e.kind == UndoHistory::Curve) proc.setCurve (isUndo ? e.cBefore : e.cAfter);
        else proc.setRumbleCurve (isUndo ? e.cBefore : e.cAfter);
        e.time = 0; to.push_back (std::move (e));
    }

    // ---------- frecce della tastiera: un passo alla volta (Shift = passo fine) ----------
    void nudge (juce::RangedAudioParameter& r, int dir, bool fine)
    {
        dir = dir >= 0 ? 1 : -1;
        const float before = r.getValue();
        float n = before;
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (&r))
        {
            const int N = c->choices.size(), i = juce::jlimit (0, N - 1, c->getIndex() + dir);
            n = N > 1 ? (float) i / (float) (N - 1) : 0.0f;
        }
        else if (dynamic_cast<juce::AudioParameterBool*> (&r) != nullptr) n = dir > 0 ? 1.0f : 0.0f;
        else
        {
            const auto& rg = r.getNormalisableRange();
            const float v = rg.convertFrom0to1 (before), span = rg.end - rg.start;
            const auto label = r.getLabel().trim();
            float nv;
            if (label == "dB")      nv = v + (float) dir * (fine ? 0.1f : 1.0f);                    // 1 dB
            else if (label == "Hz") nv = v * std::exp2 ((float) dir * (fine ? 0.1f : 1.0f) / 12.0f); // 1 semitono
            else if (label == "ms") nv = v + (float) dir * (span > 400.0f ? (fine ? 1.0f : 10.0f) : (fine ? 0.1f : 1.0f));
            else if (label == "st" || label == "%") nv = v + (float) dir * (fine ? 0.1f : 1.0f);
            else nv = v + (float) dir * span * (fine ? 0.001f : 0.01f);                               // 1% della corsa
            nv = juce::jlimit (rg.start, rg.end, nv);
            n = rg.convertTo0to1 (nv);
            // se lo scatto della griglia riporta allo stesso valore, prova a muoversi di un passo minimo
            if (std::abs (n - before) < 1.0e-6f) n = juce::jlimit (0.0f, 1.0f, before + (float) dir * 0.001f);
        }
        r.beginChangeGesture(); r.setValueNotifyingHost (n); r.endChangeGesture();
        // più pressioni consecutive sullo stesso knob = un solo passo di Cmd+Z
        auto& h = proc.history;
        if (auto* e = h.mergeable (UndoHistory::Param, r.getParameterID())) { e->after = r.getValue(); e->time = UndoHistory::now(); }
        else recordParam (r, before);
    }

    // valore scritto a mano sotto un knob: cerca la posizione del knob che mostra quel numero,
    // così funziona con qualsiasi unità (dB, Hz, kHz, %, ms) senza conoscerla
    static void setFromText (juce::RangedAudioParameter& r, const juce::String& typed)
    {
        const auto t = typed.trim().toLowerCase();
        if (t.isEmpty()) return;
        auto num = [] (const juce::String& s, double& out) -> bool
        {
            const auto x = s.trim().toLowerCase();
            const auto digits = x.retainCharacters ("0123456789.,-+");
            if (! digits.containsAnyOf ("0123456789")) return false;
            out = digits.replaceCharacter (',', '.').getDoubleValue();
            if (x.contains ("k")) out *= 1000.0;
            return true;
        };
        auto at = [&] (float n, double fallback) { double v; return num (r.getText (n, 64), v) ? v : fallback; };
        const double lo = at (0.0f, -1.0e30), hi = at (1.0f, 1.0e30);
        double target;
        if (! num (t, target))
        {
            // "off", "-inf"...: vai all'estremo che mostra lo stesso testo
            const auto t0 = r.getText (0.0f, 64).toLowerCase(), t1 = r.getText (1.0f, 64).toLowerCase();
            const float n = t1.contains (t) ? 1.0f : (t0.contains (t) ? 0.0f : -1.0f);
            if (n >= 0.0f) { r.beginChangeGesture(); r.setValueNotifyingHost (n); r.endChangeGesture(); }
            return;
        }
        const bool up = hi >= lo;
        float a = 0.0f, b = 1.0f;
        for (int k = 0; k < 40; ++k)
        {
            const float m = 0.5f * (a + b);
            const double v = at (m, m < 0.5f ? (up ? -1.0e30 : 1.0e30) : (up ? 1.0e30 : -1.0e30));
            if ((v < target) == up) a = m; else b = m;
        }
        float n = 0.5f * (a + b);
        // il testo è arrotondato: se il numero mostrato è proporzionale al valore vero (dB, Hz, ms, %),
        // calcola direttamente il valore esatto e controlla che il testo risultante torni
        if (auto* f = dynamic_cast<juce::AudioParameterFloat*> (&r))
        {
            // il numero mostrato di solito è il valore vero (dB, Hz, ms) oppure x100 (percentuali)
            const auto& rg = f->getNormalisableRange();
            for (double k : { 1.0, 100.0, 0.001, 1000.0, 0.01 })
            {
                const double real = target / k;
                if (real < rg.start - 1.0e-6 || real > rg.end + 1.0e-6) continue;
                const float ne = f->convertTo0to1 ((float) real);
                double back;
                if (num (r.getText (ne, 64), back) && std::abs (back - target) <= juce::jmax (0.005 * std::abs (target), 0.051))
                { n = ne; break; }
            }
            n = f->convertTo0to1 (f->convertFrom0to1 (n));   // aggancia allo step del parametro
        }
        r.beginChangeGesture(); r.setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, n)); r.endChangeGesture();
    }

private:
    static std::vector<curve::Node> parseNodes (const juce::var& msg)
    {
        std::vector<curve::Node> nodes;
        if (auto* arr = msg.getProperty ("nodes", juce::var()).getArray())
            for (auto& e : *arr)
                if (auto* a = e.getArray(); a != nullptr && a->size() >= 3)
                    nodes.push_back ({ juce::jlimit (0.0f, 1.0f, (float) (double) (*a)[0]),
                                       juce::jlimit (-1.0f, 1.0f, (float) (double) (*a)[1]),
                                       juce::jlimit (-1.0f, 1.0f, (float) (double) (*a)[2]) });
        if (nodes.size() >= 2)
        {
            std::sort (nodes.begin(), nodes.end(), [] (const curve::Node& a, const curve::Node& b) { return a.x < b.x; });
            nodes.front().x = 0.0f; nodes.back().x = 1.0f;
        }
        return nodes;
    }
    juce::var bankOfPresets()
    {
        juce::Array<juce::var> b;
        for (int i = 0; i < proc.getNumPrograms(); ++i) b.add (proc.getProgramBank (i));
        return b;
    }
    juce::var bankList()
    {
        juce::Array<juce::var> b { "Factory" };
        for (auto& s : proc.getUserBanks()) b.add (s);
        return b;
    }
    juce::var presetList()
    {
        juce::Array<juce::var> pr;
        for (int i = 0; i < proc.getNumPrograms(); ++i) pr.add (proc.getProgramName (i));
        return pr;
    }
    static double round3 (float v) { return std::round ((double) v * 1000.0) / 1000.0; }
    static juce::var curveVar (const std::vector<curve::Node>& n)
    {
        juce::Array<juce::var> a;
        for (auto& p : n) a.add (juce::Array<juce::var> { round3 (p.x), round3 (p.y), round3 (p.t) });
        return a;
    }

    FoldProcessor& proc;
    std::vector<juce::RangedAudioParameter*> params;
    std::vector<float> lastSent;
    int lastProgram = -1, lastCurveVersion = -1, lastScopeWrite = -1, lastPresetVersion = -1, lastRcVersion = -1, lastEnvCount = -1;
    juce::String lastIr;
};
