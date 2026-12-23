#include "PluginEditor.h"

namespace
{
using juce::Colour;
using juce::Graphics;
using juce::Rectangle;

const Colour kBg (0xff17191e);
const Colour kPanel (0xff23262d);
const Colour kPanelEdge (0xff343843);
const Colour kAccent (0xffff8a2a);
const Colour kRed (0xffff5a4a);
const Colour kAccent2 (0xff39d0c0);
const Colour kText (0xffe8eaf0);
const Colour kDim (0xff8b91a0);

constexpr float kRefW = 1000.f, kRefH = 640.f;
const Colour kGreen (0xff4cd97b);
constexpr float kPi = juce::MathConstants<float>::pi;
} // namespace

// ===========================================================================
// Look and feel
// ===========================================================================
StreamLnF::StreamLnF()
{
    setColour (juce::Slider::textBoxTextColourId, kText);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId, kText);
    setColour (juce::ComboBox::backgroundColourId, Colour (0xff2c303a));
    setColour (juce::ComboBox::textColourId, kText);
    setColour (juce::ComboBox::outlineColourId, kPanelEdge);
    setColour (juce::ComboBox::arrowColourId, kAccent);
    setColour (juce::PopupMenu::backgroundColourId, Colour (0xff22252c));
    setColour (juce::PopupMenu::textColourId, kText);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, kAccent);
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
}

juce::Font StreamLnF::getComboBoxFont (juce::ComboBox& b)
{
    return juce::Font (juce::FontOptions (juce::jmin (16.f, (float) b.getHeight() * 0.5f), juce::Font::bold));
}

juce::Font StreamLnF::getLabelFont (juce::Label& l)
{
    return juce::Font (juce::FontOptions (l.getFont().getHeight(), juce::Font::bold));
}

