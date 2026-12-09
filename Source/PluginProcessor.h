#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include "Shaper.h"
#include "Specials.h"
#include "Pitch.h"
#include "Curve.h"
#include "Undo.h"
#include "Mod.h"
#include "LayerLock.h"

struct Preset
{
    const char* name;
    std::vector<std::pair<const char*, float>> values;
    int curveShape = 0;
};

class FoldProcessor : public juce::AudioProcessor, private juce::AsyncUpdater, private juce::Timer
{
public:
    FoldProcessor();
    ~FoldProcessor() override { stopTimer(); cancelPendingUpdate(); lockApplier.cancelPendingUpdate(); }

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "FORGE KICK"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // coda: rumble e risonanza continuano a suonare dopo l'ultimo kick
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    // preset personali: file in ~/Music/INFEED/FORGE KICK/Presets, elencati dopo quelli di fabbrica
    static juce::File userPresetDir();
    void rescanUserPresets();
    void applyPreset (const Preset& pr, bool legacyDefaults);
    int numFactoryPresets() const { return (int) presets().size(); }
    bool isUserPreset (int i) const { return i >= numFactoryPresets() && i < numFactoryPresets() + (int) userPresets.size(); }
    bool saveUserPreset (const juce::String& name, const juce::String& bank = {});   // salva lo stato attuale e lo seleziona
    juce::String getProgramBank (int i) const;       // "Factory" o il nome della cartella
    juce::StringArray getUserBanks() const { return userBanks; }
    bool deleteUserPreset (int index);
    std::atomic<int> presetListVersion { 0 };
    std::atomic<int> uiPage { 0 };
    std::atomic<float> phaseLR { 2.0f }, phaseIO { 2.0f }, phaseLRall { 2.0f };   // fase sulle basse: L/R dell'uscita e ingresso/uscita (2 = silenzio)
    std::atomic<float> rumbleCorr { 2.0f };           // fase kick/rumble sulle basse (-1..+1), 2 = rumble spento                    // pagina aperta nell'interfaccia (salvata col progetto)
    juce::AudioProcessLoadMeasurer loadMeter;          // solo per il test del consumo CPU

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static const std::vector<Preset>& presets();
    static const std::vector<Preset>& testPresets();   // vecchi preset di fabbrica, solo per i test
    void loadTestPreset (int index);
    juce::AudioProcessorValueTreeState apvts;
    UndoHistory history;   // Cmd+Z dall'interfaccia (solo thread dei messaggi)

    std::atomic<float> peakIn { 0.0f }, peakOut { 0.0f }, gateOpen { 0.0f }, autoGainDb { 0.0f };
    std::atomic<float> curvePos { -1.0f }, hitFlash { 0.0f }, rumblePeak { 0.0f };
    // curva del Drive sul colpo (dal thread dei messaggi)
    void setCurve (const std::vector<curve::Node>& nodes);
    // curva disegnata del rumble (modalità Draw): y -1..+1 = volume 0..100%
    void setRumbleCurve (const std::vector<curve::Node>& nodes);
    std::vector<curve::Node> getRumbleCurve() const { const juce::ScopedLock sl (curveLock); return rumbleCurveNodes; }
    static std::vector<curve::Node> defaultRumbleCurve();
    std::atomic<int> rumbleCurveVersion { 0 };
    // forme d'onda reali dall'ultimo colpo (per lo schermo del rumble): picco ogni 5 ms
    static constexpr int envBuckets = 256;
    std::array<std::atomic<float>, envBuckets> kickEnv {}, rumEnv {};
    std::atomic<int> envCount { 0 };
    std::vector<curve::Node> getCurve() const { const juce::ScopedLock sl (curveLock); return curveNodes; }
    std::atomic<int> curveVersion { 0 };
    std::atomic<float> envView { 0.0f }, lfoView { 0.0f };
    // dati per la grafica (letti dall'editor, scritti dal thread audio)
    static constexpr int scopeSize = 8192;
    std::array<std::atomic<float>, scopeSize> scopeRing {};
    std::atomic<int> scopeWrite { 0 }, scopeHitPos { 0 }, hitCount { 0 };
    std::atomic<float> sinceHit { 10.0f }, lfoPhaseView { 0.0f }, bpmView { 150.0f };
    double scopeRate = 3000.0;
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter ("bypass"); }

    // IR personale per il Rumble (dal thread dei messaggi)
    void loadUserIR (const juce::File& f);
    juce::String getUserIRName() const { const juce::ScopedLock sl (irLock); return irPath.isEmpty() ? juce::String() : juce::File (irPath).getFileName(); }


