// Genera i preset della bank INFEED (.fkpreset) e li verifica: carica ogni file come farebbe il plugin,
// renderizza un kick finto e controlla livelli, NaN e polarità del sub (mai fuori fase).
// Uso: HOME=/tmp/fkhome ./FoldPresets   -> scrive in ~/Music/INFEED/FORGE KICK/Presets/INFEED
#include "../Source/PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <functional>

using M = fold::Model;
static void setP (FoldProcessor& p, const char* id, float v) { auto* par = p.apvts.getParameter (id); jassert (par != nullptr); par->setValueNotifyingHost (par->convertTo0to1 (v)); }

struct Def { const char* name; std::vector<std::pair<const char*, float>> v; int curveShape = 0; std::vector<curve::Node> rumbleCurve = {}; };

static const double sr = 44100; static const int N = 44100 * 2, B = 512;

static std::vector<float> makeKick()
{
    std::vector<float> kick (N); double ph = 0;
    for (int i = 0; i < N; i++)
    {
        const int k = i % 22050; const double t = k / sr;   // 120 BPM
        const double f = 45 + 150 * std::exp (-t * 30); ph += 2 * M_PI * f / sr;
        kick[(size_t) i] = (float) (0.9 * std::sin (ph) * std::exp (-t * 4.0));
    }
    return kick;
}

struct Res { double peak = 0, rms = 0, subCorr = 0; bool bad = false; int lat = 0; std::vector<float> out; };

