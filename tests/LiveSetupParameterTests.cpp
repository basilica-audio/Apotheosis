#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
    void setValue (ApotheosisAudioProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    // Latency of a fresh instance that had the value before prepareToPlay().
    int referenceLatency (const char* id, float value)
    {
        ApotheosisAudioProcessor processor;
        setValue (processor, id, value);
        processor.prepareToPlay (48000.0, 512);
        return processor.getLatencySamples();
    }

    struct Change
    {
        const char* id;
        float value;
    };
}

TEST_CASE ("Changing a setup parameter while prepared updates latency, audio path and bypass delay", "[latency][state]")
{
    for (const auto change : { Change { ParamIDs::lookahead, 20.0f },
                               Change { ParamIDs::oversampling, 2.0f },
                               Change { ParamIDs::osPhase, 1.0f } })
    {
        INFO (change.id);
        ApotheosisAudioProcessor processor;
        processor.prepareToPlay (48000.0, 512);
        const auto before = processor.getLatencySamples();

        setValue (processor, change.id, change.value);
        processor.handleUpdateNowIfNeeded();

        const auto after = processor.getLatencySamples();
        CHECK (after != before);
        CHECK (after == referenceLatency (change.id, change.value));
        CHECK_FALSE (processor.isSuspended());

        juce::AudioBuffer<float> buffer (2, 4096);
        juce::MidiBuffer midi;
        buffer.clear();
        buffer.setSample (0, 0, 0.5f);
        processor.processBlockBypassed (buffer, midi);
        CHECK (buffer.getSample (0, after) == 0.5f);
    }
}

TEST_CASE ("Restoring a state while prepared applies its Lookahead", "[latency][state]")
{
    ApotheosisAudioProcessor source;
    setValue (source, ParamIDs::lookahead, 20.0f);
    juce::MemoryBlock state;
    source.getStateInformation (state);

    ApotheosisAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    processor.handleUpdateNowIfNeeded();

    CHECK (processor.getLatencySamples() == referenceLatency (ParamIDs::lookahead, 20.0f));
}

TEST_CASE ("A setup change after releaseResources waits for the next prepareToPlay", "[latency][state]")
{
    ApotheosisAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    const auto before = processor.getLatencySamples();
    processor.releaseResources();

    setValue (processor, ParamIDs::lookahead, 20.0f);
    processor.handleUpdateNowIfNeeded();
    CHECK (processor.getLatencySamples() == before);

    processor.prepareToPlay (48000.0, 512);
    CHECK (processor.getLatencySamples() > before);
}

TEST_CASE ("Setup parameters are not offered for automation", "[parameters]")
{
    ApotheosisAudioProcessor processor;

    for (const auto* id : { ParamIDs::lookahead, ParamIDs::oversampling, ParamIDs::osPhase })
        CHECK_FALSE (processor.apvts.getParameter (id)->isAutomatable());
}
