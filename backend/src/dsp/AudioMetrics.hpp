#pragma once

#include <cmath>
#include <span>

namespace CAM::DSP {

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

} // namespace CAM::DSP
