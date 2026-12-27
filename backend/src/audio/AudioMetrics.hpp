#pragma once

#include <algorithm>
#include <cmath>
#include <span>

namespace CAM::Audio {

    // root mean square: the average loudness of a block of samples, 0 for silence or an empty block.
    // sums in double so long blocks of quiet samples don't lose precision
    [[nodiscard]] inline float rms(std::span<const float> samples) noexcept {
        if (samples.empty()) {
            return 0.0F;
        }

        double sum = 0.0;
        for (const float sample : samples) {
            sum += static_cast<double>(sample) * sample;
        }
        return static_cast<float>(std::sqrt(sum / static_cast<double>(samples.size())));
    }

    // the largest absolute sample, 0 for silence or an empty block
    [[nodiscard]] inline float peak(std::span<const float> samples) noexcept {
        float loudest = 0.0F;
        for (const float sample : samples) {
            loudest = std::max(loudest, std::abs(sample));
        }
        return loudest;
    }

    // an amplitude in decibels, e.g. an RMS level in dBFS or a gain in dB. 0 gives -infinity
    [[nodiscard]] inline float to_db(float amplitude) noexcept {
        // 20 for amplitudes like levels and gains. 10 would be for power, which is amplitude squared
        constexpr float kDbPerDecade = 20.0F;
        return kDbPerDecade * std::log10(amplitude);
    }

} // namespace CAM::Audio
