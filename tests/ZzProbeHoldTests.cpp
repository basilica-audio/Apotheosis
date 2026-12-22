#include "dsp/TruePeakLimiterEngine.h"
#include "TestHelpers.h"
#include <catch2/catch_test_macros.hpp>

#include <utility>

// Temporary diagnostic for PR #60, removed before merge. It fails on purpose so
// that CI prints the numbers.
namespace
{
    // Peak and position (base-rate samples) after 4x reconstruction of
    // [prev, current], reading only the current block: no cold-start edge.
    std::pair<float, int> warmPeak (const juce::AudioBuffer<float>& prev, const juce::AudioBuffer<float>& current)
    {
        const auto n = current.getNumSamples();
        juce::AudioBuffer<float> joined (1, 2 * n);
        joined.copyFrom (0, 0, prev, 0, 0, n);
        joined.copyFrom (0, n, current, 0, 0, n);

        juce::dsp::Oversampling<float> os (1, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
        os.initProcessing (static_cast<size_t> (2 * n));
        os.reset();
        juce::dsp::AudioBlock<float> block (joined);
        auto up = os.processSamplesUp (block);

        float peak = 0.0f;
        int at = 0;

        for (int i = 4 * n; i < 8 * n; ++i)
            if (const auto v = std::abs (up.getSample (0, i)); v > peak)
            {
                peak = v;
                at = i / 4 - n;
            }

        return { peak, at };
    }
}

TEST_CASE ("Probe: near-Nyquist true peak per style and hold", "[probe]")
{
    constexpr double sr = 48000.0;
    constexpr int n = 4096;

    for (const auto continuous : { false, true })
        for (const auto tp : { false, true })
            for (const auto style : { 0, 1 })
                for (const auto hold : { false, true })
                {
                    TruePeakLimiterEngine engine;
                    engine.setLookaheadMs (5.0f);
                    engine.setCeilingDb (-1.0f);
                    engine.setReleaseMs (50.0f);
                    engine.setLimitStyle (style);
                    engine.setStyleReleaseHold (hold);
                    engine.setTpGuard (tp);
                    engine.prepare ({ sr, static_cast<juce::uint32> (n), 2 });

                    juce::AudioBuffer<float> input (2, n), previous (2, n), processed (2, n);

                    for (int i = 0; i < 4; ++i)
                    {
                        previous.makeCopyOf (processed);
                        TestHelpers::fillWithSine (input, sr, sr * 0.45, 0.98f, continuous ? static_cast<juce::int64> (i) * n : 0);
                        processed.makeCopyOf (input);
                        juce::dsp::AudioBlock<float> block (processed);
                        engine.process (block);
                    }

                    const auto warm = warmPeak (previous, processed);
                    const auto rmsPeak = TestHelpers::rms (processed) * juce::MathConstants<double>::sqrt2;

                    UNSCOPED_INFO ("PROBE continuous " << continuous << " guard " << tp << " style " << style << " hold " << hold
                                   << " | cold " << TestHelpers::measureTruePeakLinear (processed)
                                   << " | warm " << warm.first << " at " << warm.second
                                   << " | rms*sqrt2 " << rmsPeak
                                   << " | sample " << TestHelpers::peakAbsolute (processed)
                                   << " | latency " << engine.getLatencySamples());
                }

    FAIL_CHECK ("probe output above");
}