void StreamLnF::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s)
{
    auto b = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.f);
    const float r = juce::jmin (b.getWidth(), b.getHeight()) * 0.5f;
    const auto c = b.getCentre();

    // body
    g.setColour (Colour (0xff0e0f12));
    g.fillEllipse (Rectangle<float> (r * 2.f, r * 2.f).withCentre (c).translated (0.f, 2.f));
    g.setGradientFill (juce::ColourGradient (Colour (0xff3a3e49), c.x, c.y - r, Colour (0xff22252c), c.x, c.y + r, false));
    g.fillEllipse (Rectangle<float> (r * 2.f, r * 2.f).withCentre (c));

    // value arc
    const float ar = r * 0.86f;
    const float ang = a0 + (a1 - a0) * pos;
    juce::Path track, val;
    track.addCentredArc (c.x, c.y, ar, ar, 0.f, a0, a1, true);
    g.setColour (Colour (0xff12141a));
    g.strokePath (track, juce::PathStrokeType (r * 0.13f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // arcs start at the middle for bipolar parameters
    const auto range = s.getRange();
    const bool bipolar = range.getStart() < 0.0 && range.getEnd() > 0.0 && std::abs (range.getStart() + range.getEnd()) < 1e-6 + 0.01 * range.getLength();
    const float from = bipolar ? a0 + (a1 - a0) * 0.5f : a0;
    val.addCentredArc (c.x, c.y, ar, ar, 0.f, juce::jmin (from, ang), juce::jmax (from, ang), true);
    g.setColour (s.isEnabled() ? kAccent : kDim);
    g.strokePath (val, juce::PathStrokeType (r * 0.13f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // pointer
    g.setColour (kText);
    const juce::Point<float> p1 (c.x + r * 0.30f * std::sin (ang), c.y - r * 0.30f * std::cos (ang));
    const juce::Point<float> p2 (c.x + r * 0.68f * std::sin (ang), c.y - r * 0.68f * std::cos (ang));
    g.drawLine (juce::Line<float> (p1, p2), r * 0.09f);
}

void StreamLnF::drawToggleButton (Graphics& g, juce::ToggleButton& b, bool hl, bool)
{
    auto r = b.getLocalBounds().toFloat().reduced (2.f);
    const bool on = b.getToggleState();
    g.setColour (on ? kAccent : Colour (0xff2c303a));
    g.fillRoundedRectangle (r, r.getHeight() * 0.3f);
    g.setColour (hl ? kAccent.brighter (0.3f) : kPanelEdge);
    g.drawRoundedRectangle (r, r.getHeight() * 0.3f, 1.5f);
    g.setColour (on ? juce::Colours::black : kText);
    g.setFont (juce::Font (juce::FontOptions (r.getHeight() * 0.42f, juce::Font::bold)));
    g.drawText (b.getButtonText(), r, juce::Justification::centred, false);
}

void StreamLnF::drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = Rectangle<float> (0.f, 0.f, (float) w, (float) h).reduced (1.f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 6.f);
    g.setColour (kPanelEdge);
    g.drawRoundedRectangle (r, 6.f, 1.5f);
    juce::Path arrow;
    const float ax = r.getRight() - 16.f, ay = r.getCentreY();
    arrow.addTriangle (ax - 5.f, ay - 3.f, ax + 5.f, ay - 3.f, ax, ay + 4.f);
    g.setColour (kAccent);
    g.fillPath (arrow);
}

// ===========================================================================
// KnobComp / ChoiceComp
// ===========================================================================
KnobComp::KnobComp (juce::AudioProcessorValueTreeState& apvts, const juce::String& id, const juce::String& t)
{
    title.setText (t, juce::dontSendNotification);
    title.setJustificationType (juce::Justification::centred);
    title.setColour (juce::Label::textColourId, kDim);
    addAndMakeVisible (title);

    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
    slider.setRotaryParameters (1.2f * kPi, 2.8f * kPi, true);
    slider.setPopupDisplayEnabled (false, false, nullptr);
    addAndMakeVisible (slider);
    att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, id, slider);

    // show the unit next to the value
    if (auto* p = apvts.getParameter (id))
    {
        slider.textFromValueFunction = [p] (double v)
        {
            const auto label = p->getLabel();
            return p->getText (p->convertTo0to1 ((float) v), 0) + (label.isNotEmpty() ? " " + label : juce::String());
        };
        slider.updateText();
    }
}

void KnobComp::resized()
{
    auto r = getLocalBounds();
    const int th = juce::jmax (12, (int) ((float) r.getHeight() * 0.11f));
    title.setFont (juce::Font (juce::FontOptions ((float) th * 0.9f, juce::Font::bold)));
    title.setBounds (r.removeFromTop (th));
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, juce::jmax (40, r.getWidth()), th + 2);
    slider.setBounds (r);
}

ChoiceComp::ChoiceComp (juce::AudioProcessorValueTreeState& apvts, const juce::String& id, const juce::String& t)
{
    title.setText (t, juce::dontSendNotification);
    title.setJustificationType (juce::Justification::centredLeft);
    title.setColour (juce::Label::textColourId, kDim);
    addAndMakeVisible (title);
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id)))
        box.addItemList (p->choices, 1);
    addAndMakeVisible (box);
    att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, id, box);
}

void ChoiceComp::resized()
{
    auto r = getLocalBounds();
    const int th = juce::jmax (12, (int) ((float) r.getHeight() * 0.34f));
    title.setFont (juce::Font (juce::FontOptions ((float) th * 0.78f, juce::Font::bold)));
    title.setBounds (r.removeFromTop (th));
    box.setBounds (r);
}

void StreamLnF::drawButtonBackground (Graphics& g, juce::Button& b, const Colour&, bool hl, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.5f);
    g.setColour (down ? kAccent.darker (0.3f) : hl ? Colour (0xff3a3f4b) : Colour (0xff2c303a));
    g.fillRoundedRectangle (r, 6.f);
    g.setColour (kPanelEdge);
    g.drawRoundedRectangle (r, 6.f, 1.5f);
}

