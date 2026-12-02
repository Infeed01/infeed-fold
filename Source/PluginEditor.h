#pragma once
#include "PluginProcessor.h"

namespace ui
{
    const juce::Colour bg     { 0xff141516 };
    const juce::Colour panel  { 0xff1d1e20 };
    const juce::Colour line   { 0xff2e3033 };
    const juce::Colour ink    { 0xffecece9 };
    const juce::Colour mute   { 0xff8f9194 };
    const juce::Colour accent { 0xffe2342c };
    const juce::Colour screen { 0xff0f1012 };
}

class FoldLook : public juce::LookAndFeel_V4
{
public:
    FoldLook();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int, int, int, int, juce::ComboBox&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (juce::FontOptions (15.0f, juce::Font::bold)); }
    juce::Label* createSliderTextBox (juce::Slider&) override;
};

class CurveView : public juce::Component
{
public:
    explicit CurveView (FoldProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
private:
    FoldProcessor& proc;
};

class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::String& title);
    void resized() override;
    void paint (juce::Graphics&) override;
    juce::Slider slider;
private:
    juce::String name;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};

class FoldEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit FoldEditor (FoldProcessor&);
    ~FoldEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    FoldProcessor& proc;
    FoldLook look;
    CurveView curve;
    Knob drive, bias, sub, tone, mix, out;
    juce::ComboBox shape, os;
    juce::ToggleButton clip { "Out Clip" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> shapeAtt, osAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> clipAtt;
    float shownIn = 0.0f, shownOut = 0.0f;
    juce::Rectangle<int> meterArea;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FoldEditor)
};
