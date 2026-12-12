#pragma once

#include "TruePeakInterpolator.h"

#include <algorithm>
#include <array>
#include <cmath>

// Base-rate lookahead limiter that runs after the decimator and enforces the
// Ceiling on the signal that actually leaves the plugin.
//
// The oversampled gain stage clamps before downsampling, and the decimation
// filter overshoots again (several dB on clipped or noise-like material), so
// the ceiling can only be guaranteed here.
//
// Topology: per-sample gain demand -> minimum over the last delay+1 samples ->
// exponential release -> moving average -> gain applied to the delayed audio.
// The minimum window is long enough that the average has fully reached the
// demanded gain on every sample the true-peak detector's main taps read.
//
// The delay is constant per sample rate, whatever the detector mode, so
// toggling True Peak Guard never changes the reported latency. Real-time safe:
// fixed storage, no allocation.
class OutputCeilingLimiter
{
public:
    static constexpr int maxChannels = TruePeakInterpolator::maxChannels;
    static constexpr int smoothingSamples = 16;

    // True peak needs the detector's 5.875-sample group delay plus four taps
    // after the peak; at 176.4 kHz and above the detector is a plain |x|.
    static constexpr int delaySamplesForSampleRate (double sampleRate) noexcept
    {
        return TruePeakInterpolator::policyForSampleRate (sampleRate) == TruePeakInterpolator::RatePolicy::passThrough
                   ? smoothingSamples - 1
                   : smoothingSamples + 9;
    }

    static constexpr int maxDelaySamples = smoothingSamples + 9;

    void prepare (double sampleRate) noexcept
    {
        delay = delaySamplesForSampleRate (sampleRate);
        releaseCoeff = static_cast<float> (std::exp (-1.0 / (0.005 * sampleRate))); // 5 ms
        detector.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        detector.reset();
        writePos = 0;
        smoothPos = 0;

        for (auto& channel : channels)
        {
            channel.audio.fill (0.0f);
            channel.demand.fill (1.0f);
            channel.smooth.fill (1.0f);
            channel.held = 1.0f;
        }
    }

    // Processes one frame in place. `link` (0..1) blends each channel's own
    // peak with the loudest channel's, matching Stereo Link.
    void processFrame (float* frame, int numChannels, float ceiling, float link, bool truePeak) noexcept
    {
        std::array<float, maxChannels> peak {};
        float linkedPeak = 0.0f;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            // The detector always runs so switching modes finds warm history.
            const auto interpolated = detector.processSample (ch, frame[ch]);
            const auto sample = std::abs (frame[ch]);
            peak[static_cast<size_t> (ch)] = truePeak ? std::max (interpolated, sample) : sample;
            linkedPeak = std::max (linkedPeak, peak[static_cast<size_t> (ch)]);
        }

        detector.advanceWritePosition();

        // In true-peak mode aim slightly under the ceiling: the gain still
        // moves a little across the interpolator's outer taps.
        const auto target = truePeak ? ceiling * truePeakMarginGain : ceiling;
        const auto window = delay + 1;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& state = channels[static_cast<size_t> (ch)];
            const auto own = peak[static_cast<size_t> (ch)];
            const auto linked = linkedPeak * link + own * (1.0f - link);

            state.demand[static_cast<size_t> (writePos % window)] = linked > target ? target / linked : 1.0f;

            auto minimum = 1.0f;

            for (int i = 0; i < window; ++i)
                minimum = std::min (minimum, state.demand[static_cast<size_t> (i)]);

            state.held = std::min (minimum, 1.0f + (state.held - 1.0f) * releaseCoeff);
            state.smooth[static_cast<size_t> (smoothPos)] = state.held;

            auto sum = 0.0;

            for (const auto value : state.smooth)
                sum += static_cast<double> (value);

            const auto gain = static_cast<float> (sum / static_cast<double> (smoothingSamples));

            state.audio[static_cast<size_t> (writePos % window)] = frame[ch];
            const auto delayed = state.audio[static_cast<size_t> ((writePos + window - delay) % window)];

            frame[ch] = std::clamp (delayed * gain, -ceiling, ceiling);
        }

        writePos = (writePos + 1) % (delay + 1);
        smoothPos = (smoothPos + 1) % smoothingSamples;
    }

private:
    static constexpr float truePeakMarginGain = 0.988553f; // -0.1 dB

    struct Channel
    {
        std::array<float, maxDelaySamples + 1> audio {};
        std::array<float, maxDelaySamples + 1> demand {};
        std::array<float, smoothingSamples> smooth {};
        float held = 1.0f;
    };

    TruePeakInterpolator detector;
    std::array<Channel, maxChannels> channels {};
    float releaseCoeff = 0.0f;
    int delay = maxDelaySamples;
    int writePos = 0;
    int smoothPos = 0;
};