// ===========================================================================
// LoudnessPanel
// ===========================================================================
void LoudnessPanel::tick()
{
    auto toDb = [] (float lin) { return lin > 1e-5f ? 20.f * std::log10 (lin) : -120.f; };
    mom = proc.meter.momentary.load();
    shortT = proc.meter.shortTerm.load();
    integ = proc.meter.integrated.load();
    tpDb = toDb (proc.meter.tpLin.exchange (0.f));
    tpHold = juce::jmax (tpDb, tpHold - 0.15f);
    gr = proc.engine.grNow.load();
    grHold = juce::jmax (gr, grHold - 0.3f);
    autoDb = proc.autoGainDb.load();
    repaint();
}

void LoudnessPanel::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const float u = r.getHeight() / 220.f;
    auto fmt = [] (float v, int d = 1) { return v > -100.f ? juce::String (v, d) : juce::String ("--"); };
    const float target = proc.targetLufs();

    // big integrated reading
    g.setColour (kDim);
    g.setFont (juce::Font (juce::FontOptions (13.f * u, juce::Font::bold)));
    g.drawText ("INTEGRATED LUFS", Rectangle<float> (0.f, 0.f, r.getWidth() * 0.5f, 18.f * u), juce::Justification::centredLeft, false);
    const bool near = integ > -100.f && std::abs (integ - target) <= 0.6f;
    const bool over = integ > target + 0.6f;
    g.setColour (integ < -100.f ? kDim : near ? kGreen : over ? kRed : kAccent);
    g.setFont (juce::Font (juce::FontOptions (58.f * u, juce::Font::bold)));
    g.drawText (fmt (integ), Rectangle<float> (0.f, 16.f * u, r.getWidth() * 0.5f, 64.f * u), juce::Justification::centredLeft, false);

    // YouTube turn-down
    const float down = integ - (-14.f);
    juce::String yt;
    Colour ytCol = kDim;
    if (integ < -100.f)
        yt = "Play the track to measure it.";
    else if (down <= 0.05f)
        { yt = "YouTube: will not turn this down."; ytCol = kGreen; }
    else if (down <= 4.05f)
        { yt = "YouTube: turns this down by " + juce::String (down, 1) + " dB."; ytCol = kGreen; }
    else
        { yt = "YouTube: turns this down by " + juce::String (down, 1) + " dB. (more than 4)"; ytCol = kRed; }
    g.setColour (ytCol);
    g.setFont (juce::Font (juce::FontOptions (15.f * u, juce::Font::bold)));
    g.drawText (yt, Rectangle<float> (0.f, 84.f * u, r.getWidth(), 22.f * u), juce::Justification::centredLeft, false);

    // small readings (right of the big number)
    auto small = [&] (const juce::String& name, const juce::String& val, Colour c, float y)
    {
        g.setColour (kDim);
        g.setFont (juce::Font (juce::FontOptions (12.f * u, juce::Font::bold)));
        g.drawText (name, Rectangle<float> (r.getWidth() * 0.55f, y, r.getWidth() * 0.25f, 18.f * u), juce::Justification::centredLeft, false);
        g.setColour (c);
        g.setFont (juce::Font (juce::FontOptions (16.f * u, juce::Font::bold)));
        g.drawText (val, Rectangle<float> (r.getWidth() * 0.78f, y, r.getWidth() * 0.22f, 18.f * u), juce::Justification::centredRight, false);
    };
    small ("SHORT-TERM", fmt (shortT), kText, 4.f * u);
    small ("MOMENTARY", fmt (mom), kText, 26.f * u);
    small ("TRUE PEAK dBTP", fmt (tpHold), tpHold > -0.9f ? kRed : kText, 48.f * u);
    small ("TARGET", fmt (target, 0), kAccent2, 70.f * u);

    // bars: limiter reduction and auto gain
    auto bar = [&] (const juce::String& name, float norm, Colour c, const juce::String& txt, float y)
    {
        g.setColour (kDim);
        g.setFont (juce::Font (juce::FontOptions (12.f * u, juce::Font::bold)));
        g.drawText (name, Rectangle<float> (0.f, y, r.getWidth() * 0.22f, 18.f * u), juce::Justification::centredLeft, false);
        auto b = Rectangle<float> (r.getWidth() * 0.22f, y + 2.f * u, r.getWidth() * 0.62f, 14.f * u);
        g.setColour (Colour (0xff101216));
        g.fillRoundedRectangle (b, 4.f * u);
        auto f = b.reduced (2.f);
        f.setWidth (f.getWidth() * juce::jlimit (0.f, 1.f, norm));
        g.setColour (c);
        g.fillRoundedRectangle (f, 3.f * u);
        g.setColour (kText);
        g.drawText (txt, Rectangle<float> (r.getWidth() * 0.86f, y, r.getWidth() * 0.14f, 18.f * u), juce::Justification::centredRight, false);
    };
    bar ("LIMITER", grHold / 12.f, grHold > 8.f ? kRed : grHold > 5.f ? kAccent : kAccent2, "-" + juce::String (grHold, 1), 116.f * u);
    bar ("AUTO GAIN", (autoDb + 12.f) / 32.f, kAccent, (autoDb >= 0.f ? "+" : "") + juce::String (autoDb, 1), 140.f * u);

    // advice
    juce::String tip;
    if (proc.mode() == sm::LoudMode::Auto && integ > -100.f)
    {
        if (grHold > 8.5f) tip = "Limiter is working very hard: lower the target or Clip for a cleaner sound.";
        else if (std::abs (shortT - target) > 1.f && proc.mode() == sm::LoudMode::Auto) tip = "Finding the level...";
        else tip = "On target. Press HOLD (Mode) when the loudest part has played.";
    }
    else if (proc.mode() == sm::LoudMode::Hold) tip = "Auto gain is held.";
    else if (proc.mode() == sm::LoudMode::Manual) tip = "Manual loudness. Use the LOUD knob.";
    g.setColour (kDim);
    g.setFont (juce::Font (juce::FontOptions (12.f * u, juce::Font::bold)));
    g.drawText (tip, Rectangle<float> (0.f, 170.f * u, r.getWidth(), 20.f * u), juce::Justification::centredLeft, false);
}

