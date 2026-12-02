#include "PluginEditor.h"

// ---------- look ----------
FoldLook::FoldLook()
{
    setColour (juce::Slider::textBoxTextColourId, ui::ink);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ComboBox::textColourId, ui::ink);
    setColour (juce::ComboBox::arrowColourId, ui::mute);
    setColour (juce::PopupMenu::backgroundColourId, ui::panel);
    setColour (juce::PopupMenu::textColourId, ui::ink);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, ui::accent);
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::Label::textColourId, ui::ink);
}

void FoldLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s)
{
    auto r = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (6.0f);
    const float size = juce::jmin (r.getWidth(), r.getHeight());
    r = r.withSizeKeepingCentre (size, size);
    const auto c = r.getCentre();
    const float rad = size * 0.5f, thick = juce::jmax (4.0f, size * 0.07f);
    const float ang = a0 + pos * (a1 - a0);

    juce::Path track; track.addCentredArc (c.x, c.y, rad - thick, rad - thick, 0.0f, a0, a1, true);
    g.setColour (ui::line); g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // per Bias l'arco parte dal centro
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float from = bipolar ? (a0 + a1) * 0.5f : a0;
    juce::Path val; val.addCentredArc (c.x, c.y, rad - thick, rad - thick, 0.0f, juce::jmin (from, ang), juce::jmax (from, ang), true);
    g.setColour (ui::accent); g.strokePath (val, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float knobR = rad - thick * 2.4f;
    g.setColour (ui::panel.brighter (0.08f)); g.fillEllipse (c.x - knobR, c.y - knobR, knobR * 2, knobR * 2);
    g.setColour (ui::line.brighter (0.2f)); g.drawEllipse (c.x - knobR, c.y - knobR, knobR * 2, knobR * 2, 1.0f);
    juce::Path ptr; ptr.addRoundedRectangle (-1.5f, -knobR + 4.0f, 3.0f, knobR * 0.5f, 1.5f);
    g.setColour (ui::ink); g.fillPath (ptr, juce::AffineTransform::rotation (ang).translated (c.x, c.y));
}

void FoldLook::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<int> (0, 0, w, h).toFloat().reduced (0.5f);
    g.setColour (ui::panel); g.fillRoundedRectangle (r, 6.0f);
    g.setColour (box.hasKeyboardFocus (true) ? ui::accent : ui::line); g.drawRoundedRectangle (r, 6.0f, 1.0f);
    juce::Path arrow; const float ax = (float) w - 16.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (ui::mute); g.fillPath (arrow);
}

void FoldLook::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();
    g.setColour (on ? ui::accent : ui::panel); g.fillRoundedRectangle (r, 6.0f);
    g.setColour (on ? ui::accent : (over ? ui::mute : ui::line)); g.drawRoundedRectangle (r, 6.0f, 1.0f);
    g.setColour (on ? juce::Colours::white : ui::ink);
    g.setFont (juce::Font (juce::FontOptions (14.0f, juce::Font::bold)));
    g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
}

juce::Label* FoldLook::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (juce::Font (juce::FontOptions (14.0f)));
    l->setJustificationType (juce::Justification::centred);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    l->setColour (juce::TextEditor::backgroundColourId, ui::panel);
    return l;
}

// ---------- curva ----------
void CurveView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (ui::screen); g.fillRoundedRectangle (r, 8.0f);
    auto a = r.reduced (12.0f);
    g.setColour (ui::line);
    g.drawHorizontalLine ((int) a.getCentreY(), a.getX(), a.getRight());
    g.drawVerticalLine ((int) a.getCentreX(), a.getY(), a.getBottom());

    auto& s = proc.apvts;
    const int shape = (int) s.getRawParameterValue ("shape")->load();
    const float gain = juce::Decibels::decibelsToGain (s.getRawParameterValue ("drive")->load());
    const float bias = s.getRawParameterValue ("bias")->load();
    const float mix = s.getRawParameterValue ("mix")->load() * 0.01f;

    // curva di trasferimento: ingresso da -1 a +1
    juce::Path p; const int n = juce::jmax (64, (int) a.getWidth() * 3);
    const float off = fold::process (shape, bias); // quello che il blocco DC toglie
    for (int i = 0; i <= n; ++i)
    {
        const float x = -1.0f + 2.0f * (float) i / (float) n;
        float y = fold::process (shape, x * gain + bias) - off;
        y = x + (y - x) * mix;
        const float px = a.getX() + (x + 1.0f) * 0.5f * a.getWidth();
        const float py = a.getCentreY() - juce::jlimit (-1.2f, 1.2f, y) * a.getHeight() * 0.42f;
        i == 0 ? p.startNewSubPath (px, py) : p.lineTo (px, py);
    }
    g.setColour (ui::accent.withAlpha (0.25f)); g.strokePath (p, juce::PathStrokeType (5.0f));
    g.setColour (ui::accent); g.strokePath (p, juce::PathStrokeType (1.8f));
    g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (12.0f)));
    g.drawText ("curva", r.reduced (10.0f, 6.0f), juce::Justification::topLeft);
}

