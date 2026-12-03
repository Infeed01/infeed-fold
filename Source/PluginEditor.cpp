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
    auto r = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (4.0f);
    const float size = juce::jmin (r.getWidth(), r.getHeight());
    r = r.withSizeKeepingCentre (size, size);
    const auto c = r.getCentre();
    const float rad = size * 0.5f, thick = juce::jmax (3.5f, size * 0.075f);
    const float ang = a0 + pos * (a1 - a0);

    juce::Path track; track.addCentredArc (c.x, c.y, rad - thick, rad - thick, 0.0f, a0, a1, true);
    g.setColour (ui::line); g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0 && std::abs (s.getMinimum() + s.getMaximum()) < 1e-6;
    const float from = bipolar ? (a0 + a1) * 0.5f : a0;
    juce::Path val; val.addCentredArc (c.x, c.y, rad - thick, rad - thick, 0.0f, juce::jmin (from, ang), juce::jmax (from, ang), true);
    g.setColour (s.isEnabled() ? ui::accent : ui::mute); g.strokePath (val, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float knobR = rad - thick * 2.4f;
    g.setColour (ui::panel.brighter (0.08f)); g.fillEllipse (c.x - knobR, c.y - knobR, knobR * 2, knobR * 2);
    g.setColour (ui::line.brighter (0.2f)); g.drawEllipse (c.x - knobR, c.y - knobR, knobR * 2, knobR * 2, 1.0f);
    juce::Path ptr; ptr.addRoundedRectangle (-1.5f, -knobR + 3.0f, 3.0f, knobR * 0.5f, 1.5f);
    g.setColour (ui::ink); g.fillPath (ptr, juce::AffineTransform::rotation (ang).translated (c.x, c.y));
}

void FoldLook::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<int> (0, 0, w, h).toFloat().reduced (0.5f);
    g.setColour (ui::panel.brighter (0.04f)); g.fillRoundedRectangle (r, 6.0f);
    g.setColour (box.hasKeyboardFocus (true) ? ui::accent : ui::line); g.drawRoundedRectangle (r, 6.0f, 1.0f);
    juce::Path arrow; const float ax = (float) w - 14.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (ui::mute); g.fillPath (arrow);
}

void FoldLook::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();
    g.setColour (on ? ui::accent : ui::panel.brighter (0.04f)); g.fillRoundedRectangle (r, 6.0f);
    g.setColour (on ? ui::accent : (over ? ui::mute : ui::line)); g.drawRoundedRectangle (r, 6.0f, 1.0f);
    g.setColour (on ? juce::Colours::white : ui::ink);
    g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
    g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
}

juce::Label* FoldLook::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (juce::Font (juce::FontOptions (13.0f)));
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

    auto v = [this] (const char* id) { return proc.apvts.getRawParameterValue (id)->load(); };
    const int mA = (int) v ("shape"), mB = (int) v ("shapeB");
    const bool useB = v ("stageB") > 0.5f;
    const float gA = juce::Decibels::decibelsToGain (v ("drive")), gB = juce::Decibels::decibelsToGain (v ("driveB"));
    const float bias = v ("bias"), cA = v ("charA"), cB = v ("charB"), mix = v ("mix") * 0.01f;

    auto chain = [&] (float x)
    {
        float y = fold::curve (mA, x * gA + bias, cA);
        if (useB) y = fold::curve (mB, y * gB, cB);
        return y;
    };
    const float off = chain (0.0f); // il blocco DC toglie l'offset

    juce::Path p; const int n = juce::jmax (64, (int) a.getWidth() * 3);
    for (int i = 0; i <= n; ++i)
    {
        const float x = -1.0f + 2.0f * (float) i / (float) n;
        float y = chain (x) - off;
        y = x + (y - x) * mix;
        const float px = a.getX() + (x + 1.0f) * 0.5f * a.getWidth();
        const float py = a.getCentreY() - juce::jlimit (-1.25f, 1.25f, y) * a.getHeight() * 0.4f;
        i == 0 ? p.startNewSubPath (px, py) : p.lineTo (px, py);
    }
    g.setColour (ui::accent.withAlpha (0.25f)); g.strokePath (p, juce::PathStrokeType (5.0f));
    g.setColour (ui::accent); g.strokePath (p, juce::PathStrokeType (1.8f));
    g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (12.0f)));
    juce::String t = fold::modelNames[juce::jlimit (0, fold::NumModels - 1, mA)];
    if (useB) t << " > " << fold::modelNames[juce::jlimit (0, fold::NumModels - 1, mB)];
    g.drawText (t, r.reduced (10.0f, 6.0f), juce::Justification::topLeft);
}

