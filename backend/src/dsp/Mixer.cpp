#include "Mixer.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace CAM::DSP {

    std::expected<Mixer, std::string> Mixer::create(Settings settings) {
        if (!settings.samples_ || settings.samples_->empty()) {
            return std::unexpected("Mixer: there's no sound to mix");
        }
        if (!std::ranges::all_of(*settings.samples_, [](float sample) { return std::isfinite(sample); })) {
            return std::unexpected("Mixer: the sound has a sample that isn't a finite number");
        }
        if (!std::isfinite(settings.gain_) || settings.gain_ < 0.0F) {
            return std::unexpected("Mixer: the gain must be a finite number of at least 0");
        }
        return Mixer(std::move(settings.samples_), settings.gain_);
    }

    Mixer::Mixer(std::shared_ptr<const std::vector<float>> samples, float gain) noexcept
        : samples_(std::move(samples)), gain_(gain) {}

    void Mixer::process(std::span<float> frame) {
        const std::vector<float>& sound = *samples_;
        for (float& sample : frame) {
            sample = soft_clip(sample + (gain_ * sound[position_]));
            if (++position_ == sound.size()) {
                position_ = 0;
            }
        }
    }

    float Mixer::soft_clip(float sample) noexcept {
        const float magnitude = std::abs(sample);
        if (magnitude <= kSoftClipKnee) {
            return sample;
        }
        // tanh starts with slope 1, like the straight part below the knee, and levels off at the headroom left
        constexpr float kHeadroom = 1.0F - kSoftClipKnee;
        return std::copysign(kSoftClipKnee + (kHeadroom * std::tanh((magnitude - kSoftClipKnee) / kHeadroom)), sample);
    }

} // namespace CAM::DSP
