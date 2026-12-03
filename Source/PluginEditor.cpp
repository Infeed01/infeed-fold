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

// ---------- editor della curva (stile LFO) ----------
juce::Point<float> CurveEditor::toScreen (float x, float y) const
{
    auto a = plot();
    return { a.getX() + x * a.getWidth(), a.getCentreY() - y * a.getHeight() * 0.5f };
}
juce::Point<float> CurveEditor::fromScreen (juce::Point<float> p) const
{
    auto a = plot();
    return { juce::jlimit (0.0f, 1.0f, (p.x - a.getX()) / a.getWidth()), juce::jlimit (-1.0f, 1.0f, (a.getCentreY() - p.y) / (a.getHeight() * 0.5f)) };
}
juce::Point<float> CurveEditor::handlePos (size_t i) const
{
    const auto& n0 = nodes[i]; const auto& n1 = nodes[i + 1];
    const float xm = 0.5f * (n0.x + n1.x);
    return toScreen (xm, n0.y + (n1.y - n0.y) * curve::bend (0.5f, n0.t));
}
int CurveEditor::nodeAt (juce::Point<float> p) const
{
    for (int i = (int) nodes.size() - 1; i >= 0; --i)
        if (toScreen (nodes[(size_t) i].x, nodes[(size_t) i].y).getDistanceFrom (p) < 9.0f) return i;
    return -1;
}
int CurveEditor::handleAt (juce::Point<float> p) const
{
    for (size_t i = 0; i + 1 < nodes.size(); ++i)
    {
        if (nodes[i + 1].x - nodes[i].x < 0.01f) continue;
        if (handlePos (i).getDistanceFrom (p) < 8.0f) return (int) i;
    }
    return -1;
}
float CurveEditor::snapX (float x, bool fine) const { return (snap && ! fine) ? std::round (x * (float) gridX) / (float) gridX : x; }
float CurveEditor::snapY (float y, bool fine) const { return (snap && ! fine) ? std::round (y * 8.0f) / 8.0f : y; }

