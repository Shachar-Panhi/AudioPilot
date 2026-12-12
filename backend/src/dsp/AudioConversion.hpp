#pragma once

#include <expected>
#include <span>
#include <string>
#include <vector>

namespace CAM::DSP {

    // a downmix that's this much quieter than its channels means they cancel out (one is roughly the other upside
    // down), so the sound would be lost. averaging normal stereo loses at most ~3dB.
    inline constexpr float kMaxDownmixLossDb = 10.0F;

    // averages each left/right pair of interleaved stereo samples into one mono sample. an average of samples in
    // [-1, 1] stays in [-1, 1], so it can't clip. it can be up to ~3dB quieter than the channels, depending on how
    // alike they are. fails if there are no samples, they aren't whole pairs, or the channels cancel out.
    [[nodiscard]] std::expected<std::vector<float>, std::string> stereo_to_mono(std::span<const float> interleaved);

} // namespace CAM::DSP
