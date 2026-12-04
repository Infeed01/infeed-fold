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
