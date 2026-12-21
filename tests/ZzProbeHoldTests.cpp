#include "dsp/TruePeakLimiterEngine.h"
#include "TestHelpers.h"
#include <catch2/catch_test_macros.hpp>

TEST_CASE ("Probe: near-Nyquist true peak per style and hold", "[probe]")
{
    constexpr double sr = 48000.0;
    constexpr int n = 4096;

    for (const auto tp : { false, true })
        for (const auto style : { 0, 1 })
            for (const auto hold : { false, true })
            {
                TruePeakLimiterEngine engine;
                engine.prepare ({ sr, static_cast<juce::uint32> (n), 2 });
                engine.setCeilingDb (-1.0f);
                engine.setReleaseMs (50.0f);
                engine.setLimitStyle (style);
                engine.setStyleReleaseHold (hold);
                engine.setTpGuard (tp);

                juce::AudioBuffer<float> input (2, n), processed;
                TestHelpers::fillWithSine (input, sr, sr * 0.45, 0.98f);

                for (int i = 0; i < 4; ++i)
                {
                    processed.makeCopyOf (input);
                    juce::dsp::AudioBlock<float> block (processed);
                    engine.process (block);
                }

                WARN ("PROBE tpGuard " << tp << " style " << style << " hold " << hold
                      << " | iir4x peak " << TestHelpers::measureTruePeakLinear (processed)
                      << " | sample peak " << TestHelpers::peakAbsolute (processed)
                      << " | limit 0.944");
            }
}