// ---------- editor della curva di drive ----------
void CurveEditor::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (ui::screen); g.fillRoundedRectangle (r, 8.0f);
    auto a = plot();
    const bool on = proc.apvts.getRawParameterValue ("curveOn")->load() > 0.5f;
    g.setColour (ui::line);
    for (int db : { -24, -12, 0, 12, 24 })
    {
        const float y = a.getCentreY() - (float) db / 24.0f * a.getHeight() * 0.5f;
        g.drawHorizontalLine ((int) y, a.getX(), a.getRight());
    }
    g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText ("+24 dB", a.withHeight (14.0f), juce::Justification::topRight);
    g.drawText ("-24 dB", a.withTrimmedTop (a.getHeight() - 14.0f), juce::Justification::bottomRight);
    g.drawText ("attacco", a.withTrimmedTop (a.getHeight() - 14.0f), juce::Justification::bottomLeft);

    const int n = FoldProcessor::curvePoints;
    juce::Path p, fill;
    for (int i = 0; i < n; ++i)
    {
        const float v = proc.apvts.getRawParameterValue ("c" + juce::String (i))->load();
        const float x = a.getX() + a.getWidth() * (float) i / (float) (n - 1);
        const float y = a.getCentreY() - v / 24.0f * a.getHeight() * 0.5f;
        if (i == 0) { p.startNewSubPath (x, y); fill.startNewSubPath (x, a.getCentreY()); }
        else p.lineTo (x, y);
        fill.lineTo (x, y);
    }
    fill.lineTo (a.getRight(), a.getCentreY()); fill.closeSubPath();
    const auto col = on ? ui::accent : ui::mute;
    g.setColour (col.withAlpha (0.18f)); g.fillPath (fill);
    g.setColour (col); g.strokePath (p, juce::PathStrokeType (2.0f));
    for (int i = 0; i < n; ++i)
    {
        const float v = proc.apvts.getRawParameterValue ("c" + juce::String (i))->load();
        const float x = a.getX() + a.getWidth() * (float) i / (float) (n - 1);
        const float y = a.getCentreY() - v / 24.0f * a.getHeight() * 0.5f;
        g.fillEllipse (x - 3.5f, y - 3.5f, 7.0f, 7.0f);
    }
    const float pos = proc.curvePos.load();
    if (pos >= 0.0f)
    {
        g.setColour (juce::Colour (0xff7fd3ff));
        const float x = a.getX() + pos * a.getWidth();
        g.drawVerticalLine ((int) x, a.getY(), a.getBottom());
    }
}
void CurveEditor::setFromMouse (juce::Point<float> pt)
{
    auto a = plot();
    const int n = FoldProcessor::curvePoints;
    const int idx = juce::jlimit (0, n - 1, juce::roundToInt ((pt.x - a.getX()) / a.getWidth() * (float) (n - 1)));
    const float v = juce::jlimit (-24.0f, 24.0f, (a.getCentreY() - pt.y) / (a.getHeight() * 0.5f) * 24.0f);
    auto setIdx = [&] (int i, float val)
    {
        auto* prm = proc.apvts.getParameter ("c" + juce::String (i));
        if (! touched[(size_t) i]) { prm->beginChangeGesture(); touched[(size_t) i] = true; }
        prm->setValueNotifyingHost (prm->convertTo0to1 (val));
    };
    if (lastIdx >= 0 && lastIdx != idx)
    {
        // riempie i punti saltati trascinando veloce
        const float v0 = proc.apvts.getRawParameterValue ("c" + juce::String (lastIdx))->load();
        const int step = idx > lastIdx ? 1 : -1;
        for (int i = lastIdx + step; i != idx; i += step)
            setIdx (i, v0 + (v - v0) * (float) (i - lastIdx) / (float) (idx - lastIdx));
    }
    setIdx (idx, v);
    lastIdx = idx;
    repaint();
}
void CurveEditor::mouseDown (const juce::MouseEvent& e) { lastIdx = -1; setFromMouse (e.position); }
void CurveEditor::mouseDrag (const juce::MouseEvent& e) { setFromMouse (e.position); }
void CurveEditor::mouseUp (const juce::MouseEvent&)
{
    for (int i = 0; i < FoldProcessor::curvePoints; ++i)
        if (touched[(size_t) i]) { proc.apvts.getParameter ("c" + juce::String (i))->endChangeGesture(); touched[(size_t) i] = false; }
    lastIdx = -1;
}
void CurveEditor::mouseDoubleClick (const juce::MouseEvent&)
{
    for (int i = 0; i < FoldProcessor::curvePoints; ++i)
    {
        auto* prm = proc.apvts.getParameter ("c" + juce::String (i));
        prm->beginChangeGesture(); prm->setValueNotifyingHost (prm->convertTo0to1 (0.0f)); prm->endChangeGesture();
    }
    repaint();
}

