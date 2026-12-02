#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include "Shaper.h"

class FoldProcessor : public juce::AudioProcessor
{
public:
    FoldProcessor();
    ~FoldProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "INFEED FOLD"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    juce::AudioProcessorValueTreeState apvts;

    // livelli per i meter dell'interfaccia (picco, lineare)
    std::atomic<float> peakIn { 0.0f }, peakOut { 0.0f };

private:
    void processChunk (juce::AudioBuffer<float>& buffer, int start, int len);
    void updateOversampling (int index);

    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 4> oversamplers;
    int currentOs = -1;
    int latency = 0;

    juce::dsp::LinkwitzRileyFilter<float> lowLP, highHP;
    juce::dsp::StateVariableTPTFilter<float> tone;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dryDelay { 2048 }, lowDelay { 2048 };

    juce::AudioBuffer<float> dryBuf, lowBuf, highBuf;
    juce::SmoothedValue<float> sDrive, sBias;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> sMix, sOut;

    std::array<float, 2> dcX { 0, 0 }, dcY { 0, 0 };
    float dcR = 0.999f;
    double sr = 44100.0;
    int maxBlock = 512;

    std::atomic<float>* pDrive = nullptr; std::atomic<float>* pShape = nullptr; std::atomic<float>* pBias = nullptr;
    std::atomic<float>* pSub = nullptr;   std::atomic<float>* pTone = nullptr;  std::atomic<float>* pMix = nullptr;
    std::atomic<float>* pOut = nullptr;   std::atomic<float>* pOs = nullptr;    std::atomic<float>* pClip = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FoldProcessor)
};
