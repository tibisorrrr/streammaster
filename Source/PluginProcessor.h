#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

#include "Loudness.h"
#include "MasterDSP.h"

class StreamMasterProcessor : public juce::AudioProcessor
{
public:
    StreamMasterProcessor();
    ~StreamMasterProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Stream Master"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // for the editor
    void requestMeterReset() { resetRequest.store (true); }
    void requestGainReset() { gainResetRequest.store (true); }
    float targetLufs() const { return -14.f + (float) juce::roundToInt (raw ("target")); }
    sm::LoudMode mode() const { return (sm::LoudMode) juce::jlimit (0, 2, juce::roundToInt (raw ("mode"))); }

    MasterEngine engine;
    sm::LoudnessMeter meter;
    std::atomic<float> autoGainDb { 0.f };
    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    float raw (const char* id) const { return apvts.getRawParameterValue (id)->load(); }
    MasterSettings readSettings() const;
    void updateShelves();

    juce::AudioParameterBool* bypassParam = nullptr;
    int currentProgram = 0;
    int reportedLatency = -1;

    sm::AutoLoud autoLoud;
    std::atomic<bool> resetRequest { false }, gainResetRequest { false };
    bool wasPlaying = false;
    double sampleRate = 44100.0;
    float lastBass = 1000.f, lastAir = 1000.f;
    sm::Biquad bassF[2], airF[2];

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StreamMasterProcessor)
};