// ---------- manopola ----------
Knob::Knob (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::String& title) : name (title)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 20);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setVelocityBasedMode (false);
    addAndMakeVisible (slider);
    att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s, id, slider);
    slider.setDoubleClickReturnValue (true, s.getParameter (id)->convertFrom0to1 (s.getParameter (id)->getDefaultValue()));
}
void Knob::resized() { slider.setBounds (getLocalBounds().withTrimmedTop (20)); }
void Knob::paint (juce::Graphics& g)
{
    g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
    g.drawText (name.toUpperCase(), getLocalBounds().removeFromTop (18), juce::Justification::centred);
}

// ---------- editor ----------
FoldEditor::FoldEditor (FoldProcessor& p)
    : AudioProcessorEditor (&p), proc (p), curve (p),
      drive (p.apvts, "drive", "Drive"), bias (p.apvts, "bias", "Bias"), sub (p.apvts, "sub", "Sub Keep"),
      tone (p.apvts, "tone", "Tone"), mix (p.apvts, "mix", "Mix"), out (p.apvts, "out", "Output")
{
    setLookAndFeel (&look);
    for (auto* c : std::initializer_list<juce::Component*> { &curve, &drive, &bias, &sub, &tone, &mix, &out, &shape, &os, &clip })
        addAndMakeVisible (c);
    shape.addItemList ({ "Sine Fold", "Tri Fold", "Laser", "Tanh", "Hard Clip" }, 1);
    os.addItemList ({ "1x", "2x", "4x", "8x" }, 1);
    shapeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "shape", shape);
    osAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "os", os);
    clipAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "clip", clip);
    shape.setTooltip ("Tipo di distorsione"); os.setTooltip ("Oversampling: piu alto = meno aliasing, piu CPU");
    setSize (680, 400);
    startTimerHz (30);
}

FoldEditor::~FoldEditor() { setLookAndFeel (nullptr); }

void FoldEditor::paint (juce::Graphics& g)
{
    g.fillAll (ui::bg);
    auto top = getLocalBounds().removeFromTop (56).reduced (20, 0);
    g.setFont (juce::Font (juce::FontOptions (24.0f, juce::Font::bold)));
    g.setColour (ui::ink); g.drawText ("INFEED", top, juce::Justification::centredLeft);
    const int w = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "INFEED ");
    g.setColour (ui::accent); g.drawText ("FOLD", top.withTrimmedLeft (w), juce::Justification::centredLeft);

    g.setColour (ui::line); g.drawHorizontalLine (56, 0.0f, (float) getWidth());

    // meter in / out
    auto m = meterArea;
    auto drawMeter = [&] (juce::Rectangle<int> r, float v, const juce::String& lbl)
    {
        g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (lbl, r.removeFromBottom (16), juce::Justification::centred);
        g.setColour (ui::screen); g.fillRoundedRectangle (r.toFloat(), 3.0f);
        const float db = juce::Decibels::gainToDecibels (v, -60.0f);
        const float frac = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        auto fill = r.toFloat().reduced (2.0f); fill = fill.removeFromBottom (fill.getHeight() * frac);
        g.setColour (db > 0.0f ? ui::accent : ui::ink.withAlpha (0.8f)); g.fillRoundedRectangle (fill, 2.0f);
    };
    auto left = m.removeFromLeft (m.getWidth() / 2).reduced (3, 0);
    drawMeter (left, shownIn, "IN");
    drawMeter (m.reduced (3, 0), shownOut, "OUT");
}

void FoldEditor::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (56).reduced (20, 12);
    clip.setBounds (top.removeFromRight (96));
    top.removeFromRight (10);
    os.setBounds (top.removeFromRight (70));
    top.removeFromRight (10);
    shape.setBounds (top.removeFromRight (150));

    r.reduce (20, 18);
    meterArea = r.removeFromRight (44);
    r.removeFromRight (14);
    auto left = r.removeFromLeft (juce::jmin (260, r.getHeight()));
    curve.setBounds (left.withSizeKeepingCentre (left.getWidth(), left.getWidth()));
    r.removeFromLeft (16);

    auto row1 = r.removeFromTop (r.getHeight() / 2), row2 = r;
    auto place = [] (juce::Rectangle<int> row, std::initializer_list<Knob*> ks)
    {
        const int w = row.getWidth() / (int) ks.size();
        for (auto* k : ks) k->setBounds (row.removeFromLeft (w).reduced (4));
    };
    place (row1, { &drive, &bias, &sub });
    place (row2, { &tone, &mix, &out });
}

void FoldEditor::timerCallback()
{
    shownIn = juce::jmax (proc.peakIn.load(), shownIn * 0.85f);
    shownOut = juce::jmax (proc.peakOut.load(), shownOut * 0.85f);
    repaint (meterArea.expanded (2));
    curve.repaint();
}