void CurveEditor::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (ui::screen); g.fillRoundedRectangle (r, 10.0f);
    auto a = plot();
    const bool on = proc.apvts.getRawParameterValue ("curveOn")->load() > 0.5f;
    const auto col = on ? ui::accent : ui::mute;

    // griglia
    for (int i = 0; i <= gridX; ++i)
    {
        const float x = a.getX() + a.getWidth() * (float) i / (float) gridX;
        const bool strong = (i * 4) % gridX == 0;
        g.setColour (strong ? ui::line.brighter (0.25f) : ui::line);
        g.drawVerticalLine ((int) x, a.getY(), a.getBottom());
    }
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    for (int k = -4; k <= 4; ++k)
    {
        const float yv = (float) k / 4.0f;
        const float y = a.getCentreY() - yv * a.getHeight() * 0.5f;
        g.setColour (k == 0 ? ui::line.brighter (0.4f) : ui::line);
        g.drawHorizontalLine ((int) y, a.getX(), a.getRight());
        if (k % 2 == 0 && valueText)
        {
            g.setColour (ui::mute);
            g.drawText (valueText (yv), juce::Rectangle<float> (0.0f, y - 7.0f, a.getX() - 6.0f, 14.0f), juce::Justification::centredRight);
        }
    }
    if (timeText)
    {
        g.setColour (ui::mute);
        for (int i = 0; i <= 4; ++i)
        {
            const float x = a.getX() + a.getWidth() * (float) i / 4.0f;
            g.drawText (timeText ((float) i / 4.0f), juce::Rectangle<float> (x - 40.0f, a.getBottom() + 2.0f, 80.0f, 14.0f),
                        i == 0 ? juce::Justification::centredLeft : i == 4 ? juce::Justification::centredRight : juce::Justification::centred);
        }
    }

    // curva
    juce::Path p, fill;
    const int steps = juce::jmax (100, (int) a.getWidth());
    for (int i = 0; i <= steps; ++i)
    {
        const float x = (float) i / (float) steps;
        const auto pt = toScreen (x, curve::eval (nodes, x));
        if (i == 0) { p.startNewSubPath (pt); fill.startNewSubPath (pt.x, a.getCentreY()); }
        else p.lineTo (pt);
        fill.lineTo (pt);
    }
    fill.lineTo (a.getRight(), a.getCentreY()); fill.closeSubPath();
    g.setGradientFill (juce::ColourGradient (col.withAlpha (0.35f), 0, a.getY(), col.withAlpha (0.05f), 0, a.getCentreY(), false));
    g.fillPath (fill);
    g.setColour (col); g.strokePath (p, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // maniglie di curvatura e nodi
    if (! pencil)
    {
        for (size_t i = 0; i + 1 < nodes.size(); ++i)
        {
            if (nodes[i + 1].x - nodes[i].x < 0.01f) continue;
            const auto h = handlePos (i);
            const bool hot = (int) i == hoverHandle || (int) i == dragHandle;   // solo confronto, nessun accesso
            g.setColour (hot ? ui::ink : ui::mute.withAlpha (0.8f));
            g.drawEllipse (h.x - 4.0f, h.y - 4.0f, 8.0f, 8.0f, 1.5f);
        }
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const auto c = toScreen (nodes[i].x, nodes[i].y);
            const bool hot = (int) i == hoverNode || (int) i == dragNode;
            g.setColour (ui::screen); g.fillEllipse (c.x - 6.0f, c.y - 6.0f, 12.0f, 12.0f);
            g.setColour (hot ? ui::accent : ui::ink); g.drawEllipse (c.x - 6.0f, c.y - 6.0f, 12.0f, 12.0f, 2.0f);
            if (hot) g.fillEllipse (c.x - 3.0f, c.y - 3.0f, 6.0f, 6.0f);
        }
    }

    // posizione del colpo
    const float pos = proc.curvePos.load();
    if (pos >= 0.0f)
    {
        const auto c = toScreen (pos, curve::eval (nodes, pos));
        g.setColour (juce::Colour (0xff7fd3ff));
        g.drawVerticalLine ((int) c.x, a.getY(), a.getBottom());
        g.fillEllipse (c.x - 4.0f, c.y - 4.0f, 8.0f, 8.0f);
    }

    // lettura valore sotto il mouse
    if (! hover.isOrigin() && timeText && valueText)
    {
        juce::Point<float> v;
        if (validNode (dragNode)) v = { nodes[(size_t) dragNode].x, nodes[(size_t) dragNode].y };
        else { const auto m = fromScreen (hover); v = { m.x, curve::eval (nodes, m.x) }; }
        const juce::String t = timeText (v.x) + "   " + valueText (v.y);
        g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
        const float tw = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), t) + 14.0f;
        juce::Rectangle<float> box (a.getRight() - tw, a.getY() + 4.0f, tw, 20.0f);
        g.setColour (ui::bg.withAlpha (0.85f)); g.fillRoundedRectangle (box, 4.0f);
        g.setColour (ui::ink); g.drawText (t, box, juce::Justification::centred);
    }
    if (nodes.size() == 2 && nodes[0].y == 0.0f && nodes[1].y == 0.0f && ! pencil)
    {
        g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (13.0f)));
        g.drawText ("Clicca per aggiungere punti, trascinali. Trascina i cerchietti piccoli per curvare. Doppio click su un punto per toglierlo.",
                    a.reduced (20.0f).withTrimmedTop (a.getHeight() * 0.6f), juce::Justification::centredTop, true);
    }
}

void CurveEditor::paintAt (juce::Point<float> pt, bool fine)
{
    // matita: disegna gradini sulla griglia
    const auto m = fromScreen (pt);
    std::vector<float> cells ((size_t) gridX);
    for (int i = 0; i < gridX; ++i) cells[(size_t) i] = curve::eval (nodes, ((float) i + 0.5f) / (float) gridX);
    const int c = juce::jlimit (0, gridX - 1, (int) (m.x * (float) gridX));
    cells[(size_t) c] = snapY (m.y, fine);
    std::vector<curve::Node> n;
    const float eps = 0.0005f;
    for (int i = 0; i < gridX; ++i)
    {
        const float x0 = (float) i / (float) gridX, x1 = (float) (i + 1) / (float) gridX;
        n.push_back ({ x0, cells[(size_t) i], 0 });
        n.push_back ({ i == gridX - 1 ? 1.0f : x1 - eps, cells[(size_t) i], 0 });
    }
    nodes = n;
    commit();
}