// ===========================================================================
// Editor
// ===========================================================================
StreamMasterEditor::StreamMasterEditor (StreamMasterProcessor& p) : juce::AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&lnf);
    setResizable (true, true);
    setResizeLimits (700, 448, 2000, 1280);
    getConstrainer()->setFixedAspectRatio ((double) kRefW / (double) kRefH);
    setSize (1000, 640);

    addAndMakeVisible (panel);
    addAndMakeVisible (presetBox);
    addAndMakeVisible (bypassBtn);
    addAndMakeVisible (resetMeterBtn);
    addAndMakeVisible (resetGainBtn);
    bypassAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "bypass", bypassBtn);
    resetMeterBtn.onClick = [this] { proc.requestMeterReset(); };
    resetGainBtn.onClick = [this] { proc.requestGainReset(); };

    for (int i = 0; i < proc.getNumPrograms(); ++i)
        presetBox.addItem (proc.getProgramName (i), i + 1);
    presetBox.setSelectedItemIndex (proc.getCurrentProgram(), juce::dontSendNotification);
    presetBox.onChange = [this] { proc.setCurrentProgram (presetBox.getSelectedItemIndex()); };

    targetBox = std::make_unique<ChoiceComp> (p.apvts, "target", "TARGET LOUDNESS");
    modeBox = std::make_unique<ChoiceComp> (p.apvts, "mode", "MODE (Auto / Hold / Manual)");
    addAndMakeVisible (*targetBox);
    addAndMakeVisible (*modeBox);

    struct KnobDef { const char* id; const char* name; };
    const KnobDef defs[] = { { "level", "LEVEL" }, { "glue", "GLUE" }, { "punch", "PUNCH" }, { "clip", "CLIP" }, { "bass", "BASS" },
                             { "air", "AIR" }, { "width", "WIDTH" }, { "ceiling", "CEILING" }, { "loud", "LOUD (manual)" } };
    for (const auto& d : defs)
    {
        knobs.push_back (std::make_unique<KnobComp> (p.apvts, d.id, d.name));
        addAndMakeVisible (*knobs.back());
    }
    startTimerHz (15);
}

