#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace CAM::Audio {

    // a downmix that's this much quieter than its channels means they cancel out (one is roughly the other upside
    // down), so the sound would be lost. averaging normal stereo loses at most ~3dB.
    inline constexpr float kMaxDownmixLossDb = 10.0F;

    // averages each left/right pair of interleaved stereo samples into one mono sample. an average of samples in
    // [-1, 1] stays in [-1, 1], so it can't clip. it can be up to ~3dB quieter than the channels, depending on how
    // alike they are. fails if there are no samples, they aren't whole pairs, or the channels cancel out.
    [[nodiscard]] std::expected<std::vector<float>, std::string> stereo_to_mono(std::span<const float> interleaved);

    // converts mono samples from one sample rate to another with libsamplerate's best filter, which removes what's
    // too high for the new rate instead of letting it fold back as noise. it's the slowest filter, but a sound is only
    // converted once, when it's loaded. the same rate in and out returns a copy. fails if there are no samples, a rate
    // is 0, or libsamplerate can't convert between the two rates
    [[nodiscard]] std::expected<std::vector<float>, std::string>
    resample(std::span<const float> mono, std::uint32_t from_rate, std::uint32_t to_rate);

} // namespace CAM::Audio