void CurveEditor::mouseDown (const juce::MouseEvent& e)
{
    const bool fine = e.mods.isShiftDown() || e.mods.isCommandDown();
    dragging = true;
    if (pencil) { paintAt (e.position, fine); return; }
    dragNode = nodeAt (e.position); dragHandle = -1;
    if (dragNode >= 0 && e.mods.isPopupMenu())
    {
        if (dragNode > 0 && dragNode < (int) nodes.size() - 1) { nodes.erase (nodes.begin() + dragNode); commit(); }
        resetIdx(); return;
    }
    if (dragNode < 0)
    {
        dragHandle = handleAt (e.position);
        if (dragHandle >= 0) { handleStartT = nodes[(size_t) dragHandle].t; handleStartY = e.position.y; return; }
        // nuovo punto
        const auto m = fromScreen (e.position);
        const float x = juce::jlimit (0.001f, 0.999f, snapX (m.x, fine)), y = snapY (m.y, fine);
        auto it = std::upper_bound (nodes.begin(), nodes.end(), x, [] (float v, const curve::Node& n) { return v < n.x; });
        const float tPrev = it != nodes.begin() ? std::prev (it)->t : 0.0f;
        dragNode = (int) std::distance (nodes.begin(), nodes.insert (it, { x, y, tPrev }));
        commit();
    }
}

void CurveEditor::mouseDrag (const juce::MouseEvent& e)
{
    const bool fine = e.mods.isShiftDown() || e.mods.isCommandDown();
    hover = e.position;
    if (pencil) { paintAt (e.position, fine); return; }
    if (! validSeg (dragHandle)) dragHandle = -1;
    if (! validNode (dragNode)) dragNode = -1;
    if (dragHandle >= 0)
    {
        const auto& n0 = nodes[(size_t) dragHandle]; const auto& n1 = nodes[(size_t) dragHandle + 1];
        const float dir = n1.y >= n0.y ? 1.0f : -1.0f;
        const float dy = (e.position.y - handleStartY) / (fine ? 400.0f : 120.0f);
        nodes[(size_t) dragHandle].t = juce::jlimit (-1.0f, 1.0f, handleStartT + dy * dir);
        commit(); return;
    }
    if (dragNode >= 0)
    {
        auto m = fromScreen (e.position);
        auto& n = nodes[(size_t) dragNode];
        const bool first = dragNode == 0, last = dragNode == (int) nodes.size() - 1;
        if (! first && ! last)
        {
            const float lo = nodes[(size_t) dragNode - 1].x + 0.001f, hi = nodes[(size_t) dragNode + 1].x - 0.001f;
            n.x = juce::jlimit (lo, hi, snapX (m.x, fine));
        }
        n.y = snapY (m.y, fine);
        commit();
    }
}

void CurveEditor::mouseUp (const juce::MouseEvent&) { dragging = false; dragNode = dragHandle = -1; repaint(); }