private:
    void processChunk (juce::AudioBuffer<float>& buffer, int start, int len);
    void updateOversampling (int index);
    float param (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 4> oversamplers;
    int currentOs = -1, latency = 0, currentProgram = 0;
    int scopeDecim = 1, scopeCount = 0;
    // Punch Pitch
    pitch::PunchPitch punchPitch;
    HitDetector pitchHit;                       // colpi sull'ingresso non ritardato (Re-pitch prima della distorsione)
    std::vector<juce::uint8> hitFlags, preHitFlags;
    std::vector<int> rumbleAge;
    std::vector<float> pitchMod;
    float corrLp = 0.0f, corrAv = 0.0f, corrA = 0.0f, corrB = 0.0f, corrAB = 0.0f, corrAA = 0.0f, corrBB = 0.0f;
    int osLatency = 0, pitchLookahead = 0, preLat = 0, postLat = 0, pitchKey = -1, ageD = 1 << 30;
    void updatePitchRouting();
    juce::Array<juce::File> userPresets;
    juce::StringArray userBanks;
    juce::ValueTree stateForPreset();
    void applyPresetState (const juce::ValueTree& vt, bool keepIr);
    juce::SpinLock lutWriteLock;
    juce::CriticalSection irLock;
    juce::String irPath;   // percorso della IR personale (fuori dal ValueTree: si legge da più thread)

    // Sub Keep: la parte alta è un passa-alto (12 dB/ott), il sub è "ingresso meno parte alta":
    // sommati ridanno l'ingresso esatto, quindi il low end non viene mai sfasato
    juce::dsp::LinkwitzRileyFilter<float> subHpDry, subHpHigh;     // 24 dB/ott, in fase sulle basse profonde
    juce::dsp::StateVariableTPTFilter<float> subPostHp, subPostHpDry;   // il gemello serve a ricavare il sub dalla stessa catena              // dopo la distorsione: toglie le basse che la distorsione crea
    juce::dsp::StateVariableTPTFilter<float> tone;
    juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>, juce::dsp::IIR::Coefficients<float>> focus;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> focusFS { 1000.0f };
    juce::SmoothedValue<float> focusGS;
    bool focusWasOn = false;
    float resoFade = 0.0f;
    juce::SmoothedValue<float> rumbleFadeS, rumbleSignS;
    std::vector<float> rumbleGainNow;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> subFS { 70.0f };
    std::array<float, 512> subFSteps {};   // un valore ogni 32 campioni (blocchi interni fino a 16384)
    int expectedLatency() const;
public:
    void reloadProgram (int index) { forceReload = true; setCurrentProgram (index); forceReload = false; }
private:
    bool forceReload = false;
    float focusFreqSet = -1.0f, focusGainSet = -100.0f;
    int focusTypeSet = -1;
public:
    // risonanza dei filtri del Focus: 0 dB = 0.707 (piatto), +18 dB = molto risonante
    static float focusQ (float db) { return juce::jlimit (0.3f, 8.0f, 0.7071f * std::pow (2.0f, db / 6.0f)); }
private:
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dryDelay { 8192 }, lowDelay { 8192 };

    juce::AudioBuffer<float> dryBuf, lowBuf, highBuf;
    std::vector<float> preGain, driveMod, rumbleIn, rumbleOut;
    std::vector<int> hitAge;
    std::vector<float> resoLow;
    std::vector<float> charMod, biasMod, preGainB;
    std::array<std::vector<float>, mod::NumDest> modBuf;
    float rumbleLvlModZ = 0.0f;
    std::array<float, mod::NumDest> modZ {};   // destinazioni Rumble / Resonance: modulazione smussata (~5 ms), niente click   // Rumble Level modulato, smussato (~1 ms): niente click con LFO Square / S&H
    mod::Envelope env; mod::Lfo lfo;
    juce::AudioBuffer<float> rawBuf;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> rawDelay { 8192 };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> sBypass, sHigh;
    std::array<juce::dsp::IIR::Filter<float>, 2> kInShelf, kInHP, kOutShelf, kOutHP;
    float eIn = 0.0f, eOut = 0.0f;
    std::vector<curve::Node> curveNodes { curve::flat() };
    juce::CriticalSection curveLock;
    static constexpr int lutSize = 1024;
    std::array<std::array<float, lutSize + 1>, 2> curveLut {};
    std::atomic<int> lutIndex { 0 };
    void rebuildLut();
    std::vector<curve::Node> rumbleCurveNodes { defaultRumbleCurve() };
    static constexpr int rcSize = 512;
    std::array<std::array<float, rcSize + 1>, 2> rcLut {};
    std::atomic<int> rcIndex { 0 };
    std::vector<float> drawGain;
    int envBucketLen = 220, envPos = 0, envIdx = 0; float envK = 0.0f, envR = 0.0f;
    std::atomic<float> irCharWanted { 0.5f }, irCharLoaded { -1.0f };
    HitDetector hit;
    RumbleEngine rumble;
    KeyResonator reso;
    int resoKeySet = -1, resoOctSet = -1, resoChordSet = -1;
    double hostBpm = 150.0, blockPpq = 0.0;
    bool hostPlaying = false;
    std::vector<float> pulsePhase;
    std::atomic<int> irTypeLoaded { -1 }; std::atomic<float> irSizeLoaded { -1.0f };
    std::atomic<int> irTypeWanted { 0 };  std::atomic<float> irSizeWanted { 0.7f };
    void phaseMeterIn (const juce::AudioBuffer<float>& buffer);
    void phaseMeterOut (const juce::AudioBuffer<float>& buffer);
    static constexpr int pmRingSize = 1 << 15;
    std::vector<float> pmRing = std::vector<float> ((size_t) pmRingSize, 0.0f);
    juce::int64 pmW = 0;
    float pmA = 0.02f, pmAv = 0.0001f, pmIn1 = 0, pmIn2 = 0, pmL1 = 0, pmL2 = 0, pmR1 = 0, pmR2 = 0;
    float pmLR = 0, pmLL = 0, pmRR = 0, pmIO = 0, pmII = 0, pmOO = 0, paLR = 0, paLL = 0, paRR = 0;
    StereoImager imager;
    GrainShifter rumblePitchShift;
    int irQueuedType = -1; float irQueuedSize = -1.0f, irQueuedChar = -1.0f;   // ultimo valore messo in coda (thread dei messaggi)
    void handleAsyncUpdate() override;   // arriva dal thread audio: fa solo partire l'attesa
    void timerCallback() override;       // dopo una pausa nei controlli carica la IR
    void loadIRNow();
public:
    void reloadIRForTest() { loadIRNow(); }

    // ---- Layer Lock (allineamento al sub in sidechain)
    LayerLock lock;
    std::atomic<bool> scConnected { false };          // il sidechain è collegato dall'host
    bool sidechainEnabled() const;                   // c'è un sidechain collegato (bus attivo)
    void requestLearn();                              // dal thread dei messaggi
    void applyLearn();                                // dal thread dei messaggi: scrive il risultato nei parametri
    static bool isLockParam (const juce::String& id) { return id.startsWith ("lock"); }
private:
    struct LockApplier : juce::AsyncUpdater
    {
        explicit LockApplier (FoldProcessor& p) : owner (p) {}
        void handleAsyncUpdate() override { owner.applyLearn(); }
        FoldProcessor& owner;
    } lockApplier { *this };
    std::atomic<bool> lockApplyPending { false };
    bool lockActive = false;

    juce::SmoothedValue<float> sDriveA, sDriveB, sBias, sCharA, sCharB;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> sMix, sOut, sSub, sAuto;

    std::array<fold::State, 2> stA, stB;
    std::array<float, 2> dcX { 0, 0 }, dcY { 0, 0 };
    float dcR = 0.999f;
    float envDrive = 0, envFast = 0, envSlow = 0, envPeak = 1e-3f, gateEnv = 0, gateGain = 0;
    float eDry = 0, eWet = 0;
    double sr = 44100.0;
    int maxBlock = 512;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FoldProcessor)
};