// ---------- manopola ----------
Knob::Knob (juce::AudioProcessorValueTreeState& s, const juce::String& id, const juce::String& title) : name (title)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 18);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (slider);
    att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s, id, slider);
    auto* prm = s.getParameter (id);
    slider.setDoubleClickReturnValue (true, prm->convertFrom0to1 (prm->getDefaultValue()));
}
void Knob::resized() { slider.setBounds (getLocalBounds().withTrimmedTop (16)); }
void Knob::paint (juce::Graphics& g)
{
    g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    g.drawText (name.toUpperCase(), getLocalBounds().removeFromTop (15), juce::Justification::centred);
}

// ---------- editor ----------
FoldEditor::FoldEditor (FoldProcessor& p)
    : AudioProcessorEditor (&p), proc (p), curve (p),
      driveA (p.apvts, "drive", "Drive"), charA (p.apvts, "charA", "Character"), bias (p.apvts, "bias", "Bias"),
      driveB (p.apvts, "driveB", "Drive"), charB (p.apvts, "charB", "Character"),
      transient (p.apvts, "transient", "Transient"), tail (p.apvts, "tail", "Tail Drive"),
      focusFreq (p.apvts, "focusFreq", "Focus"), focusGain (p.apvts, "focusGain", "Focus dB"), gate (p.apvts, "gate", "Gate"),
      sub (p.apvts, "sub", "Sub Keep"), subGain (p.apvts, "subGain", "Sub Level"), tone (p.apvts, "tone", "Tone"),
      mix (p.apvts, "mix", "Mix"), out (p.apvts, "out", "Output"),
      rLevel (p.apvts, "rumbleLevel", "Level"), rSize (p.apvts, "rumbleSize", "Size"), rDrive (p.apvts, "rumbleDrive", "Drive"),
      rTone (p.apvts, "rumbleTone", "Tone"), rDuck (p.apvts, "rumbleDuck", "Duck"),
      rPre (p.apvts, "rumblePre", "Pre-delay"), rBounce (p.apvts, "rumbleBounce", "Bounce"),
      qAmount (p.apvts, "resoAmount", "Amount"), qDecay (p.apvts, "resoDecay", "Decay"), qDamp (p.apvts, "resoDamp", "Damp"),
      cLen (p.apvts, "curveLen", "Length"), curveEd (p)
{
    setLookAndFeel (&look);
    for (auto* c : std::initializer_list<juce::Component*> { &curve, &driveA, &charA, &bias, &driveB, &charB, &transient, &tail,
                                                             &focusFreq, &focusGain, &gate, &sub, &subGain, &tone, &mix, &out,
                                                             &modelA, &modelB, &presetBox, &osBox, &clipBox, &stageB, &subMono, &autoGain })
        addAndMakeVisible (c);

    mainPage = { &driveA, &charA, &bias, &driveB, &charB, &transient, &tail, &focusFreq, &focusGain, &gate,
                 &sub, &subGain, &tone, &mix, &out, &modelA, &modelB, &stageB, &subMono };
    specialPage = { &rPre, &rBounce, &rType, &rPulse, &loadIR, &rLevel, &rSize, &rDrive, &rTone, &rDuck, &qAmount, &qDecay, &qDamp, &cLen, &curveEd,
                    &rSync, &qKey, &qOct, &qChord, &rumbleOn, &resoOn, &curveOn };
    for (auto* c : specialPage) addChildComponent (c);
    addAndMakeVisible (pageMain); addAndMakeVisible (pageSpecial);
    pageMain.setClickingTogglesState (false); pageSpecial.setClickingTogglesState (false);
    pageMain.onClick = [this] { showPage (0); }; pageSpecial.onClick = [this] { showPage (1); };
    rSync.addItemList ({ "Duck 1/16", "Duck 1/8", "Duck 1/4", "Duck 1/2" }, 1);
    { juce::StringArray t; for (auto* n : rumbleir::typeNames) t.add (n); rType.addItemList (t, 1); }
    rPulse.addItemList ({ "Pulse Off", "Pulse 1/8", "Pulse 1/16", "Pulse 1/16T", "Pulse 1/32" }, 1);
    loadIR.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Scegli una IR (WAV o AIFF)", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.wav;*.aif;*.aiff");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc) { auto f = fc.getResult(); if (f.existsAsFile()) { proc.loadUserIR (f); repaint(); } });
    };
    qKey.addItemList ({ "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 1);
    qOct.addItemList ({ "Ott 1", "Ott 2", "Ott 3", "Ott 4" }, 1);
    qChord.addItemList ({ "Root", "Root + 5th", "Root + Oct", "Minor", "Major" }, 1);
    for (auto [box, id] : std::initializer_list<std::pair<juce::ComboBox*, const char*>> { { &rType, "rumbleType" }, { &rPulse, "rumblePulse" }, { &rSync, "rumbleSync" }, { &qKey, "resoKey" }, { &qOct, "resoOct" }, { &qChord, "resoChord" } })
        extraCombo.push_back (std::make_unique<CA> (p.apvts, id, *box));
    for (auto [b, id] : std::initializer_list<std::pair<juce::ToggleButton*, const char*>> { { &rumbleOn, "rumbleOn" }, { &resoOn, "resoOn" }, { &curveOn, "curveOn" } })
        extraBtn.push_back (std::make_unique<BA> (p.apvts, id, *b));

    juce::StringArray models; for (auto* n : fold::modelNames) models.add (n);
    modelA.addItemList (models, 1); modelB.addItemList (models, 1);
    osBox.addItemList ({ "1x", "2x", "4x", "8x" }, 1);
    clipBox.addItemList ({ "Clip Off", "Clip Soft", "Clip Hard" }, 1);
    for (int i = 0; i < proc.getNumPrograms(); ++i) presetBox.addItem (proc.getProgramName (i), i + 1);
    presetBox.onChange = [this] { const int i = presetBox.getSelectedId() - 1; if (i >= 0 && i != proc.getCurrentProgram()) proc.setCurrentProgram (i); };

    modelAAtt = std::make_unique<CA> (p.apvts, "shape", modelA);
    modelBAtt = std::make_unique<CA> (p.apvts, "shapeB", modelB);
    osAtt = std::make_unique<CA> (p.apvts, "os", osBox);
    clipAtt = std::make_unique<CA> (p.apvts, "clipMode", clipBox);
    stageBAtt = std::make_unique<BA> (p.apvts, "stageB", stageB);
    subMonoAtt = std::make_unique<BA> (p.apvts, "subMono", subMono);
    autoGainAtt = std::make_unique<BA> (p.apvts, "autoGain", autoGain);

    shownProgram = proc.getCurrentProgram();
    presetBox.setSelectedId (shownProgram + 1, juce::dontSendNotification);
    osBox.setTooltip ("Oversampling: piu alto = meno aliasing, piu CPU");
    setSize (1060, 640);
    showPage (0);
    startTimerHz (30);
}

FoldEditor::~FoldEditor() { setLookAndFeel (nullptr); }

void FoldEditor::showPage (int pIdx)
{
    page = pIdx;
    for (auto* c : mainPage) c->setVisible (page == 0);
    for (auto* c : specialPage) c->setVisible (page == 1);
    pageMain.setColour (juce::TextButton::buttonColourId, page == 0 ? ui::ink : ui::panel);
    pageMain.setColour (juce::TextButton::textColourOffId, page == 0 ? ui::bg : ui::ink);
    pageSpecial.setColour (juce::TextButton::buttonColourId, page == 1 ? ui::ink : ui::panel);
    pageSpecial.setColour (juce::TextButton::textColourOffId, page == 1 ? ui::bg : ui::ink);
    repaint();
}

void FoldEditor::paint (juce::Graphics& g)
{
    g.fillAll (ui::bg);
    auto top = getLocalBounds().removeFromTop (56).reduced (20, 0);
    g.setFont (juce::Font (juce::FontOptions (24.0f, juce::Font::bold)));
    g.setColour (ui::ink); g.drawText ("INFEED", top, juce::Justification::centredLeft);
    const int w = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "INFEED ");
    g.setColour (ui::accent); g.drawText ("FOLD", top.withTrimmedLeft (w), juce::Justification::centredLeft);
    g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (12.0f)));
    g.drawText ("v3.1", top.withTrimmedLeft (w + 64), juce::Justification::centredLeft);
    g.setColour (ui::line); g.drawHorizontalLine (56, 0.0f, (float) getWidth());

    for (auto& s : sections)
    {
        if (s.page != page) continue;
        g.setColour (ui::panel); g.fillRoundedRectangle (s.area.toFloat(), 10.0f);
        g.setColour (ui::line); g.drawRoundedRectangle (s.area.toFloat().reduced (0.5f), 10.0f, 1.0f);
        g.setColour (ui::ink); g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
        g.drawText (s.title, s.area.reduced (12, 8).removeFromTop (18), juce::Justification::centredLeft);
    }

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
    drawMeter (m.removeFromLeft (m.getWidth() / 2).reduced (4, 0), shownIn, "IN");
    drawMeter (m.reduced (4, 0), shownOut, "OUT");

    // gate e auto gain
    auto info = infoArea;
    g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    const bool gateOn = proc.apvts.getRawParameterValue ("gate")->load() > -79.9f;
    auto led = info.removeFromTop (20);
    g.setColour (gateOn ? (proc.gateOpen.load() > 0.5f ? juce::Colour (0xff5fd08a) : ui::line) : ui::line.darker (0.3f));
    g.fillEllipse (led.removeFromLeft (14).toFloat().withSizeKeepingCentre (9.0f, 9.0f));
    g.setColour (ui::mute); g.drawText (gateOn ? "Gate" : "Gate off", led.withTrimmedLeft (4), juce::Justification::centredLeft);
    auto hitRow = info.removeFromTop (20);
    g.setColour (proc.hitFlash.load() > 0.3f ? juce::Colour (0xff7fd3ff) : ui::line);
    g.fillEllipse (hitRow.removeFromLeft (14).toFloat().withSizeKeepingCentre (9.0f, 9.0f));
    g.setColour (ui::mute); g.drawText ("Colpo", hitRow.withTrimmedLeft (4), juce::Justification::centredLeft);
    if (proc.apvts.getRawParameterValue ("autoGain")->load() > 0.5f)
    {
        const float ag = proc.autoGainDb.load();
        g.drawText ("Auto " + juce::String (ag > 0 ? "+" : "") + juce::String (ag, 1) + " dB", info.removeFromTop (20), juce::Justification::centredLeft);
    }
}

