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
        juce::Array<juce::var> pr;
        for (int i = 0; i < proc.getNumPrograms(); ++i) pr.add (proc.getProgramName (i));
        o->setProperty ("presets", pr);
        o->setProperty ("program", lastProgram = proc.getCurrentProgram());
        o->setProperty ("curve", curveVar (proc.getCurve()));
        lastCurveVersion = proc.curveVersion.load();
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
        o->setProperty ("m", juce::var (m));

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

        if (proc.getCurrentProgram() != lastProgram) o->setProperty ("pr", lastProgram = proc.getCurrentProgram());
        if (proc.curveVersion.load() != lastCurveVersion)
        {
            lastCurveVersion = proc.curveVersion.load();
            o->setProperty ("cv", curveVar (proc.getCurve()));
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
        else if (t == "begin" && r != nullptr) r->beginChangeGesture();
        else if (t == "end" && r != nullptr) r->endChangeGesture();
        else if (t == "program")
        {
            proc.setCurrentProgram ((int) msg.getProperty ("i", 0));
            proc.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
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
                proc.setCurve (nodes);
                lastCurveVersion = proc.curveVersion.load();   // niente eco verso l'interfaccia
            }
        }
    }

private:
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
    int lastProgram = -1, lastCurveVersion = -1, lastScopeWrite = -1;
    juce::String lastIr;
};
