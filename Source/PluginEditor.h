#pragma once
#include "PluginProcessor.h"

class StreamLnF : public juce::LookAndFeel_V4
{
public:
    StreamLnF();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
};

class KnobComp : public juce::Component
{
public:
    KnobComp (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& title);
    void resized() override;
    juce::Slider slider;

private:
    juce::Label title;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};

class ChoiceComp : public juce::Component
{
public:
    ChoiceComp (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& title);
    void resized() override;

private:
    juce::Label title;
    juce::ComboBox box;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> att;
};

class LoudnessPanel : public juce::Component
{
public:
    explicit LoudnessPanel (StreamMasterProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void tick();

private:
    StreamMasterProcessor& proc;
    float mom = -120.f, shortT = -120.f, integ = -120.f, tpDb = -120.f, tpHold = -120.f, gr = 0.f, autoDb = 0.f, grHold = 0.f;
};

class StreamMasterEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit StreamMasterEditor (StreamMasterProcessor&);
    ~StreamMasterEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    StreamMasterProcessor& proc;
    StreamLnF lnf;
    LoudnessPanel panel { proc };
    juce::ComboBox presetBox;
    juce::ToggleButton bypassBtn { "BYPASS" };
    juce::TextButton resetMeterBtn { "RESTART METER" }, resetGainBtn { "RESET AUTO GAIN" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAtt;
    std::vector<std::unique_ptr<KnobComp>> knobs;
    std::unique_ptr<ChoiceComp> targetBox, modeBox;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StreamMasterEditor)
};
