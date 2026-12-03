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
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (juce::FontOptions (14.0f, juce::Font::bold)); }
    juce::Font getPopupMenuFont() override { return juce::Font (juce::FontOptions (14.0f)); }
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

class CurveEditor : public juce::Component
{
public:
    explicit CurveEditor (FoldProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = {}; hoverNode = hoverHandle = -1; repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override;

    int gridX = 8;
    bool snap = true, pencil = false;
    std::function<juce::String (float y)> valueText;   // testo del valore nell'unità della destinazione
    std::function<juce::String (float x)> timeText;    // testo del tempo (ms o step)
    void setNodes (std::vector<curve::Node> n) { if (dragging) return; nodes = std::move (n); resetIdx(); commit(); }
    const std::vector<curve::Node>& getNodes() const { return nodes; }
    void reload() { if (dragging) return; nodes = proc.getCurve(); resetIdx(); repaint(); }
    bool isDragging() const { return dragging; }

private:
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (46.0f, 14.0f).withTrimmedBottom (12.0f); }
    juce::Point<float> toScreen (float x, float y) const;
    juce::Point<float> fromScreen (juce::Point<float> p) const;
    juce::Point<float> handlePos (size_t seg) const;
    int nodeAt (juce::Point<float> p) const;
    int handleAt (juce::Point<float> p) const;
    float snapX (float x, bool fine) const;
    float snapY (float y, bool fine) const;
    void paintAt (juce::Point<float> p, bool fine);
    void commit() { proc.setCurve (nodes); repaint(); }
    bool validNode (int i) const { return i >= 0 && i < (int) nodes.size(); }
    bool validSeg (int i) const { return i >= 0 && i + 1 < (int) nodes.size(); }
    void resetIdx() { dragNode = dragHandle = hoverNode = hoverHandle = -1; }
    bool dragging = false;

    FoldProcessor& proc;
    std::vector<curve::Node> nodes { curve::flat() };
    int dragNode = -1, dragHandle = -1, hoverNode = -1, hoverHandle = -1;
    float handleStartT = 0, handleStartY = 0;
    juce::Point<float> hover;
};

class ModView : public juce::Component
{
public:
    ModView (FoldProcessor& p, bool isLfo) : proc (p), lfo (isLfo) {}
    void paint (juce::Graphics&) override;
private:
    FoldProcessor& proc;
    bool lfo;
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
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
public:
    explicit FoldEditor (FoldProcessor&);
    ~FoldEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void showPage (int p);
private:
    void timerCallback() override;
    FoldProcessor& proc;
    FoldLook look;
    CurveView curve;

    Knob driveA, charA, bias, driveB, charB;
    Knob transient, tail, focusFreq, focusGain, gate;
    Knob sub, subGain, highGain, tone, mix, out;
    Knob eAtt, eHold, eDec, eSus, eDepth, lRate, lPhase, lDepth;
    ModView envView, lfoView;
    juce::ComboBox eDest, lDest, lShape, lSync;
    juce::ToggleButton envOn { "Envelope" }, lfoOn { "LFO" }, lRetrig { "Retrig sul colpo" }, swapAB { "B prima di A" }, bypassBtn { "Bypass" };
    std::vector<juce::Component*> modPage;
    juce::TextButton pageMod { "Modulazione" };
    Knob rLevel, rSize, rDrive, rTone, rDuck, rPre, rBounce, qAmount, qDecay, qDamp, cLen, cDepth;
    juce::ComboBox cDest, cSync, cShape, cGrid;
    juce::ToggleButton cSnap { "Snap" }, cPencil { "Matita" };
    juce::TextButton cInvert { "Inverti" }, cMirror { "Specchia" }, cClear { "Azzera" };
    juce::ComboBox rType, rPulse;
    juce::TextButton loadIR { "Carica IR..." };
    std::unique_ptr<juce::FileChooser> chooser;
    CurveEditor curveEd;
    juce::ComboBox rSync, qKey, qOct, qChord;
    juce::ToggleButton rumbleOn { "Rumble Engine" }, resoOn { "Risonanza in tonalita" }, curveOn { "Drive sul colpo" };
    juce::TextButton pageMain { "Distorsione" }, pageSpecial { "Speciali" }, pageCurve { "Curva" };
    std::vector<std::unique_ptr<CA>> extraCombo;
    std::vector<std::unique_ptr<BA>> extraBtn;
    std::vector<juce::Component*> mainPage, specialPage, curvePage;
    int page = 0;
    juce::ComboBox modelA, modelB, presetBox, osBox, clipBox;
    juce::ToggleButton stageB { "Stadio B" }, subMono { "Sub mono" }, autoGain { "Auto Gain" };

    std::unique_ptr<CA> modelAAtt, modelBAtt, osAtt, clipAtt;
    std::unique_ptr<BA> stageBAtt, subMonoAtt, autoGainAtt;

    struct Section { juce::String title; juce::Rectangle<int> area; int page; };
    std::vector<Section> sections;
    juce::Rectangle<int> meterArea, infoArea;
    float shownIn = 0.0f, shownOut = 0.0f;
    int shownProgram = -1, shownCurveVersion = -1;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FoldEditor)
};
