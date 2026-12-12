#include "ParameterLayout.h"
#include "ParameterIds.h"

namespace
{
    // True logarithmic (base-10) mapping, so slider/knob travel spends equal
    // space per decade rather than per linear unit - appropriate for both
    // frequency and time-constant parameters, which are perceived
    // logarithmically. Uses juce::mapToLog10/mapFromLog10 rather than
    // NormalisableRange's built-in power-law skew, which only approximates a
    // log curve.
    juce::NormalisableRange<float> makeLogRange (float rangeMin, float rangeMax)
    {
        return juce::NormalisableRange<float> (
            rangeMin,
            rangeMax,
            [] (float start, float end, float normalised)
            { return juce::mapToLog10 (normalised, start, end); },
            [] (float start, float end, float value)
            { return juce::mapFromLog10 (value, start, end); });
    }
}

namespace tbst
{
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout layout;

        //======================================================================
        // Input Gain: trim into the limiter, applied before true-peak
        // detection - effectively the "how hard are we hitting the ceiling"
        // control.
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::inputGain, 1 },
            "Input Gain",
            juce::NormalisableRange<float> (-12.0f, 24.0f, 0.01f),
            0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")));

        //======================================================================
        // Ceiling: the never-exceed true-peak target, dBTP. Default -1.0
        // dBTP is a conventional mastering safety margin against downstream
        // lossy encoding (MP3/AAC) intersample overshoot.
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::ceiling, 1 },
            "Ceiling",
            juce::NormalisableRange<float> (-12.0f, 0.0f, 0.01f),
            -1.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dBTP")));

        //======================================================================
        // Release: how quickly gain reduction relaxes back towards unity.
        // Log-mapped, 5 ms (fast, punchy) to 1000 ms (slow, transparent on
        // sustained material), default 50 ms.
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::release, 1 },
            "Release",
            makeLogRange (5.0f, 1000.0f),
            50.0f,
            juce::AudioParameterFloatAttributes().withLabel ("ms")));

        //======================================================================
        // Lookahead: 0.1-20 ms, default 5 ms. Directly sets the plugin's
        // reported latency (together with the oversampler's own round-trip
        // latency) - see TruePeakLimiterEngine and docs/architecture.md.
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::lookahead, 1 },
            "Lookahead",
            juce::NormalisableRange<float> (0.1f, 20.0f, 0.01f),
            5.0f,
            juce::AudioParameterFloatAttributes().withLabel ("ms").withAutomatable (false)));

        //======================================================================
        // Release Curve: shapes the release (increasing-gain) phase only -
        // attack remains instantaneous via the lookahead minimum regardless
        // of this choice. Default index 0 (Exponential) matches the
        // original v0.1 one-pole behaviour.
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::releaseCurve, 1 },
            "Release Curve",
            juce::StringArray { "Exponential", "Linear", "Smooth" },
            0));

        //======================================================================
        // Dither: TPDF dither added after downsampling, at the output word
        // length. Default index 0 (Off) is bit-identical to the pre-dither
        // signal path.
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::dither, 1 },
            "Dither",
            juce::StringArray { "Off", "16-bit", "24-bit" },
            0));

        //======================================================================
        // Clip Mix: blends the transparent limiter path (0%, default) with
        // an alternate tanh soft-clip "clipper" path (100%). See
        // ParamIDs::clipMix and TruePeakLimiterEngine::process().
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::clipMix, 1 },
            "Clip Mix",
            juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f),
            0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("%")));

        //======================================================================
        // v0.2.0 deep-dive additions (docs/design-brief.md). See
        // ParameterIds.h for the full per-control rationale/sourcing - every
        // default below reproduces v1's exact prior behaviour.
        //======================================================================

        // Attack: 0-50 ms, linear (not log-mapped, unlike Release/Lookahead -
        // see design-brief.md's module spec for why), default 0 ms.
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::attack, 1 },
            "Attack",
            juce::NormalisableRange<float> (0.0f, 50.0f, 0.01f),
            0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("ms")));

        // Auto Release: 0-100%, default 0% (no-op).
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::autoRelease, 1 },
            "Auto Release",
            juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f),
            0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("%")));

        // Stereo Link: 0-100%, default 100% (v1's only behaviour - fully
        // max-linked detection).
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::stereoLink, 1 },
            "Stereo Link",
            juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f),
            100.0f,
            juce::AudioParameterFloatAttributes().withLabel ("%")));

        // Dither Shape: Flat (default index 0, bit-identical to v1's plain
        // TPDF) / Shaped (index 1). Only audible when Dither (bit depth)
        // is not Off.
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::ditherShape, 1 },
            "Dither Shape",
            juce::StringArray { "Flat", "Shaped" },
            0));

        //======================================================================
        // v0.4.0 SOTA DSP additions. See ParameterIds.h for the full
        // per-control rationale/sourcing - every default below reproduces
        // v0.2.0's exact prior output (tests/RegressionTests.cpp's
        // golden-fixture comparison). No editor wiring in this release: the
        // parameters are host-visible and automatable through this layout
        // alone; the photoreal editor gains dedicated controls in a
        // follow-up GUI PR.
        //======================================================================

        // Style: Classic (default index 0, the literal v0.2.0 envelope code
        // path) / Transparent / Punchy / Bus / Safe. Live-switchable; the
        // envelope state carries over on a switch (release states re-seeded
        // from the current gain - no snap).
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::limitStyle, 1 },
            "Style",
            juce::StringArray { "Classic", "Transparent", "Punchy", "Bus", "Safe" },
            0));

        // Oversampling: 4x (default - the exact v0.2.0 chain) / 8x / 16x.
        // Like Lookahead, a change re-prepares the engine, so not automatable.
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::oversampling, 1 },
            "Oversampling",
            juce::StringArray { "4x", "8x", "16x" },
            0,
            juce::AudioParameterChoiceAttributes().withAutomatable (false)));

        // OS Filter: Minimum Phase (default, v0.2.0's filter class) /
        // Linear Phase. Not automatable, like Oversampling above.
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::osPhase, 1 },
            "OS Filter",
            juce::StringArray { "Minimum Phase", "Linear Phase" },
            0,
            juce::AudioParameterChoiceAttributes().withAutomatable (false)));

        // True Peak Guard: detector of the output ceiling stage. On (default)
        // holds true peak at the Ceiling, Off holds sample peak only. Latency
        // is the same either way, so it is safe to automate.
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::tpGuard, 1 },
            "True Peak Guard",
            true));

        // Noise Shaping: Legacy (default index 0, the untouched v0.2.0
        // dither code - bit-identical) / Weighted (psychoacoustic 9th-order
        // noise-shaped requantiser). Only audible when Dither is not Off.
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::noiseShaping, 1 },
            "Noise Shaping",
            juce::StringArray { "Legacy", "Weighted" },
            0));

        // Delta: monitor what the limiter removes, default Off. Crossfaded
        // over 10 ms - safe to automate.
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::deltaListen, 1 },
            "Delta",
            false));

        // Unity Gain: loudness-matched drive audition (output trimmed by
        // -Input Gain), default Off.
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::unityGainMonitor, 1 },
            "Unity Gain",
            false));

        return layout;
    }
}