void CurveEditor::mouseMove (const juce::MouseEvent& e)
{
    hover = e.position;
    hoverNode = pencil ? -1 : nodeAt (e.position);
    hoverHandle = (pencil || hoverNode >= 0) ? -1 : handleAt (e.position);
    setMouseCursor (pencil ? juce::MouseCursor::CrosshairCursor : (hoverNode >= 0 || hoverHandle >= 0) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void CurveEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (pencil) return;
    const int n = nodeAt (e.position);
    if (n > 0 && n < (int) nodes.size() - 1) { nodes.erase (nodes.begin() + n); resetIdx(); commit(); return; }
    const int h = handleAt (e.position);
    if (validSeg (h)) { nodes[(size_t) h].t = 0.0f; resetIdx(); commit(); }
}

// ---------- vista envelope / LFO ----------
void ModView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (ui::screen); g.fillRoundedRectangle (r, 8.0f);
    auto a = r.reduced (12.0f, 12.0f);
    auto v = [this] (const char* id) { return proc.apvts.getRawParameterValue (id)->load(); };
    const bool on = v (lfo ? "lfoOn" : "envOn") > 0.5f;
    const auto col = on ? ui::accent : ui::mute;
    g.setColour (ui::line); g.drawHorizontalLine ((int) (lfo ? a.getCentreY() : a.getBottom()), a.getX(), a.getRight());
    juce::Path p;
    if (lfo)
    {
        mod::Lfo tmp; const int shape = (int) v ("lfoShape"); const float ph0 = v ("lfoPhase") / 360.0f;
        for (int i = 0; i <= 200; ++i)
        {
            const float x = (float) i / 200.0f;
            const float y = tmp.shapeAt (shape, (double) (x * 2.0f + ph0));   // due cicli
            const float px = a.getX() + x * a.getWidth(), py = a.getCentreY() - y * a.getHeight() * 0.45f;
            i == 0 ? p.startNewSubPath (px, py) : p.lineTo (px, py);
        }
        g.setColour (col); g.strokePath (p, juce::PathStrokeType (2.0f));
        if (on)
        {
            const float lv = proc.lfoView.load();
            g.setColour (juce::Colour (0xff7fd3ff));
            g.fillEllipse (a.getRight() + 2.0f, a.getCentreY() - lv * a.getHeight() * 0.45f - 5.0f, 10.0f, 10.0f);
        }
    }
    else
    {
        // disegno AHDS in scala di tempo (fino a 800 ms o più se serve)
        const float att = v ("envAtt"), hold = v ("envHold"), dec = v ("envDec"), sus = v ("envSus") * 0.01f;
        const float total = juce::jmax (300.0f, (att + hold + dec) * 1.25f);
        auto X = [&] (float ms) { return a.getX() + ms / total * a.getWidth(); };
        auto Y = [&] (float val) { return a.getBottom() - val * a.getHeight(); };
        p.startNewSubPath (X (0), Y (0));
        p.lineTo (X (att), Y (1)); p.lineTo (X (att + hold), Y (1));
        for (int i = 1; i <= 60; ++i) { const float t = dec * (float) i / 60.0f; p.lineTo (X (att + hold + t), Y (sus + (1 - sus) * std::pow (0.001f, t / dec))); }
        p.lineTo (a.getRight(), Y (sus));
        juce::Path f (p); f.lineTo (a.getRight(), a.getBottom()); f.lineTo (a.getX(), a.getBottom()); f.closeSubPath();
        g.setColour (col.withAlpha (0.15f)); g.fillPath (f);
        g.setColour (col); g.strokePath (p, juce::PathStrokeType (2.0f));
        g.setColour (ui::mute); g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText (juce::String (juce::roundToInt (total)) + " ms", a.withTrimmedTop (a.getHeight() - 14.0f), juce::Justification::bottomRight);
        if (on)
        {
            const float ev = proc.envView.load();
            g.setColour (juce::Colour (0xff7fd3ff));
            g.fillEllipse (a.getRight() + 2.0f, Y (ev) - 5.0f, 10.0f, 10.0f);
        }
    }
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
      sub (p.apvts, "sub", "Sub Keep"), subGain (p.apvts, "subGain", "Sub Level"), highGain (p.apvts, "highGain", "High Level"), tone (p.apvts, "tone", "Tone"),
      mix (p.apvts, "mix", "Mix"), out (p.apvts, "out", "Output"),
      rLevel (p.apvts, "rumbleLevel", "Level"), rSize (p.apvts, "rumbleSize", "Size"), rDrive (p.apvts, "rumbleDrive", "Drive"),
      rTone (p.apvts, "rumbleTone", "Tone"), rDuck (p.apvts, "rumbleDuck", "Duck"),
      rPre (p.apvts, "rumblePre", "Pre-delay"), rBounce (p.apvts, "rumbleBounce", "Bounce"),
      qAmount (p.apvts, "resoAmount", "Amount"), qDecay (p.apvts, "resoDecay", "Decay"), qDamp (p.apvts, "resoDamp", "Damp"),
      cLen (p.apvts, "curveLen", "Length"), cDepth (p.apvts, "curveDepth", "Depth"),
      eAtt (p.apvts, "envAtt", "Attack"), eHold (p.apvts, "envHold", "Hold"), eDec (p.apvts, "envDec", "Decay"), eSus (p.apvts, "envSus", "Sustain"),
      eDepth (p.apvts, "envDepth", "Depth"), lRate (p.apvts, "lfoRate", "Rate"), lPhase (p.apvts, "lfoPhase", "Phase"), lDepth (p.apvts, "lfoDepth", "Depth"),
      envView (p, false), lfoView (p, true), curveEd (p)
{
    setLookAndFeel (&look);
    for (auto* c : std::initializer_list<juce::Component*> { &curve, &driveA, &charA, &bias, &driveB, &charB, &transient, &tail,
                                                             &focusFreq, &focusGain, &gate, &sub, &subGain, &tone, &mix, &out,
                                                             &modelA, &modelB, &presetBox, &osBox, &clipBox, &stageB, &subMono, &autoGain })
        addAndMakeVisible (c);

    mainPage = { &driveA, &charA, &bias, &driveB, &charB, &transient, &tail, &focusFreq, &focusGain, &gate,
                 &sub, &subGain, &highGain, &tone, &mix, &out, &modelA, &modelB, &stageB, &subMono, &swapAB };
    for (auto* c : std::initializer_list<juce::Component*> { &highGain, &swapAB }) addAndMakeVisible (c);
    modPage = { &envOn, &lfoOn, &eDest, &lDest, &lShape, &lSync, &lRetrig, &eAtt, &eHold, &eDec, &eSus, &eDepth, &lRate, &lPhase, &lDepth, &envView, &lfoView };
    for (auto* c : modPage) addChildComponent (c);
    addAndMakeVisible (pageMod); addAndMakeVisible (bypassBtn);
    pageMod.onClick = [this] { showPage (3); };
    {
        juce::StringArray d; for (auto* n : mod::destNames) d.add (n);
        eDest.addItemList (d, 1); lDest.addItemList (d, 1);
        juce::StringArray sh; for (auto* n : mod::lfoShapeNames) sh.add (n); lShape.addItemList (sh, 1);
        juce::StringArray sy; for (auto* n : mod::lfoSyncNames) sy.add (n); lSync.addItemList (sy, 1);
    }
    specialPage = { &rPre, &rBounce, &rType, &rPulse, &loadIR, &rLevel, &rSize, &rDrive, &rTone, &rDuck, &qAmount, &qDecay, &qDamp,
                    &rSync, &qKey, &qOct, &qChord, &rumbleOn, &resoOn };
    curvePage = { &curveEd, &curveOn, &cLen, &cDepth, &cDest, &cSync, &cShape, &cGrid, &cSnap, &cPencil, &cInvert, &cMirror, &cClear };
    for (auto* c : specialPage) addChildComponent (c);
    for (auto* c : curvePage) addChildComponent (c);
    addAndMakeVisible (pageMain); addAndMakeVisible (pageSpecial); addAndMakeVisible (pageCurve);
    pageMain.onClick = [this] { showPage (0); }; pageSpecial.onClick = [this] { showPage (1); }; pageCurve.onClick = [this] { showPage (2); };

    // ---- controlli della curva
    { juce::StringArray d; for (auto* n : mod::destNames) d.add (n); cDest.addItemList (d, 1); }
    cSync.addItemList ({ "Libera (ms)", "1/16", "1/8", "1/4", "1/2", "1 battuta" }, 1);
    { juce::StringArray sh; for (auto* n : curve::shapeNames) sh.add (n); cShape.addItemList (sh, 1); }
    cShape.setTextWhenNothingSelected ("Forme pronte...");
    cShape.onChange = [this] { const int i = cShape.getSelectedId() - 1; if (i >= 0) { curveEd.setNodes (curve::shape (i)); cShape.setSelectedId (0, juce::dontSendNotification); } };
    cGrid.addItem ("Griglia 4", 4); cGrid.addItem ("Griglia 8", 8); cGrid.addItem ("Griglia 16", 16); cGrid.addItem ("Griglia 32", 32);
    cGrid.setSelectedId (8, juce::dontSendNotification);
    cGrid.onChange = [this] { curveEd.gridX = juce::jmax (1, cGrid.getSelectedId()); curveEd.repaint(); };
    cSnap.setToggleState (true, juce::dontSendNotification);
    cSnap.onClick = [this] { curveEd.snap = cSnap.getToggleState(); };
    cPencil.onClick = [this] { curveEd.pencil = cPencil.getToggleState(); curveEd.repaint(); };
    cInvert.onClick = [this] { auto n = curveEd.getNodes(); for (auto& x : n) x.y = -x.y; curveEd.setNodes (n); };
    cMirror.onClick = [this]
    {
        auto n = curveEd.getNodes(); std::vector<curve::Node> m;
        for (int i = (int) n.size() - 1; i >= 0; --i)
            m.push_back ({ 1.0f - n[(size_t) i].x, n[(size_t) i].y, i > 0 ? -n[(size_t) i - 1].t : 0.0f });
        curveEd.setNodes (m);
    };
    cClear.onClick = [this] { curveEd.setNodes (curve::flat()); };
    extraCombo.push_back (std::make_unique<CA> (p.apvts, "curveDest", cDest));
    for (auto [box, id] : std::initializer_list<std::pair<juce::ComboBox*, const char*>> { { &eDest, "envDest" }, { &lDest, "lfoDest" }, { &lShape, "lfoShape" }, { &lSync, "lfoSync" } })
        extraCombo.push_back (std::make_unique<CA> (p.apvts, id, *box));
    for (auto [b, id] : std::initializer_list<std::pair<juce::ToggleButton*, const char*>> { { &envOn, "envOn" }, { &lfoOn, "lfoOn" }, { &lRetrig, "lfoRetrig" }, { &swapAB, "swapStages" }, { &bypassBtn, "bypass" } })
        extraBtn.push_back (std::make_unique<BA> (p.apvts, id, *b));
    extraCombo.push_back (std::make_unique<CA> (p.apvts, "curveSync", cSync));
    auto pv = [this] (const char* id) { return proc.apvts.getRawParameterValue (id)->load(); };
    curveEd.valueText = [pv] (float y)
    {
        const float v = y * pv ("curveDepth") * 0.01f;
        const int d = (int) pv ("curveDest");
        const juce::String sign = v > 0.0005f ? "+" : "";
        if (d == 0 || d == 3) return sign + juce::String (v * 24.0f, 1) + " dB";
        if (d == 5) return sign + juce::String (v * 4.0f, 1) + " ott";
        return sign + juce::String (juce::roundToInt (v * 100.0f)) + " %";
    };
    curveEd.timeText = [this, pv] (float x)
    {
        const int sy = (int) pv ("curveSync");
        static const float beats[] = { 0.0f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };
        if (sy == 0) return juce::String (juce::roundToInt (x * pv ("curveLen"))) + " ms";
        return juce::String (x * beats[sy] * 4.0f, 2) + " step";
        juce::ignoreUnused (this);
    };
    curveEd.reload();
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
    setSize (1220, 680);
    showPage (0);
    startTimerHz (30);
}

FoldEditor::~FoldEditor() { setLookAndFeel (nullptr); }

void FoldEditor::showPage (int pIdx)
{
    page = pIdx;
    for (auto* c : mainPage) c->setVisible (page == 0);
    for (auto* c : specialPage) c->setVisible (page == 1);
    for (auto* c : curvePage) c->setVisible (page == 2);
    for (auto* c : modPage) c->setVisible (page == 3);
    int i = 0;
    for (auto* b : { &pageMain, &pageSpecial, &pageCurve, &pageMod })
    {
        b->setColour (juce::TextButton::buttonColourId, page == i ? ui::ink : ui::panel);
        b->setColour (juce::TextButton::textColourOffId, page == i ? ui::bg : ui::ink);
        ++i;
    }
    if (page == 2) curveEd.reload();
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
    g.drawText ("v3.3", top.withTrimmedLeft (w + 64), juce::Justification::centredLeft);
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
    bypassBtn.setBounds (top.removeFromRight (80)); top.removeFromRight (8);
    autoGain.setBounds (top.removeFromRight (96)); top.removeFromRight (8);
    clipBox.setBounds (top.removeFromRight (110)); top.removeFromRight (8);
    osBox.setBounds (top.removeFromRight (66)); top.removeFromRight (16);
    presetBox.setBounds (top.removeFromRight (190));
    top.removeFromRight (16);
    pageMod.setBounds (top.removeFromRight (112));
    pageCurve.setBounds (top.removeFromRight (70));
    pageSpecial.setBounds (top.removeFromRight (92));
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
        stageB.setBounds (headB.removeFromLeft (84)); headB.removeFromLeft (6);
        swapAB.setBounds (headB.removeFromLeft (104));
        modelB.setBounds (headB.removeFromRight (120)); inB.removeFromTop (4);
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
        knobs (in, { &sub, &subGain, &highGain, &tone, &mix, &out });
    }

    // ---- pagina Speciali (stessa area)
    {
        auto area = specialArea;
        auto s1 = area.removeFromTop ((area.getHeight() - gap) / 2); area.removeFromTop (gap);
        auto s2 = area;
        sections.push_back ({ "", s1, 1 }); sections.push_back ({ "", s2, 1 });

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

    }

    // ---- pagina Drive sul colpo
    {
        auto area = specialArea;
        sections.push_back ({ "", area, 2 });
        auto in = area.reduced (12, 10);
        auto h1 = in.removeFromTop (26);
        curveOn.setBounds (h1.removeFromLeft (150)); h1.removeFromLeft (14);
        cDest.setBounds (h1.removeFromLeft (140)); h1.removeFromLeft (8);
        cSync.setBounds (h1.removeFromLeft (120));
        cClear.setBounds (h1.removeFromRight (80)); h1.removeFromRight (6);
        cMirror.setBounds (h1.removeFromRight (86)); h1.removeFromRight (6);
        cInvert.setBounds (h1.removeFromRight (80));
        in.removeFromTop (8);
        auto h2 = in.removeFromTop (26);
        cShape.setBounds (h2.removeFromLeft (190)); h2.removeFromLeft (8);
        cGrid.setBounds (h2.removeFromLeft (110)); h2.removeFromLeft (8);
        cSnap.setBounds (h2.removeFromLeft (70)); h2.removeFromLeft (6);
        cPencil.setBounds (h2.removeFromLeft (80));
        in.removeFromTop (10);
        auto side = in.removeFromRight (110);
        in.removeFromRight (10);
        cDepth.setBounds (side.removeFromTop (side.getHeight() / 2).reduced (0, 6));
        cLen.setBounds (side.reduced (0, 6));
        curveEd.setBounds (in);
    }

    // ---- pagina Modulazione: Envelope | LFO
    {
        auto area = specialArea;
        auto left = area.removeFromLeft ((area.getWidth() - gap) / 2); area.removeFromLeft (gap);
        auto right = area;
        sections.push_back ({ "", left, 3 }); sections.push_back ({ "", right, 3 });

        auto in = left.reduced (12, 10); auto h = in.removeFromTop (26);
        envOn.setBounds (h.removeFromLeft (110)); eDest.setBounds (h.removeFromRight (140));
        in.removeFromTop (10);
        envView.setBounds (in.removeFromTop (juce::jmin (220, in.getHeight() / 2)).withTrimmedRight (14));
        in.removeFromTop (10);
        auto row1 = in.removeFromTop (in.getHeight() / 2), row2 = in;
        knobs (row1, { &eAtt, &eHold, &eDec });
        knobs (row2.withTrimmedRight (row2.getWidth() / 3), { &eSus, &eDepth });

        auto inL = right.reduced (12, 10); auto hl = inL.removeFromTop (26);
        lfoOn.setBounds (hl.removeFromLeft (80)); lDest.setBounds (hl.removeFromRight (140));
        inL.removeFromTop (8);
        auto hl2 = inL.removeFromTop (26);
        lShape.setBounds (hl2.removeFromLeft (120)); hl2.removeFromLeft (8);
        lSync.setBounds (hl2.removeFromLeft (130)); hl2.removeFromLeft (8);
        lRetrig.setBounds (hl2.removeFromLeft (150));
        inL.removeFromTop (10);
        lfoView.setBounds (inL.removeFromTop (juce::jmin (186, inL.getHeight() / 2)).withTrimmedRight (14));
        inL.removeFromTop (10);
        knobs (inL, { &lRate, &lPhase, &lDepth });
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
        curveEd.reload();
    }
    proc.hitFlash.store (proc.hitFlash.load() * 0.75f);
    if (page == 3)
    {
        envView.repaint(); lfoView.repaint();
        lRate.slider.setEnabled ((int) proc.apvts.getRawParameterValue ("lfoSync")->load() == 0);
    }
    swapAB.setEnabled (b);
    if (page == 2)
    {
        const int v = proc.curveVersion.load();
        if (v != shownCurveVersion && ! curveEd.isDragging()) { shownCurveVersion = v; curveEd.reload(); }
        curveEd.repaint();
        cLen.slider.setEnabled ((int) proc.apvts.getRawParameterValue ("curveSync")->load() == 0);
    }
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
