#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParameterIds.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;

    // Wraps raw XML in the binary container getStateInformation() produces.
    juce::MemoryBlock toStateChunk (const juce::XmlElement& xml)
    {
        juce::MemoryBlock chunk;
        juce::AudioProcessor::copyXmlToBinary (xml, chunk);
        return chunk;
    }

    juce::MemoryBlock stateWithEveryValueSetTo (ApotheosisAudioProcessor& processor, const juce::String& value)
    {
        juce::XmlElement root (processor.apvts.state.getType().toString());

        for (auto* parameter : processor.getParameters())
        {
            auto* child = root.createNewChildElement ("PARAM");
            child->setAttribute ("id", dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter)->paramID);
            child->setAttribute ("value", value);
        }

        return toStateChunk (root);
    }

    // Runs loud audio and checks the output is finite, audible and bounded.
    void checkStillLimits (ApotheosisAudioProcessor& processor)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        float peak = 0.0f;

        for (int block = 0; block < 32; ++block)
        {
            TestHelpers::fillWithSine (buffer, sampleRate, 1000.0, 0.9f, block * blockSize);
            processor.processBlock (buffer, midi);
            REQUIRE (TestHelpers::allSamplesFinite (buffer));
            peak = juce::jmax (peak, TestHelpers::peakAbsolute (buffer));
        }

        CHECK (peak > 0.01f);
        CHECK (peak <= 1.0f);
    }
}

TEST_CASE ("Host bypass delays the dry signal by exactly the reported latency", "[latency][bypass]")
{
    ApotheosisAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);
    const auto latency = processor.getLatencySamples();
    REQUIRE (latency > 0);

    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buffer (2, blockSize);
    int position = 0;

    for (int block = 0; block < 16; ++block, position += blockSize)
    {
        TestHelpers::fillWithSine (buffer, sampleRate, 997.0, 0.8f, position);
        processor.processBlockBypassed (buffer, midi);

        juce::AudioBuffer<float> expected (2, blockSize);
        TestHelpers::fillWithSine (expected, sampleRate, 997.0, 0.8f, position - latency);

        for (int channel = 0; channel < 2; ++channel)
            for (int sample = 0; sample < blockSize; ++sample)
            {
                const auto want = position + sample < latency ? 0.0f : expected.getSample (channel, sample);
                REQUIRE (std::abs (buffer.getSample (channel, sample) - want) < 1.0e-6f);
            }
    }
}

TEST_CASE ("Engaging bypass after processing continues the dry signal without a gap", "[latency][bypass]")
{
    ApotheosisAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);
    const auto latency = processor.getLatencySamples();

    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buffer (2, blockSize);

    for (int block = 0; block < 8; ++block)
    {
        TestHelpers::fillWithSine (buffer, sampleRate, 997.0, 0.5f, block * blockSize);
        processor.processBlock (buffer, midi);
    }

    TestHelpers::fillWithSine (buffer, sampleRate, 997.0, 0.5f, 8 * blockSize);
    processor.processBlockBypassed (buffer, midi);

    juce::AudioBuffer<float> expected (2, blockSize);
    TestHelpers::fillWithSine (expected, sampleRate, 997.0, 0.5f, 8 * blockSize - latency);

    for (int sample = 0; sample < blockSize; ++sample)
        REQUIRE (std::abs (buffer.getSample (0, sample) - expected.getSample (0, sample)) < 1.0e-6f);
}

TEST_CASE ("Leaving bypass does not replay audio from before it", "[latency][bypass]")
{
    ApotheosisAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);

    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buffer (2, blockSize);

    for (int block = 0; block < 8; ++block)
    {
        TestHelpers::fillWithSine (buffer, sampleRate, 997.0, 0.8f, block * blockSize);
        processor.processBlock (buffer, midi);
    }

    for (int block = 0; block < 32; ++block)
    {
        buffer.clear();
        processor.processBlockBypassed (buffer, midi);
    }

    buffer.clear();
    processor.processBlock (buffer, midi);
    CHECK (TestHelpers::peakAbsolute (buffer) < 1.0e-4f);
}

TEST_CASE ("Huge and non-finite input does not latch the engine", "[robustness][nan]")
{
    ApotheosisAudioProcessor processor;
    auto* gain = processor.apvts.getParameter (ParamIDs::inputGain);
    gain->setValueNotifyingHost (gain->convertTo0to1 (12.0f));
    processor.prepareToPlay (sampleRate, blockSize);

    juce::MidiBuffer midi;
    juce::AudioBuffer<float> buffer (2, blockSize);

    const float poison[] = { std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() };

    for (const auto bypassed : { false, true })
    {
        for (int channel = 0; channel < 2; ++channel)
            for (int sample = 0; sample < blockSize; ++sample)
                buffer.setSample (channel, sample, poison[sample % 4]);

        if (bypassed)
            processor.processBlockBypassed (buffer, midi);
        else
            processor.processBlock (buffer, midi);

        // No reset() on purpose: the state must recover by itself.
        checkStillLimits (processor);
    }
}

TEST_CASE ("Non-finite parameter values in a state chunk load as defaults", "[state][robustness]")
{
    for (const auto* value : { "nan", "-nan", "inf", "-inf", "1e300" })
    {
        INFO (value);
        ApotheosisAudioProcessor processor;
        processor.prepareToPlay (sampleRate, blockSize);

        const auto chunk = stateWithEveryValueSetTo (processor, value);
        processor.setStateInformation (chunk.getData(), static_cast<int> (chunk.getSize()));

        for (auto* parameter : processor.getParameters())
        {
            const auto& id = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter)->paramID;
            REQUIRE (std::isfinite (processor.apvts.getRawParameterValue (id)->load()));
        }

        checkStillLimits (processor);
    }
}

TEST_CASE ("Malformed state chunks are ignored without crashing", "[state][robustness]")
{
    ApotheosisAudioProcessor processor;
    processor.prepareToPlay (sampleRate, blockSize);

    juce::MemoryBlock valid;
    processor.getStateInformation (valid);

    processor.setStateInformation (nullptr, 0);
    processor.setStateInformation (valid.getData(), 0);
    processor.setStateInformation (valid.getData(), -1);
    processor.setStateInformation (valid.getData(), static_cast<int> (valid.getSize() / 2));

    juce::MemoryBlock noise (4096);
    juce::Random random (1234);

    for (size_t i = 0; i < noise.getSize(); ++i)
        noise[i] = static_cast<char> (random.nextInt (256));

    processor.setStateInformation (noise.getData(), static_cast<int> (noise.getSize()));

    const auto wrongRoot = toStateChunk (juce::XmlElement ("SOMETHING_ELSE"));
    processor.setStateInformation (wrongRoot.getData(), static_cast<int> (wrongRoot.getSize()));

    juce::XmlElement nested (processor.apvts.state.getType().toString());
    auto* node = &nested;

    for (int depth = 0; depth < 500; ++depth)
        node = node->createNewChildElement ("PARAM");

    const auto nestedChunk = toStateChunk (nested);
    processor.setStateInformation (nestedChunk.getData(), static_cast<int> (nestedChunk.getSize()));

    checkStillLimits (processor);
}
