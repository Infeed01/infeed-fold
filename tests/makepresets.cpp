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
    if (bank == "Rumble Generator") return makeInput ("Low Punch");   // il generatore parte da un low punch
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

struct Res { double peak = 0, rms = 0, subCorr = 0, punchCorr = 0, tailRatio = 0; bool bad = false; int lat = 0; std::vector<float> out; };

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
    // solo sul colpo (primi 80 ms di ogni battito): qui il rumble deve stare giù e il punch resta in fase
    ab = aa = bb = 0; double head = 0, rest = 0;
    for (int h = 22050; h < N; h += 22050)
        for (int k = 0; k < 22050 && h + r.lat + k < N; ++k)
        {
            const int i = h + r.lat + k; const double y = r.out[(size_t) i];
            if (k < 3528) { const double x = a[(size_t) (i - r.lat)], yb = b[(size_t) i]; ab += x * yb; aa += x * x; bb += yb * yb; head += y * y; }
            else rest += y * y;
        }
    r.punchCorr = ab / std::sqrt (aa * bb + 1e-30);
    r.tailRatio = 10.0 * std::log10 ((rest / (22050 - 3528)) / (head / 3528 + 1e-30) + 1e-30);
    return r;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto kick = makeKick();
    const std::vector<curve::Node> offbeatPump { { 0.0f, -1.0f, 0.5f }, { 0.5f, 1.0f, 0.0f }, { 0.55f, 0.3f, 0.4f }, { 1.0f, 1.0f, 0.0f } };
    const std::vector<curve::Node> lateSwell  { { 0.0f, -1.0f, 0.0f }, { 0.15f, -1.0f, 0.5f }, { 0.6f, 1.0f, 0.0f }, { 1.0f, 0.6f, 0.0f } };
    const std::vector<curve::Node> offbeatGate { { 0.0f, -1.0f, 0.0f }, { 0.3f, -1.0f, 0.0f }, { 0.36f, 1.0f, 0.0f }, { 0.7f, 1.0f, 0.0f }, { 0.78f, -1.0f, 0.0f }, { 1.0f, -1.0f, 0.0f } };
    const std::vector<curve::Node> suckUp     { { 0.0f, -1.0f, 0.0f }, { 0.2f, -1.0f, 0.6f }, { 0.88f, 1.0f, 0.0f }, { 0.96f, -1.0f, 0.0f }, { 1.0f, -1.0f, 0.0f } };
    const char* RG = "Rumble Generator";
    const std::vector<curve::Node> slowSwell  { { 0.0f, -1.0f, 0.7f }, { 1.0f, 1.0f, 0.0f } };

    // valori non elencati = default del plugin (stadio B spento, effetti spenti, sub mono)
    // slot 2 e 3 di Env/LFO: il valore salvato è destinazione + 1 (0 = Off)
    const std::vector<Def> defs {
        // ---------- Full Kick: kick completo
        { "Iron Hammer",       { {"shape",M::MetalLock},{"drive",18},{"charA",.55f},{"stageB",1},{"shapeB",M::HardClip},{"driveB",6},{"charB",.3f},
                                 {"transient",35},{"sub",80},{"tone",11000} } },
        { "Acid Cathedral",    { {"shape",M::Laser},{"drive",13},{"charA",.45f},{"sub",70},{"tone",14000},
                                 {"resoOn",1},{"resoKey",6},{"resoOct",1},{"resoChord",3},{"resoMaterial",1},{"resoAmount",40},
                                 {"resoDecay",520},{"resoDamp",35},{"resoStrike",70},
                                 {"lfoOn",1},{"lfoDest",mod::ResoDamp},{"lfoDepth",50},{"lfoShape",mod::SampleHold},{"lfoSync",5},
                                 {"lfoDest2",mod::CharA + 1},{"lfoDepth2",30} } },
        { "Glitch Grinder",    { {"shape",M::Crush},{"drive",12},{"charA",.4f},{"stageB",1},{"shapeB",M::Fuzz},{"driveB",4},{"charB",.3f},{"sub",80},{"tone",10000},
                                 {"lfoOn",1},{"lfoDest",mod::CharA},{"lfoDepth",60},{"lfoShape",mod::SampleHold},{"lfoSync",5},{"lfoRetrig",1},
                                 {"lfoDest2",mod::Tone + 1},{"lfoDepth2",-40},
                                 {"lfoDest3",mod::CharB + 1},{"lfoDepth3",30} } },
        { "Pitch Dive",        { {"shape",M::Laser},{"drive",14},{"charA",.5f},{"transient",25},{"sub",70},{"tone",12000},
                                 {"pitchOn",1},{"pitchMode",0},{"pitchPos",0},{"pitchSemi",0},{"pitchGlide",0},
                                 {"envOn",1},{"envDest",mod::Pitch},{"envDepth",40},{"envAtt",0.5f},{"envHold",5},{"envDec",90},{"envSus",0},
                                 {"envDest2",mod::DriveA + 1},{"envDepth2",35} } },
        { "Broken Speaker",    { {"shape",M::TriFold},{"drive",16},{"charA",.6f},{"bias",.25f},{"stageB",1},{"shapeB",M::Rectify},{"driveB",4},{"charB",.4f},
                                 {"focusType",3},{"focusFreq",900},{"focusGain",8},{"sub",80},{"tone",6500},{"gate",-55} } },

        { "Steel Bloom",       { {"shape",M::Metal},{"drive",12},{"charA",.45f},{"stageB",1},{"shapeB",M::SoftClip},{"driveB",6},{"charB",.4f},
                                 {"sub",80},{"tone",11000},
                                 {"lfoOn",1},{"lfoDest",mod::DriveA},{"lfoDepth",35},{"lfoShape",mod::Triangle},{"lfoSync",3},{"lfoRetrig",1},
                                 {"lfoDest2",mod::CharB + 1},{"lfoDepth2",40} } },

        // ---------- High Punch: il click / la parte alta del colpo
        { "Razor Click",       { {"shape",M::HardClip},{"drive",14},{"charA",.4f},{"transient",45},{"focusType",1},{"focusFreq",400},{"focusGain",2},{"tone",15000} }, 0, {}, "High Punch" },
        { "Metal Snap",        { {"shape",M::Metal},{"drive",12},{"charA",.5f},{"transient",30},{"tone",13000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",2},{"resoChord",2},{"resoMaterial",1},{"resoAmount",35},{"resoDecay",180},{"resoDamp",30},{"resoStrike",80},
                                 {"envOn",1},{"envDest",mod::ResoAmount},{"envDepth",50},{"envAtt",0.5f},{"envHold",0},{"envDec",60},{"envSus",0},
                                 {"envDest2",mod::ResoDamp + 1},{"envDepth2",-40} }, 0, {}, "High Punch" },
        { "Crushed Top",       { {"shape",M::Crush},{"drive",10},{"charA",.55f},{"stageB",1},{"shapeB",M::Fuzz},{"driveB",6},{"charB",.4f},{"tone",11000},{"gate",-50} }, 0, {}, "High Punch" },
        { "Wide Spark",        { {"shape",M::Laser},{"drive",16},{"charA",.6f},{"transient",25},{"tone",16000},{"imgW3",180},{"imgW4",220} }, 0, {}, "High Punch" },
        { "Stutter Tick",      { {"shape",M::HardClip},{"drive",12},{"charA",.45f},{"transient",20},{"tone",14000},
                                 {"lfoOn",1},{"lfoDest",mod::DriveA},{"lfoDepth",40},{"lfoShape",mod::Square},{"lfoSync",6},{"lfoRetrig",1},
                                 {"lfoDest2",mod::Tone + 1},{"lfoDepth2",-45},
                                 {"lfoDest3",mod::CharA + 1},{"lfoDepth3",30} }, 0, {}, "High Punch" },

        // ---------- Low Punch: il corpo del colpo. Sub Keep a 110 Hz: la fondamentale resta pulita e in fase col sub
        { "Body Slam",         { {"shape",M::SoftClip},{"drive",14},{"charA",.5f},{"stageB",1},{"shapeB",M::Diode},{"driveB",6},{"charB",.4f},
                                 {"focusFreq",150},{"focusGain",5},{"sub",110},{"tone",7000} }, 0, {}, "Low Punch" },
        { "Warm Knock",        { {"shape",M::SineFold},{"drive",9},{"charA",.3f},{"transient",20},{"sub",110},{"tone",6000} }, 0, {}, "Low Punch" },
        { "Tight Thump",       { {"shape",M::Diode},{"drive",16},{"charA",.6f},{"transient",35},{"tail",-50},{"gate",-45},{"sub",110},{"tone",8000} }, 0, {}, "Low Punch" },
        { "Punch Bloom",       { {"shape",M::Laser},{"drive",10},{"charA",.4f},{"sub",110},{"tone",9000},
                                 {"envOn",1},{"envDest",mod::DriveA},{"envDepth",35},{"envAtt",0.5f},{"envHold",8},{"envDec",120},{"envSus",0},
                                 {"envDest2",mod::Tone + 1},{"envDepth2",30},
                                 {"envDest3",mod::CharA + 1},{"envDepth3",25} }, 0, {}, "Low Punch" },
        { "Knock Ring",        { {"shape",M::SoftClip},{"drive",10},{"charA",.4f},{"sub",110},{"tone",8000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",1},{"resoChord",1},{"resoMaterial",0},{"resoAmount",30},{"resoDecay",400},{"resoDamp",40},
                                 {"lfoOn",1},{"lfoDest",mod::ResoDamp},{"lfoDepth",40},{"lfoShape",mod::Triangle},{"lfoSync",4},
                                 {"lfoDest2",mod::Tone + 1},{"lfoDepth2",20} }, 0, {}, "Low Punch" },

        // ---------- Tail: la coda lunga del kick
        { "Tail Grind",        { {"shape",M::Diode},{"drive",18},{"charA",.5f},{"tail",60},{"sub",70},{"tone",8000} }, 0, {}, "Tail" },
        { "Hum Tail",          { {"shape",M::MetalLock},{"drive",14},{"charA",.5f},{"tail",30},{"sub",70},{"tone",9000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",1},{"resoChord",1},{"resoAmount",30},{"resoDecay",900},{"resoDamp",50} }, 0, {}, "Tail" },
        { "Sway Tail",         { {"shape",M::Fuzz},{"drive",14},{"charA",.45f},{"tail",40},{"sub",70},{"tone",7000},
                                 {"lfoOn",1},{"lfoDest",mod::CharA},{"lfoDepth",40},{"lfoShape",mod::Triangle},{"lfoSync",5},{"lfoRetrig",1},
                                 {"lfoDest2",mod::DriveA + 1},{"lfoDepth2",25},
                                 {"lfoDest3",mod::Tone + 1},{"lfoDepth3",-30} }, 0, {}, "Tail" },
        { "Swelling Tail",     { {"shape",M::SineFold},{"drive",8},{"charA",.4f},{"stageB",1},{"shapeB",M::SoftClip},{"driveB",6},{"charB",.5f},{"sub",70},{"tone",9000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",1},{"resoChord",3},{"resoAmount",10},{"resoDecay",700},
                                 {"envOn",1},{"envDest",mod::DriveA},{"envDepth",-40},{"envAtt",0.5f},{"envHold",0},{"envDec",450},{"envSus",0},
                                 {"envDest2",mod::ResoAmount + 1},{"envDepth2",-40},
                                 {"envDest3",mod::ResoDamp + 1},{"envDepth3",30} }, 0, {}, "Tail" },
        { "Breathing Tail",    { {"shape",M::Fuzz},{"drive",12},{"charA",.4f},{"tail",30},{"sub",70},{"tone",7500},
                                 {"lfoOn",1},{"lfoDest",mod::DriveA},{"lfoDepth",40},{"lfoShape",mod::Triangle},{"lfoSync",3},
                                 {"lfoDest2",mod::Tone + 1},{"lfoDepth2",40},
                                 {"lfoDest3",mod::Mix + 1},{"lfoDepth3",-20} }, 0, {}, "Tail" },

        // ---------- Rumble Generator: entra un low punch, il Rumble Generator crea la coda.
        // Sub Keep spento (tutto il colpo va nel generatore); la curva disegnata tiene il rumble giù sotto il colpo
        { "Bunker Breath",     { {"shape",M::Diode},{"drive",12},{"charA",.5f},{"tone",9000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Hall},{"rumbleLevel",-4},{"rumbleSize",.8f},{"rumbleDrive",16},
                                 {"rumbleTone",220},{"rumbleChar",60},
                                 {"lfoOn",1},{"lfoDest",mod::RumbleTone},{"lfoDepth",40},{"lfoShape",mod::Sine},{"lfoSync",1},
                                 {"lfoDest2",mod::RumbleDrive + 1},{"lfoDepth2",30} }, 0, offbeatPump, RG },
        { "Tunnel Pressure",   { {"shape",M::Fuzz},{"drive",10},{"charA",.4f},{"tone",8000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Drop},{"rumbleLevel",-4},{"rumbleSize",.75f},{"rumbleDrive",20},{"rumbleTone",220},
                                 {"envOn",1},{"envDest",mod::RumbleDrive},{"envDepth",-40},{"envAtt",0.5f},{"envHold",20},{"envDec",350},{"envSus",0},
                                 {"envDest2",mod::RumbleTone + 1},{"envDepth2",-35} }, 0, lateSwell, RG },
        { "Gated Concrete",    { {"shape",M::HardClip},{"drive",12},{"charA",.5f},{"tone",9000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Gated},{"rumbleLevel",-4},{"rumbleSize",.6f},{"rumbleDrive",22},{"rumbleTone",280} }, 0, offbeatGate, RG },
        { "Rolling Bunker",    { {"shape",M::SineFold},{"drive",12},{"charA",.4f},{"tone",9000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Room},{"rumbleLevel",-3},{"rumbleSize",.8f},{"rumbleDrive",18},{"rumbleTone",200},
                                 {"rumblePre",20} }, 0, {}, RG },
        { "Room Roll 16",      { {"shape",M::Diode},{"drive",10},{"charA",.45f},{"tone",8500},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Room},{"rumbleLevel",-3},{"rumbleSize",.55f},{"rumbleDrive",18},{"rumbleTone",240},
                                 {"lfoOn",1},{"lfoDest",mod::RumbleLevel},{"lfoDepth",-45},{"lfoShape",mod::Triangle},{"lfoSync",5},{"lfoRetrig",1},
                                 {"lfoDest2",mod::RumbleTone + 1},{"lfoDepth2",25} }, 0, offbeatPump, RG },
        { "Metal Grind",       { {"shape",M::Diode},{"drive",12},{"charA",.5f},{"tone",9000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Metal},{"rumbleLevel",-5},{"rumbleSize",.6f},{"rumbleDrive",24},{"rumbleTone",380},
                                 {"rumbleChar",70},
                                 {"lfoOn",1},{"lfoDest",mod::RumbleDrive},{"lfoDepth",40},{"lfoShape",mod::Triangle},{"lfoSync",5},{"lfoRetrig",1},
                                 {"lfoDest2",mod::RumbleTone + 1},{"lfoDepth2",30} }, 0, lateSwell, RG },
        { "Reverse Suck",      { {"shape",M::Laser},{"drive",10},{"charA",.4f},{"tone",10000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Reverse},{"rumbleLevel",-3},{"rumbleSize",.5f},{"rumbleDrive",16},{"rumbleTone",300} }, 0, suckUp, RG },
        { "Sub Drop",          { {"shape",M::SoftClip},{"drive",8},{"charA",.4f},{"tone",9000},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Drop},{"rumbleLevel",-2},{"rumbleSize",.4f},{"rumbleDrive",14},{"rumbleTone",900},
                                 {"rumbleChar",100},{"rumblePitch",-12} }, 0, offbeatPump, RG },
        { "Tuned Rumble",      { {"shape",M::Laser},{"drive",10},{"charA",.4f},{"tone",10000},
                                 {"resoOn",1},{"resoKey",5},{"resoOct",1},{"resoChord",1},{"resoAmount",40},{"resoDecay",900},{"resoDamp",40},
                                 {"rumbleOn",1},{"rumbleType",rumbleir::Hall},{"rumbleLevel",-4},{"rumbleSize",.7f},{"rumbleDrive",18},{"rumbleTone",240},
                                 {"envOn",1},{"envDest",mod::ResoAmount},{"envDepth",-50},{"envAtt",0.5f},{"envHold",0},{"envDec",250},{"envSus",0},
                                 {"envDest2",mod::RumbleTone + 1},{"envDepth2",-30} }, 0, {}, RG },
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
        if (! (bank == "Full Kick" || bank == "High Punch" || bank == "Low Punch" || bank == "Tail" || bank == "Rumble Generator")) continue;
        FoldProcessor p; p.rescanUserPresets(); p.setCurrentProgram (i);
        auto r = render (p, makeInput (bank));
        // polarità del sub: conta solo dove il sample ha basse (non nel click della High Punch)
        const bool rg = bank == "Rumble Generator";
        const bool ok = ! r.bad && r.peak < 1.0 && (bank == "High Punch" || (rg ? r.punchCorr > 0.5 : r.subCorr > 0.5));
        allOk &= ok;
        printf ("%-16s %-18s out=%+5.1f dB  peak=%.3f  rms=%.3f  subCorr=%+.2f  punchCorr=%+.2f  tail/punch=%+5.1f dB  %s\n", bank.toRawUTF8(), p.getProgramName (i).toRawUTF8(),
                p.apvts.getRawParameterValue ("out")->load(), r.peak, r.rms, r.subCorr, r.punchCorr, r.tailRatio, ok ? "ok" : "CHECK");
        juce::File w ("/tmp/fkpresets/" + bank + "/" + p.getProgramName (i) + ".wav"); w.getParentDirectory().createDirectory(); w.deleteFile();
        juce::WavAudioFormat wf; auto os = w.createOutputStream();
        std::unique_ptr<juce::AudioFormatWriter> wr (wf.createWriterFor (os.release(), sr, 1, 24, {}, 0));
        juce::AudioBuffer<float> ob (1, N); ob.copyFrom (0, 0, r.out.data(), N); wr->writeFromAudioSampleBuffer (ob, 0, N);
    }
    return allOk ? 0 : 1;
}