StreamMasterEditor::~StreamMasterEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void StreamMasterEditor::timerCallback()
{
    panel.tick();
    knobs.back()->setEnabled (proc.mode() == sm::LoudMode::Manual);
    knobs.back()->setAlpha (proc.mode() == sm::LoudMode::Manual ? 1.f : 0.4f);
    const int cur = proc.getCurrentProgram();
    if (presetBox.getSelectedItemIndex() != cur && ! presetBox.isPopupActive())
        presetBox.setSelectedItemIndex (cur, juce::dontSendNotification);
}

void StreamMasterEditor::paint (Graphics& g)
{
    const float s = (float) getWidth() / kRefW;
    g.fillAll (kBg);
    g.setColour (kText);
    g.setFont (juce::Font (juce::FontOptions (36.f * s, juce::Font::bold)));
    g.drawText ("STREAM", Rectangle<float> (22.f * s, 12.f * s, 170.f * s, 50.f * s), juce::Justification::centredLeft, false);
    g.setColour (kAccent);
    g.drawText ("MASTER", Rectangle<float> (170.f * s, 12.f * s, 200.f * s, 50.f * s), juce::Justification::centredLeft, false);
    g.setColour (kDim);
    g.setFont (juce::Font (juce::FontOptions (13.f * s, juce::Font::bold)));
    g.drawText ("put me last on the master", Rectangle<float> (370.f * s, 30.f * s, 260.f * s, 22.f * s), juce::Justification::centredLeft, false);

    struct G { const char* t; Rectangle<float> r; };
    for (const auto& gr : { G { "LOUDNESS", { 20.f, 78.f, 470.f, 250.f } }, G { "TARGET", { 500.f, 78.f, 480.f, 250.f } }, G { "MASTER", { 20.f, 338.f, 960.f, 290.f } } })
    {
        const auto r = Rectangle<float> (gr.r.getX() * s, gr.r.getY() * s, gr.r.getWidth() * s, gr.r.getHeight() * s);
        g.setColour (kPanel);
        g.fillRoundedRectangle (r, 12.f * s);
        g.setColour (kPanelEdge);
        g.drawRoundedRectangle (r.reduced (0.5f), 12.f * s, 1.5f);
        g.setColour (kAccent);
        g.setFont (juce::Font (juce::FontOptions (12.f * s, juce::Font::bold)));
        g.drawText (gr.t, r.withTrimmedLeft (14.f * s).withHeight (24.f * s), juce::Justification::centredLeft, false);
    }
    g.setColour (kDim);
    g.setFont (juce::Font (juce::FontOptions (12.f * s, juce::Font::bold)));
    g.drawText ("How to use: 1) pick a target  2) press play from the start of your beat  3) let it run until the INTEGRATED number matches the target  4) set Mode to Hold.",
                Rectangle<float> (516.f * s, 254.f * s, 450.f * s, 66.f * s), juce::Justification::topLeft, true);
}

void StreamMasterEditor::resized()
{
    const float s = (float) getWidth() / kRefW;
    auto sc = [s] (float x, float y, float w, float h) { return Rectangle<int> ((int) (x * s), (int) (y * s), (int) (w * s), (int) (h * s)); };
    presetBox.setBounds (sc (640.f, 22.f, 240.f, 30.f));
    bypassBtn.setBounds (sc (890.f, 22.f, 90.f, 30.f));
    panel.setBounds (sc (36.f, 108.f, 440.f, 210.f));
    targetBox->setBounds (sc (516.f, 108.f, 450.f, 56.f));
    modeBox->setBounds (sc (516.f, 168.f, 220.f, 50.f));
    resetMeterBtn.setBounds (sc (750.f, 166.f, 216.f, 34.f));
    resetGainBtn.setBounds (sc (750.f, 206.f, 216.f, 34.f));
    const float w = 960.f / 9.f;
    for (size_t i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (sc (20.f + w * (float) i, 366.f, w, 250.f));
}
