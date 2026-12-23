#include "PluginProcessor.h"

#include "PluginEditor.h"

namespace
{
struct FactoryPreset
{
    const char* name;
    std::vector<std::pair<const char*, float>> values; // real units; everything else = default
};

const std::vector<FactoryPreset>& presets()
{
    static const std::vector<FactoryPreset> p = {
        { "Hard Trap - loudest (-10)", { { "target", 4.f }, { "level", .55f }, { "glue", .5f }, { "punch", .6f }, { "clip", .5f } } },
        { "Trap - balanced (-11)", { { "target", 3.f }, { "level", .45f }, { "glue", .4f }, { "punch", .55f }, { "clip", .4f } } },
        { "Clean and open (-12)", { { "target", 2.f }, { "level", .35f }, { "glue", .3f }, { "punch", .4f }, { "clip", .25f } } },
        { "Melodic and wide (-12)", { { "target", 2.f }, { "level", .3f }, { "glue", .35f }, { "punch", .25f }, { "clip", .25f }, { "width", 1.2f }, { "air", 1.5f } } },
        { "Safe - no turn-down (-14)", { { "target", 0.f }, { "level", .3f }, { "glue", .3f }, { "punch", .35f }, { "clip", .2f } } },
        { "Manual loudness", { { "mode", 2.f }, { "loud", .5f } } },
    };
    return p;
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout StreamMasterProcessor::createLayout()
{
    using namespace juce;
    using F = AudioParameterFloat;
    using A = AudioParameterFloatAttributes;
    AudioProcessorValueTreeState::ParameterLayout layout;
    auto pct = [&] (const char* id, const char* name, float lo, float hi, float def)
    {
        layout.add (std::make_unique<F> (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi, 0.001f), def,
                                         A().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100.f)) + " %"; })));
    };
    auto db = [&] (const char* id, const char* name, float lo, float hi, float def)
    { layout.add (std::make_unique<F> (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi, 0.1f), def, A().withLabel ("dB"))); };

    pct ("level", "Level", 0.f, 1.f, 0.45f);
    pct ("glue", "Glue", 0.f, 1.f, 0.4f);
    pct ("punch", "Punch", 0.f, 1.f, 0.5f);
    pct ("clip", "Clip", 0.f, 1.f, 0.4f);
    db ("bass", "Bass", -6.f, 6.f, 0.f);
    db ("air", "Air", -6.f, 6.f, 0.f);
    pct ("width", "Width", 0.f, 2.f, 1.f);
    db ("ceiling", "True Peak Ceiling", -3.f, -0.1f, -1.f);
    pct ("loud", "Manual Loudness", 0.f, 1.f, 0.5f);
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "target", 1 }, "Target",
                                                        StringArray ("-14 LUFS  (YouTube: no change)", "-13 LUFS  (YouTube: -1 dB)", "-12 LUFS  (YouTube: -2 dB)",
                                                                     "-11 LUFS  (YouTube: -3 dB)", "-10 LUFS  (YouTube: -4 dB max)"), 4));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray ("Auto", "Hold", "Manual"), 0));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    return layout;
}

StreamMasterProcessor::StreamMasterProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter ("bypass"));
}

bool StreamMasterProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
           && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void StreamMasterProcessor::prepareToPlay (double sr, int block)
{
    sampleRate = sr;
    engine.prepare (sr, block);
    meter.prepare (sr);
    reportedLatency = -1;
    lastBass = lastAir = 1000.f;
    for (auto& f : bassF) f.clear();
    for (auto& f : airF) f.clear();
    autoLoud.gainDb = autoGainDb.load();
    wasPlaying = false;
}

MasterSettings StreamMasterProcessor::readSettings() const
{
    MasterSettings s;
    s.level = raw ("level");
    s.glue = raw ("glue");
    s.punch = raw ("punch");
    s.clip = raw ("clip");
    s.width = raw ("width");
    s.ceilingDb = raw ("ceiling") - sm::kTruePeakMarginDb;
    s.loud = mode() == sm::LoudMode::Manual ? raw ("loud") : 0.f;
    s.bypass = raw ("bypass") > 0.5f;
    s.autoDb = autoLoud.gainDb;
    return s;
}

