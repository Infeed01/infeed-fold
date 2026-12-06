// Modulazioni nuove (Rumble / Resonance, 3 target per Envelope e LFO): niente NaN, niente salti di livello, niente click
#include "../Source/PluginProcessor.h"
#include <cstdio>
#include <functional>
static void setP (FoldProcessor& p, const char* id, float v) { auto* par = p.apvts.getParameter (id); par->setValueNotifyingHost (par->convertTo0to1 (v)); }

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 44100; const int B = 512, N = B * 344;
    std::vector<float> kick (N); double ph = 0;
    for (int i = 0; i < N; i++) { const int k = i % 22050; const double t = k / sr; ph += 2 * M_PI * (45 + 150 * std::exp (-t * 30)) / sr;
                                  kick[(size_t) i] = (float) (0.9 * std::sin (ph) * std::exp (-t * 4.0)); }
    auto run = [&] (std::function<void (FoldProcessor&)> cfg, double& peak, double& click, bool& bad)
    {
        FoldProcessor p; setP (p, "sub", 70);
        setP (p, "rumbleOn", 1); setP (p, "rumbleType", 1); setP (p, "resoOn", 1); cfg (p);
        p.prepareToPlay (sr, B);
        juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer m; peak = 0; click = 0; bad = false; float y1 = 0, y2 = 0;
        for (int s = 0; s < N; s += B)
        {
            for (int c = 0; c < 2; c++) for (int i = 0; i < B; i++) buf.setSample (c, i, kick[(size_t) (s + i)]);
            p.processBlock (buf, m);
            for (int i = 0; i < B; i++)
            {
                const float y = buf.getSample (0, i); if (! std::isfinite (y)) bad = true;
                peak = std::max (peak, (double) std::abs (y));
                if (s > 4 * B && (s + i) % 22050 > 300) click = std::max (click, (double) std::abs (y - 2 * y1 + y2));   // seconda differenza: i click la fanno esplodere
                y2 = y1; y1 = y;
            }
        }
    };
    double p0, c0; bool b0;
    if (getenv ("DIAG"))
    {
        for (int v = 0; v < 4; ++v)
        { run ([v] (FoldProcessor& p) { if (v & 1) setP (p, "rumbleOn", 0); if (v & 2) setP (p, "resoOn", 0); }, p0, c0, b0);
          printf ("rumbleOff=%d resoOff=%d peak %.3f click %.4f bad %d\n", v & 1, (v >> 1) & 1, p0, c0, (int) b0); }
        return 0;
    }
    if (getenv ("STATIC"))
    {
        const std::pair<const char*, float> st[] = { {"resoAmount",100},{"resoAmount",0},{"resoInharm",100},{"rumbleLevel",2},{"resoStrike",0},{"resoStrike",100} };
        for (auto [id, v] : st) { run ([id, v] (FoldProcessor& p) { setP (p, id, v); }, p0, c0, b0); printf ("static %s=%g peak %.3f click %.4f\n", id, v, p0, c0); }
        return 0;
    }
    run ([] (FoldProcessor&) {}, p0, c0, b0);
    printf ("%-14s %-9s peak %.3f  click %.4f\n", "reference", "", p0, c0);
    bool ok = ! b0;
    for (int d = mod::RumbleLevel; d < mod::NumDest; ++d)
        for (int shape : { 0, 4, 5 })          // Sine, Square, S&H
            for (float depth : { 100.0f, -100.0f })
            {
                double pk, ck; bool bad;
                run ([&] (FoldProcessor& p) {
                    setP (p, "lfoOn", 1); setP (p, "lfoShape", (float) shape); setP (p, "lfoSync", 5);
                    setP (p, "lfoDest", 0); setP (p, "lfoDepth", 0);          // slot 1 a zero: solo lo slot 3
                    setP (p, "lfoDest3", (float) d + 1); setP (p, "lfoDepth3", depth);
                    setP (p, "envOn", 1); setP (p, "envDest2", (float) d + 1); setP (p, "envDepth2", -depth); setP (p, "envDepth", 0); }, pk, ck, bad);
                const bool good = ! bad && pk < 8.0 && ck < c0 * 3.0 + 0.01;
                ok &= good;
                printf ("%-14s %-6s %+4.0f peak %.3f  click %.4f %s\n", mod::destNames[d], mod::lfoShapeNames[shape], depth, pk, ck, good ? "ok" : "CHECK");
            }
    return ok ? 0 : 1;
}