void FoldEditor::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (56).reduced (20, 12);
    autoGain.setBounds (top.removeFromRight (96)); top.removeFromRight (8);
    clipBox.setBounds (top.removeFromRight (110)); top.removeFromRight (8);
    osBox.setBounds (top.removeFromRight (66)); top.removeFromRight (16);
    presetBox.setBounds (top.removeFromRight (190));
    top.removeFromRight (16);
    pageSpecial.setBounds (top.removeFromRight (96));
    pageMain.setBounds (top.removeFromRight (104));

    r.reduce (16, 14);
    sections.clear();

    // colonna sinistra: curva, meter
    auto left = r.removeFromLeft (250);
    r.removeFromLeft (12);
    curve.setBounds (left.removeFromTop (250));
    left.removeFromTop (12);
    meterArea = left.removeFromLeft (70);
    left.removeFromLeft (12);
    infoArea = left.removeFromTop (80);

    auto knobs = [] (juce::Rectangle<int> row, std::initializer_list<juce::Component*> ks)
    {
        const int w = row.getWidth() / (int) ks.size();
        for (auto* k : ks) k->setBounds (row.removeFromLeft (w).reduced (3, 0));
    };
    const int gap = 10, rowH = (r.getHeight() - 2 * gap) / 3;
    const auto specialArea = r;

    // riga 1: stadio A | stadio B
    auto row1 = r.removeFromTop (rowH); r.removeFromTop (gap);
    auto aArea = row1.removeFromLeft (row1.getWidth() * 3 / 5 - gap / 2); row1.removeFromLeft (gap);
    auto bArea = row1;
    sections.push_back ({ "Stadio A", aArea, 0 });
    sections.push_back ({ "", bArea, 0 });
    {
        auto in = aArea.reduced (10, 8); auto head = in.removeFromTop (22);
        modelA.setBounds (head.removeFromRight (150)); in.removeFromTop (4);
        knobs (in, { &driveA, &charA, &bias });
        auto inB = bArea.reduced (10, 8); auto headB = inB.removeFromTop (22);
        stageB.setBounds (headB.removeFromLeft (90)); modelB.setBounds (headB.removeFromRight (130)); inB.removeFromTop (4);
        knobs (inB, { &driveB, &charB });
    }

    // riga 2: prima della distorsione
    auto row2 = r.removeFromTop (rowH); r.removeFromTop (gap);
    sections.push_back ({ "Prima della distorsione", row2, 0 });
    { auto in = row2.reduced (10, 8); in.removeFromTop (26); knobs (in, { &transient, &tail, &focusFreq, &focusGain, &gate }); }

    // riga 3: sub e uscita
    auto row3 = r;
    sections.push_back ({ "Sub e uscita", row3, 0 });
    {
        auto in = row3.reduced (10, 8); auto head = in.removeFromTop (22);
        subMono.setBounds (head.removeFromRight (90)); in.removeFromTop (4);
        knobs (in, { &sub, &subGain, &tone, &mix, &out });
    }

    // ---- pagina Speciali (stessa area)
    {
        auto area = specialArea;
        auto s1 = area.removeFromTop (rowH); area.removeFromTop (gap);
        auto s2 = area.removeFromTop (rowH); area.removeFromTop (gap);
        auto s3 = area;
        sections.push_back ({ "", s1, 1 }); sections.push_back ({ "", s2, 1 }); sections.push_back ({ "", s3, 1 });

        auto in1 = s1.reduced (10, 8); auto h1 = in1.removeFromTop (22);
        rumbleOn.setBounds (h1.removeFromLeft (130)); h1.removeFromLeft (8);
        rType.setBounds (h1.removeFromLeft (140)); h1.removeFromLeft (6);
        loadIR.setBounds (h1.removeFromLeft (96));
        rPulse.setBounds (h1.removeFromRight (116)); h1.removeFromRight (6);
        rSync.setBounds (h1.removeFromRight (106)); in1.removeFromTop (4);
        knobs (in1, { &rLevel, &rSize, &rPre, &rDrive, &rTone, &rDuck, &rBounce });

        auto in2 = s2.reduced (10, 8); auto h2 = in2.removeFromTop (22);
        resoOn.setBounds (h2.removeFromLeft (170));
        qChord.setBounds (h2.removeFromRight (120)); h2.removeFromRight (8);
        qOct.setBounds (h2.removeFromRight (80)); h2.removeFromRight (8);
        qKey.setBounds (h2.removeFromRight (64)); in2.removeFromTop (4);
        knobs (in2.withTrimmedRight (in2.getWidth() / 4), { &qAmount, &qDecay, &qDamp });

        auto in3 = s3.reduced (10, 8); auto h3 = in3.removeFromTop (22);
        curveOn.setBounds (h3.removeFromLeft (140)); in3.removeFromTop (4);
        cLen.setBounds (in3.removeFromRight (110));
        in3.removeFromRight (8);
        curveEd.setBounds (in3);
    }
}

void FoldEditor::timerCallback()
{
    shownIn = juce::jmax (proc.peakIn.load(), shownIn * 0.85f);
    shownOut = juce::jmax (proc.peakOut.load(), shownOut * 0.85f);
    const bool b = stageB.getToggleState();
    driveB.slider.setEnabled (b); charB.slider.setEnabled (b); modelB.setEnabled (b);
    if (proc.getCurrentProgram() != shownProgram)
    {
        shownProgram = proc.getCurrentProgram();
        presetBox.setSelectedId (shownProgram + 1, juce::dontSendNotification);
    }
    proc.hitFlash.store (proc.hitFlash.load() * 0.75f);
    if (page == 1) curveEd.repaint();
    {
        const bool user = (int) proc.apvts.getRawParameterValue ("rumbleType")->load() == rumbleir::userType;
        const auto nm = proc.getUserIRName();
        const juce::String txt = user && nm.isNotEmpty() ? nm : "Carica IR...";
        if (loadIR.getButtonText() != txt) { loadIR.setButtonText (txt); loadIR.setTooltip (nm); }
    }
    repaint (meterArea.expanded (2));
    repaint (infoArea);
    curve.repaint();
}
