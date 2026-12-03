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
    printf ("{\"init\":%s,\"tick\":%s,\"tick2\":%s}\n", initJson.toRawUTF8(), tick.toRawUTF8(), t2.toRawUTF8());
    return 0;
}
