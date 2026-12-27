#include "Agc.hpp"

#include <algorithm>

#include "audio/AudioMetrics.hpp"

namespace CAM::Effects {

    Agc::Agc(float target_rms) noexcept
        : target_rms_(std::clamp(target_rms, kSilenceRms, 1.0F)) {}

    void Agc::process(std::span<float> frame) {
        const float level = Audio::rms(frame);
        if (level < kSilenceRms) {
            return;
        }

        const float gain = std::clamp(target_rms_ / level, kMinGain, kMaxGain);

        // clamped so a boosted peak clips at full scale instead of wrapping when it's encoded
        for (float& sample : frame) {
            sample = std::clamp(sample * gain, -1.0F, 1.0F);
        }
    }

} // namespace CAM::Effects
