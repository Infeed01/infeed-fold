#include "PluginProcessor.h"
#include "PluginEditor.h"

using APVTS = juce::AudioProcessorValueTreeState;

static juce::String hzText (float v, bool offLow)
{
    if (offLow && v < 20.0f) return "Off";
    if (! offLow && v >= 21000.0f) return "Off";
    return v >= 1000.0f ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz";
}

APVTS::ParameterLayout FoldProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    auto dbAttr = AudioParameterFloatAttributes().withLabel ("dB")
        .withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; });

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Drive",
        NormalisableRange<float> (0.0f, 48.0f, 0.01f), 12.0f, dbAttr));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "shape", 1 }, "Shape",
        StringArray { "Sine Fold", "Tri Fold", "Laser", "Tanh", "Hard Clip" }, 2));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "bias", 1 }, "Bias",
        NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v * 100.0f, 0) + " %"; })));

    NormalisableRange<float> subRange (0.0f, 300.0f, 1.0f); subRange.setSkewForCentre (90.0f);
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "sub", 1 }, "Sub Keep", subRange, 0.0f,
        AudioParameterFloatAttributes().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return hzText (v, true); })));

    NormalisableRange<float> toneRange (800.0f, 22000.0f, 1.0f); toneRange.setSkewForCentre (5000.0f);
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Tone", toneRange, 22000.0f,
        AudioParameterFloatAttributes().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return hzText (v, false); })));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Mix",
        NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
        AudioParameterFloatAttributes().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return String (v, 0) + " %"; })));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "out", 1 }, "Output",
        NormalisableRange<float> (-24.0f, 12.0f, 0.01f), -6.0f, dbAttr));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "os", 1 }, "Oversampling",
        StringArray { "1x", "2x", "4x", "8x" }, 2));

    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "clip", 1 }, "Out Clip", false));

    return { p.begin(), p.end() };
}

FoldProcessor::FoldProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    pDrive = apvts.getRawParameterValue ("drive"); pShape = apvts.getRawParameterValue ("shape");
    pBias  = apvts.getRawParameterValue ("bias");  pSub   = apvts.getRawParameterValue ("sub");
    pTone  = apvts.getRawParameterValue ("tone");  pMix   = apvts.getRawParameterValue ("mix");
    pOut   = apvts.getRawParameterValue ("out");   pOs    = apvts.getRawParameterValue ("os");
    pClip  = apvts.getRawParameterValue ("clip");
}

bool FoldProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void FoldProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    maxBlock = juce::jmax (1, samplesPerBlock);
    const auto nch = (juce::uint32) juce::jmax (1, getTotalNumOutputChannels());

    for (int i = 1; i < 4; ++i)
    {
        oversamplers[(size_t) i] = std::make_unique<juce::dsp::Oversampling<float>> (
            nch, (size_t) i, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
        oversamplers[(size_t) i]->initProcessing ((size_t) maxBlock);
    }

    juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, nch };
    lowLP.prepare (spec);  lowLP.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
    highHP.prepare (spec); highHP.setType (juce::dsp::LinkwitzRileyFilterType::highpass);
    tone.prepare (spec);   tone.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
    tone.setResonance (0.6f);
    dryDelay.prepare (spec); lowDelay.prepare (spec);

    dryBuf.setSize ((int) nch, maxBlock); lowBuf.setSize ((int) nch, maxBlock); highBuf.setSize ((int) nch, maxBlock);

    sMix.reset (sr, 0.02); sMix.setCurrentAndTargetValue (pMix->load() * 0.01f);
    sOut.reset (sr, 0.02); sOut.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (pOut->load()));
    dcR = (float) std::exp (-2.0 * juce::MathConstants<double>::pi * 8.0 / sr);
    dcX = { 0, 0 }; dcY = { 0, 0 };

    currentOs = -1;
    updateOversampling ((int) pOs->load());
}

void FoldProcessor::updateOversampling (int index)
{
    index = juce::jlimit (0, 3, index);
    if (index == currentOs) return;
    currentOs = index;
    if (auto* o = oversamplers[(size_t) index].get()) o->reset();
    latency = oversamplers[(size_t) index] ? juce::roundToInt (oversamplers[(size_t) index]->getLatencyInSamples()) : 0;
    setLatencySamples (latency);
    dryDelay.reset(); lowDelay.reset();
    dryDelay.setDelay ((float) latency); lowDelay.setDelay ((float) latency);
    const double osRate = sr * (double) (1 << index);
    sDrive.reset (osRate, 0.03); sDrive.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (pDrive->load()));
    sBias.reset (osRate, 0.03);  sBias.setCurrentAndTargetValue (pBias->load());
}

void FoldProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    updateOversampling ((int) pOs->load());

    float pin = 0.0f;
    for (int ch = 0; ch < juce::jmin (2, buffer.getNumChannels()); ++ch)
        pin = juce::jmax (pin, buffer.getMagnitude (ch, 0, buffer.getNumSamples()));

    for (int start = 0; start < buffer.getNumSamples(); start += maxBlock)
        processChunk (buffer, start, juce::jmin (maxBlock, buffer.getNumSamples() - start));

    float pout = 0.0f;
    for (int ch = 0; ch < juce::jmin (2, buffer.getNumChannels()); ++ch)
        pout = juce::jmax (pout, buffer.getMagnitude (ch, 0, buffer.getNumSamples()));
    peakIn.store (juce::jmax (pin, peakIn.load() * 0.9f));
    peakOut.store (juce::jmax (pout, peakOut.load() * 0.9f));
}

void FoldProcessor::processChunk (juce::AudioBuffer<float>& buffer, int start, int len)
{
    const int nch = juce::jmin (buffer.getNumChannels(), dryBuf.getNumChannels(), 2);
    const int shape = (int) pShape->load();
    const float subF = pSub->load(), toneF = pTone->load();
    const bool useSub = subF >= 20.0f, useTone = toneF < 21000.0f, clip = pClip->load() > 0.5f;

    sDrive.setTargetValue (juce::Decibels::decibelsToGain (pDrive->load()));
    sBias.setTargetValue (pBias->load());
    sMix.setTargetValue (pMix->load() * 0.01f);
    sOut.setTargetValue (juce::Decibels::decibelsToGain (pOut->load()));

    for (int ch = 0; ch < nch; ++ch)
    {
        dryBuf.copyFrom (ch, 0, buffer, ch, start, len);
        highBuf.copyFrom (ch, 0, buffer, ch, start, len);
    }

    auto lowBlock  = juce::dsp::AudioBlock<float> (lowBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) len);
    auto highBlock = juce::dsp::AudioBlock<float> (highBuf).getSubsetChannelBlock (0, (size_t) nch).getSubBlock (0, (size_t) len);

    if (useSub)
    {
        // il sub resta pulito: si distorce solo sopra la frequenza scelta
        lowLP.setCutoffFrequency (subF); highHP.setCutoffFrequency (subF);
        for (int ch = 0; ch < nch; ++ch) lowBuf.copyFrom (ch, 0, dryBuf, ch, 0, len);
        lowLP.process (juce::dsp::ProcessContextReplacing<float> (lowBlock));
        highHP.process (juce::dsp::ProcessContextReplacing<float> (highBlock));
        // il dry diventa basse + alte filtrate, così il Mix non crea cancellazioni di fase sull'incrocio
        for (int ch = 0; ch < nch; ++ch)
        {
            dryBuf.copyFrom (ch, 0, lowBuf, ch, 0, len);
            dryBuf.addFrom (ch, 0, highBuf, ch, 0, len);
        }
    }

    // distorsione, in oversampling
    auto* os = oversamplers[(size_t) currentOs].get();
    auto work = os ? os->processSamplesUp (highBlock) : highBlock;
    const int wn = (int) work.getNumSamples();
    for (int i = 0; i < wn; ++i)
    {
        const float g = sDrive.getNextValue(), b = sBias.getNextValue();
        for (int ch = 0; ch < nch; ++ch)
        {
            auto* d = work.getChannelPointer ((size_t) ch);
            d[i] = fold::process (shape, d[i] * g + b);
        }
    }
    if (os) os->processSamplesDown (highBlock);

    // blocco DC (serve quando c'è Bias)
    for (int ch = 0; ch < nch; ++ch)
    {
        auto* d = highBuf.getWritePointer (ch);
        float x1 = dcX[(size_t) ch], y1 = dcY[(size_t) ch];
        for (int i = 0; i < len; ++i) { const float x = d[i]; const float y = x - x1 + dcR * y1; x1 = x; y1 = y; d[i] = y; }
        dcX[(size_t) ch] = x1; dcY[(size_t) ch] = y1;
    }

    if (useTone)
    {
        tone.setCutoffFrequency (toneF);
        tone.process (juce::dsp::ProcessContextReplacing<float> (highBlock));
    }

    for (int i = 0; i < len; ++i)
    {
        const float mix = sMix.getNextValue(), outG = sOut.getNextValue();
        for (int ch = 0; ch < nch; ++ch)
        {
            dryDelay.pushSample (ch, dryBuf.getSample (ch, i));
            const float dry = dryDelay.popSample (ch);
            float wet = highBuf.getSample (ch, i);
            if (useSub) { lowDelay.pushSample (ch, lowBuf.getSample (ch, i)); wet += lowDelay.popSample (ch); }
            float y = (dry + (wet - dry) * mix) * outG;
            if (clip) y = std::tanh (y);
            buffer.setSample (ch, start + i, y);
        }
    }
}

void FoldProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, destData);
}

void FoldProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType())) apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* FoldProcessor::createEditor() { return new FoldEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FoldProcessor(); }
