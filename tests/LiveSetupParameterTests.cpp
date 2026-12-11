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
        bool movesLatency; // 4x and 16x Minimum Phase report the same latency
    };

    // A hot high-frequency sine, so the oversampling chain shows in the output.
    juce::AudioBuffer<float> render (ApotheosisAudioProcessor& processor)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        TestHelpers::fillWithSine (buffer, 48000.0, 15000.0, 0.99f);
        processor.processBlock (buffer, midi);
        return buffer;
    }

    float largestDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        auto worst = 0.0f;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
            for (int sample = 0; sample < a.getNumSamples(); ++sample)
                worst = std::max (worst, std::abs (a.getSample (channel, sample) - b.getSample (channel, sample)));

        return worst;
    }
}

TEST_CASE ("Changing a setup parameter while prepared updates latency, audio path and bypass delay", "[latency][state]")
{
    for (const auto change : { Change { ParamIDs::lookahead, 20.0f, true },
                               Change { ParamIDs::oversampling, 2.0f, false },
                               Change { ParamIDs::osPhase, 1.0f, true } })
    {
        INFO (change.id);
        ApotheosisAudioProcessor processor;
        processor.prepareToPlay (48000.0, 512);
        const auto before = processor.getLatencySamples();

        setValue (processor, change.id, change.value);
        processor.handleUpdateNowIfNeeded();

        const auto after = processor.getLatencySamples();
        CHECK ((after != before) == change.movesLatency);
        CHECK (after == referenceLatency (change.id, change.value));
        CHECK_FALSE (processor.isSuspended());

        // The audio path is the one a fresh instance with this value builds.
        ApotheosisAudioProcessor reference;
        setValue (reference, change.id, change.value);
        reference.prepareToPlay (48000.0, 512);
        CHECK (largestDifference (render (processor), render (reference)) <= 1.0e-6f);
        processor.reset(); // empties the bypass delay before the impulse below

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