void StreamMasterProcessor::updateShelves()
{
    const float b = raw ("bass"), a = raw ("air");
    if (b != lastBass)
    {
        lastBass = b;
        const auto q = sm::makeShelf (false, sampleRate, 100.0, (double) b);
        for (auto& f : bassF) { f.b0 = q.b0; f.b1 = q.b1; f.b2 = q.b2; f.a1 = q.a1; f.a2 = q.a2; }
    }
    if (a != lastAir)
    {
        lastAir = a;
        const auto q = sm::makeShelf (true, sampleRate, 10000.0, (double) a);
        for (auto& f : airF) { f.b0 = q.b0; f.b1 = q.b1; f.b2 = q.b2; f.a1 = q.a1; f.a2 = q.a2; }
    }
}

void StreamMasterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    if (buffer.getNumChannels() < 2)
        return;
    const int n = buffer.getNumSamples();
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getWritePointer (1);

    // a new play from the start of the song starts a fresh integrated measurement
    bool playing = true;
    double ppq = 1.0e9;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto p = pos->getPpqPosition()) ppq = *p;
        }
    if (playing && ! wasPlaying && ppq < 0.5)
        meter.resetIntegrated();
    wasPlaying = playing;
    if (resetRequest.exchange (false)) meter.resetIntegrated();
    if (gainResetRequest.exchange (false)) autoLoud.gainDb = 0.f;

    const auto s = readSettings();
    if (! s.bypass)
    {
        updateShelves();
        for (int i = 0; i < n; ++i)
        {
            L[i] = (float) airF[0].process (bassF[0].process ((double) L[i]));
            R[i] = (float) airF[1].process (bassF[1].process ((double) R[i]));
        }
    }

    engine.process (L, R, n, s);
    meter.process (L, R, n);
    if (! s.bypass)
        autoLoud.update (mode(), targetLufs(), meter.momentary.load(), meter.shortTerm.load(), engine.grNow.load(), (double) n / sampleRate);
    autoGainDb.store (autoLoud.gainDb);

    if (engine.getLatencySamples() != reportedLatency)
    {
        reportedLatency = engine.getLatencySamples();
        setLatencySamples (reportedLatency);
    }
}

int StreamMasterProcessor::getNumPrograms() { return (int) presets().size(); }

const juce::String StreamMasterProcessor::getProgramName (int index)
{
    return presets()[(size_t) juce::jlimit (0, (int) presets().size() - 1, index)].name;
}

void StreamMasterProcessor::setCurrentProgram (int index)
{
    index = juce::jlimit (0, (int) presets().size() - 1, index);
    currentProgram = index;
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp != bypassParam)
                rp->setValueNotifyingHost (rp->getDefaultValue());
    for (const auto& kv : presets()[(size_t) index].values)
        if (auto* rp = apvts.getParameter (kv.first))
            rp->setValueNotifyingHost (rp->convertTo0to1 (kv.second));
}

void StreamMasterProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("program", currentProgram, nullptr);
    state.setProperty ("autoDb", (double) autoGainDb.load(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void StreamMasterProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto vt = juce::ValueTree::fromXml (*xml);
            currentProgram = juce::jlimit (0, (int) presets().size() - 1, (int) vt.getProperty ("program", 0));
            const float g = juce::jlimit (sm::AutoLoud::kMin, sm::AutoLoud::kMax, (float) (double) vt.getProperty ("autoDb", 0.0));
            autoGainDb.store (g);
            autoLoud.gainDb = g;
            apvts.replaceState (vt);
        }
}

juce::AudioProcessorEditor* StreamMasterProcessor::createEditor() { return new StreamMasterEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StreamMasterProcessor(); }
