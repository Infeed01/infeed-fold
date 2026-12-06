// Genera i preset INFEED divisi per categoria (una bank per tipo di sample che entra nel plugin:
// Full Kick, High Punch, Low Punch, Tail, Rumble) e li verifica: carica ogni file come farebbe il plugin,
// lo fa suonare sul sample giusto per la categoria e controlla livelli, NaN e polarità del sub (mai fuori fase).
// Uso: HOME=/tmp/fkhome ./FoldPresets   -> scrive in ~/Music/INFEED/FORGE KICK/Presets/<categoria>
#include "../Source/PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <functional>

using M = fold::Model;
static void setP (FoldProcessor& p, const char* id, float v) { auto* par = p.apvts.getParameter (id); jassert (par != nullptr); par->setValueNotifyingHost (par->convertTo0to1 (v)); }

struct Def { const char* name; std::vector<std::pair<const char*, float>> v; int curveShape = 0; std::vector<curve::Node> rumbleCurve = {}; const char* bank = "Full Kick"; };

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

// sample di prova per categoria (120 BPM, un colpo ogni quarto)
static std::vector<float> makeInput (const juce::String& bank)
{
    if (bank == "Full Kick") return makeKick();
    std::vector<float> x (N); juce::Random rnd (11); double ph = 0; float lp1 = 0, lp2 = 0, hpz = 0;
    for (int i = 0; i < N; i++)
    {
        const int k = i % 22050; const double t = k / sr; float v = 0;
        if (bank == "High Punch")         // click / top: rumore + tono a 1-3 kHz, 40 ms, niente basse
        {
            ph += 2 * M_PI * (1200 + 1800 * std::exp (-t * 60)) / sr;
            const float raw = (float) ((0.6 * std::sin (ph) + 0.5 * (rnd.nextFloat() * 2 - 1)) * std::exp (-t * 70));
            hpz += 0.03f * (raw - hpz); v = 0.9f * (raw - hpz);
        }
        else if (bank == "Low Punch")     // corpo del colpo: 220 -> 90 Hz, corto
        {
            ph += 2 * M_PI * (90 + 130 * std::exp (-t * 35)) / sr;
            v = (float) (0.9 * std::sin (ph) * std::exp (-t * 18));
        }
        else if (bank == "Tail")          // coda lunga e tonale: 60 -> 48 Hz
        {
            ph += 2 * M_PI * (48 + 12 * std::exp (-t * 8)) / sr;
            v = (float) (0.9 * std::sin (ph) * (1 - std::exp (-t * 300)) * std::exp (-t * 2.5));
        }
        else                              // Rumble: rumore scuro + 45 Hz, sale dopo il colpo e si spegne prima del successivo
        {
            ph += 2 * M_PI * 45 / sr;
            const float n = rnd.nextFloat() * 2 - 1; lp1 += 0.02f * (n - lp1); lp2 += 0.02f * (lp1 - lp2);
            const double shp = std::sin (M_PI * std::min (1.0, t / 0.5));
            v = (float) ((0.35 * std::sin (ph) + 6.0 * lp2) * shp * shp);
        }
        x[(size_t) i] = v;
    }
    return x;
}

struct Res { double peak = 0, rms = 0, subCorr = 0; bool bad = false; int lat = 0; std::vector<float> out; };