static Res render (FoldProcessor& p, const std::vector<float>& kick)
{
    p.prepareToPlay (sr, B); juce::Thread::sleep (500);
    juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer m; Res r; r.out.resize ((size_t) N);
    for (int s = 0; s < N; s += B)
    {
        const int n = std::min (B, N - s); buf.setSize (2, n, false, false, true);
        for (int c = 0; c < 2; c++) for (int i = 0; i < n; i++) buf.setSample (c, i, kick[(size_t) (s + i)]);
        p.processBlock (buf, m);
        for (int i = 0; i < n; i++)
            for (int c = 0; c < 2; c++)
            {
                const float y = buf.getSample (c, i); if (! std::isfinite (y)) r.bad = true;
                r.peak = std::max (r.peak, (double) std::abs (y));
                if (c == 0) { r.out[(size_t) (s + i)] = y; r.rms += y * y; }
            }
    }
    r.rms = std::sqrt (r.rms / N); r.lat = p.getLatencySamples();
    // polarità: correlazione sotto i ~100 Hz tra ingresso e uscita (allineata alla latenza)
    auto lp = [] (std::vector<float> x) { for (int pass = 0; pass < 4; ++pass) { float z = 0; for (auto& s : x) { z += 0.0142f * (s - z); s = z; } } return x; };
    auto a = lp (kick), b = lp (r.out);
    double ab = 0, aa = 0, bb = 0;
    for (int i = r.lat + 2000; i < N; i++) { const double x = a[(size_t) (i - r.lat)], y = b[(size_t) i]; ab += x * y; aa += x * x; bb += y * y; }
    r.subCorr = ab / std::sqrt (aa * bb + 1e-30);
    return r;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto kick = makeKick();
    const std::vector<curve::Node> offbeatPump { { 0.0f, -1.0f, 0.5f }, { 0.5f, 1.0f, 0.0f }, { 0.55f, 0.3f, 0.4f }, { 1.0f, 1.0f, 0.0f } };
    const std::vector<curve::Node> slowSwell  { { 0.0f, -1.0f, 0.7f }, { 1.0f, 1.0f, 0.0f } };

    // valori non elencati = default del plugin (stadio B spento, effetti spenti, sub mono)
    const std::vector<Def> defs {
        { "Forge Hammer",      { {"shape",M::MetalLock},{"drive",18},{"charA",.55f},{"stageB",1},{"shapeB",M::HardClip},{"driveB",6},{"charB",.3f},
                                 {"transient",35},{"sub",80},{"tone",11000} } },
        { "Bunker Pump",       { {"shape",M::Diode},{"drive",15},{"charA",.5f},{"sub",75},{"tone",9500},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Hall},{"rumbleLevel",-7},{"rumbleSize",.8f},{"rumbleDrive",16},
                                 {"rumbleTone",220},{"rumbleDuck",100},{"rumbleChar",60},{"rumbleDrawLen",0} }, 0, offbeatPump },
        { "Acid Steel F#m",    { {"shape",M::Laser},{"drive",13},{"charA",.45f},{"sub",70},{"tone",14000},
                                 {"resoOn",1},{"resoKey",6},{"resoOct",1},{"resoChord",3},{"resoMaterial",1},{"resoAmount",45},
                                 {"resoDecay",520},{"resoDamp",35},{"resoStrike",70} } },
        { "Tunnel Drop",       { {"shape",M::Fuzz},{"drive",14},{"charA",.4f},{"sub",80},{"tone",8000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Drop},{"rumbleLevel",-8},{"rumbleSize",.75f},{"rumbleDrive",18},
                                 {"rumbleTone",200},{"rumbleDuck",90} } },
        { "Glitch Grinder",    { {"shape",M::Crush},{"drive",12},{"charA",.4f},{"stageB",1},{"shapeB",M::Fuzz},{"driveB",4},{"charB",.3f},{"sub",80},{"tone",10000},
                                 {"lfoOn",1},{"lfoDest",mod::CharA},{"lfoDepth",60},{"lfoShape",mod::SampleHold},{"lfoSync",5},{"lfoRetrig",1} } },
        { "Gated Concrete",    { {"shape",M::Rectify},{"drive",10},{"charA",.6f},{"stageB",1},{"shapeB",M::HardClip},{"driveB",5},{"charB",.2f},
                                 {"sub",70},{"tone",9000},{"gate",-50},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Gated},{"rumbleLevel",-9},{"rumbleSize",.6f},{"rumbleDrive",20},{"rumbleTone",280} } },
        { "Reverse Cathedral", { {"shape",M::SineFold},{"drive",12},{"charA",.5f},{"sub",80},{"tone",12000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Reverse},{"rumbleLevel",-9},{"rumbleSize",.9f},{"rumbleDrive",12},
                                 {"rumbleTone",300},{"rumbleDuck",80},{"rumbleDrawLen",2} }, 0, slowSwell },
        { "Pitch Dive",        { {"shape",M::Laser},{"drive",14},{"charA",.5f},{"transient",25},{"sub",70},{"tone",12000},
                                 {"pitchOn",1},{"pitchMode",0},{"pitchPos",0},{"pitchSemi",0},{"pitchGlide",0},
                                 {"envOn",1},{"envDest",mod::Pitch},{"envDepth",40},{"envAtt",0.5f},{"envHold",5},{"envDec",90},{"envSus",0} } },
        { "Wide Dirty Tail",   { {"shape",M::Diode},{"drive",10},{"charA",.4f},{"stageB",1},{"shapeB",M::SoftClip},{"driveB",8},{"charB",.5f},
                                 {"tail",60},{"sub",90},{"tone",13000},{"curveOn",1},{"curveLen",400},{"curveDepth",70},
                                 {"imgW1",0},{"imgW2",100},{"imgW3",170},{"imgW4",200} }, 1 },
        { "Broken Speaker",    { {"shape",M::TriFold},{"drive",16},{"charA",.6f},{"bias",.25f},{"stageB",1},{"shapeB",M::Rectify},{"driveB",4},{"charB",.4f},
                                 {"focusType",3},{"focusFreq",900},{"focusGain",8},{"sub",80},{"tone",6500},{"gate",-55},
                                 {"envOn",1},{"envDest",mod::DriveA},{"envDepth",-50},{"envAtt",1},{"envHold",10},{"envDec",200},{"envSus",20} } },
    };

    auto dir = FoldProcessor::userPresetDir().getChildFile ("INFEED");
    dir.createDirectory();
    const double target = 0.85;   // circa -1.4 dBFS di picco
    bool allOk = true;
    for (auto& d : defs)
    {
        auto configure = [&] (FoldProcessor& p, float outDb)
        {
            p.setCurrentProgram (0);   // Init: tutto ai default
            for (auto& [id, v] : d.v) setP (p, id, v);
            setP (p, "out", outDb);
            p.setCurve (d.curveShape > 0 ? curve::shape (d.curveShape) : curve::flat());
            p.setRumbleCurve (d.rumbleCurve.empty() ? FoldProcessor::defaultRumbleCurve() : d.rumbleCurve);
        };
        // 1) livello: misura con Output 0 dB e porta il picco a target
        float outDb = 0;
        { FoldProcessor p; configure (p, 0); auto r = render (p, kick); outDb = (float) juce::jlimit (-24.0, 12.0, 20.0 * std::log10 (target / std::max (1e-6, r.peak))); }
        outDb = std::round (outDb * 10.0f) / 10.0f;
        // 2) scrivi il file nello stesso formato di saveUserPreset
        FoldProcessor p; configure (p, outDb);
        auto state = p.apvts.copyState();
        state.setProperty ("stateVersion", 2, nullptr);
        state.setProperty ("curve", curve::toString (p.getCurve()), nullptr);
        state.setProperty ("rumbleCurve", curve::toString (p.getRumbleCurve()), nullptr);
        state.setProperty ("irPath", "", nullptr);
        state.setProperty ("presetName", d.name, nullptr);
        auto f = dir.getChildFile (juce::String (d.name) + ".fkpreset");
        state.createXml()->writeTo (f);
    }
    // 3) ricarica dai file come fa il plugin e verifica
    FoldProcessor probe; probe.rescanUserPresets();
    for (int i = probe.numFactoryPresets(); i < probe.getNumPrograms(); ++i)
    {
        if (probe.getProgramBank (i) != "INFEED") continue;
        FoldProcessor p; p.rescanUserPresets(); p.setCurrentProgram (i);
        auto r = render (p, kick);
        const bool ok = ! r.bad && r.peak < 1.0 && r.subCorr > 0.5;
        allOk &= ok;
        printf ("%-20s out=%+5.1f dB  peak=%.3f  rms=%.3f  subCorr=%+.2f  %s\n", p.getProgramName (i).toRawUTF8(),
                p.apvts.getRawParameterValue ("out")->load(), r.peak, r.rms, r.subCorr, ok ? "ok" : "CHECK");
        juce::File w ("/tmp/fkpresets/" + p.getProgramName (i) + ".wav"); w.getParentDirectory().createDirectory(); w.deleteFile();
        juce::WavAudioFormat wf; auto os = w.createOutputStream();
        std::unique_ptr<juce::AudioFormatWriter> wr (wf.createWriterFor (os.release(), sr, 1, 24, {}, 0));
        juce::AudioBuffer<float> ob (1, N); ob.copyFrom (0, 0, r.out.data(), N); wr->writeFromAudioSampleBuffer (ob, 0, N);
    }
    return allOk ? 0 : 1;
}