static Res render (FoldProcessor& p, const std::vector<float>& kick)   // "kick" = il sample di prova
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

        // ---------- High Punch: il click / la parte alta del colpo (niente sub da tenere)
        { "Razor Click",       { {"shape",M::HardClip},{"drive",14},{"charA",.4f},{"transient",45},{"focusType",1},{"focusFreq",400},{"focusGain",2},{"tone",15000} }, 0, {}, "High Punch" },
        { "Metal Snap",        { {"shape",M::Metal},{"drive",12},{"charA",.5f},{"transient",30},{"tone",13000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",2},{"resoChord",2},{"resoMaterial",1},{"resoAmount",40},{"resoDecay",180},{"resoDamp",30},{"resoStrike",80} }, 0, {}, "High Punch" },
        { "Crushed Top",       { {"shape",M::Crush},{"drive",10},{"charA",.55f},{"stageB",1},{"shapeB",M::Fuzz},{"driveB",6},{"charB",.4f},{"tone",11000},{"gate",-50} }, 0, {}, "High Punch" },
        { "Wide Spark",        { {"shape",M::Laser},{"drive",16},{"charA",.6f},{"transient",25},{"tone",16000},{"imgW3",180},{"imgW4",220} }, 0, {}, "High Punch" },

        // ---------- Low Punch: il corpo del colpo (80-250 Hz). Sub Keep a 110 Hz: la fondamentale resta pulita e in fase col sub
        { "Body Slam",         { {"shape",M::SoftClip},{"drive",14},{"charA",.5f},{"stageB",1},{"shapeB",M::Diode},{"driveB",6},{"charB",.4f},
                                 {"focusFreq",150},{"focusGain",5},{"sub",110},{"tone",7000} }, 0, {}, "Low Punch" },
        { "Warm Knock",        { {"shape",M::SineFold},{"drive",9},{"charA",.3f},{"transient",20},{"sub",110},{"tone",6000} }, 0, {}, "Low Punch" },
        { "Tight Thump",       { {"shape",M::Diode},{"drive",16},{"charA",.6f},{"transient",35},{"tail",-50},{"gate",-45},{"sub",110},{"tone",8000} }, 0, {}, "Low Punch" },
        { "Punch Bloom",       { {"shape",M::Laser},{"drive",10},{"charA",.4f},{"sub",110},{"tone",9000},
                                 {"envOn",1},{"envDest",mod::DriveA},{"envDepth",35},{"envAtt",0.5f},{"envHold",8},{"envDec",120},{"envSus",0},
                                 {"envDest2",mod::Tone + 1},{"envDepth2",30} }, 0, {}, "Low Punch" },

        // ---------- Tail: la coda lunga del kick
        { "Tail Grind",        { {"shape",M::Diode},{"drive",18},{"charA",.5f},{"tail",60},{"sub",70},{"tone",8000} }, 0, {}, "Tail" },
        { "Saw Tail",          { {"shape",M::Fuzz},{"drive",14},{"charA",.45f},{"tail",40},{"sub",70},{"tone",7000},
                                 {"lfoOn",1},{"lfoDest",mod::CharA},{"lfoDepth",40},{"lfoShape",mod::SawDown},{"lfoSync",5},{"lfoRetrig",1} }, 0, {}, "Tail" },
        { "Hum Tail",          { {"shape",M::MetalLock},{"drive",14},{"charA",.5f},{"tail",30},{"sub",70},{"tone",9000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",1},{"resoChord",1},{"resoAmount",30},{"resoDecay",900},{"resoDamp",50} }, 0, {}, "Tail" },
        { "Swelling Tail",     { {"shape",M::SineFold},{"drive",8},{"charA",.4f},{"stageB",1},{"shapeB",M::SoftClip},{"driveB",6},{"charB",.5f},{"sub",70},{"tone",9000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",1},{"resoChord",3},{"resoAmount",10},{"resoDecay",700},
                                 {"envOn",1},{"envDest",mod::DriveA},{"envDepth",-40},{"envAtt",0.5f},{"envHold",0},{"envDec",450},{"envSus",0},
                                 {"envDest2",mod::ResoAmount + 1},{"envDepth2",-40} }, 0, {}, "Tail" },

        // ---------- Rumble: un sample di rumble già fatto
        { "Rumble Grit",       { {"shape",M::Diode},{"drive",14},{"charA",.5f},{"sub",60},{"tone",3500} }, 0, {}, "Rumble" },
        { "Rumble Chew",       { {"shape",M::Crush},{"drive",10},{"charA",.5f},{"focusType",3},{"focusFreq",220},{"focusGain",6},{"sub",55},{"tone",4000} }, 0, {}, "Rumble" },
        { "Rumble Gate 16",    { {"shape",M::Fuzz},{"drive",12},{"charA",.4f},{"sub",60},{"tone",4500},
                                 {"lfoOn",1},{"lfoDest",mod::Mix},{"lfoDepth",-45},{"lfoShape",mod::Square},{"lfoSync",5},
                                 {"lfoDest2",mod::DriveA + 1},{"lfoDepth2",25} }, 0, {}, "Rumble" },
        { "Rumble Wobble",     { {"shape",M::Laser},{"drive",12},{"charA",.4f},{"sub",60},{"tone",3000},
                                 {"lfoOn",1},{"lfoDest",mod::Tone},{"lfoDepth",35},{"lfoShape",mod::Sine},{"lfoSync",4},
                                 {"lfoDest2",mod::DriveA + 1},{"lfoDepth2",20} }, 0, {}, "Rumble" },
    };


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
        const auto input = makeInput (d.bank);
        auto dir = FoldProcessor::userPresetDir().getChildFile (d.bank); dir.createDirectory();
        float outDb = 0;
        { FoldProcessor p; configure (p, 0); auto r = render (p, input); outDb = (float) juce::jlimit (-24.0, 12.0, 20.0 * std::log10 (target / std::max (1e-6, r.peak))); }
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
        const auto bank = probe.getProgramBank (i);
        if (! (bank == "Full Kick" || bank == "High Punch" || bank == "Low Punch" || bank == "Tail" || bank == "Rumble")) continue;
        FoldProcessor p; p.rescanUserPresets(); p.setCurrentProgram (i);
        auto r = render (p, makeInput (bank));
        // polarità del sub: conta solo dove il sample ha basse (non nel click della High Punch)
        const bool ok = ! r.bad && r.peak < 1.0 && (bank == "High Punch" || r.subCorr > 0.5);
        allOk &= ok;
        printf ("%-10s %-20s out=%+5.1f dB  peak=%.3f  rms=%.3f  subCorr=%+.2f  %s\n", bank.toRawUTF8(), p.getProgramName (i).toRawUTF8(),
                p.apvts.getRawParameterValue ("out")->load(), r.peak, r.rms, r.subCorr, ok ? "ok" : "CHECK");
        juce::File w ("/tmp/fkpresets/" + bank + "/" + p.getProgramName (i) + ".wav"); w.getParentDirectory().createDirectory(); w.deleteFile();
        juce::WavAudioFormat wf; auto os = w.createOutputStream();
        std::unique_ptr<juce::AudioFormatWriter> wr (wf.createWriterFor (os.release(), sr, 1, 24, {}, 0));
        juce::AudioBuffer<float> ob (1, N); ob.copyFrom (0, 0, r.out.data(), N); wr->writeFromAudioSampleBuffer (ob, 0, N);
    }
    return allOk ? 0 : 1;
}
