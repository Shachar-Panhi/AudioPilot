#pragma once

#include <cstddef>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "dsp/Effect.hpp"

namespace CAM::DSP {

    // mixes a looping sound, like rain for "mixing rain", into every frame. the sound wraps back to its start when it
    // ends, and the sum is soft clipped so loud peaks bend toward ±1 instead of clipping harshly
    class Mixer final : public Effect {
    public:
        // the sounds in src/dsp/sounds are levelled to sit well under speech at Agc::kDefaultTargetRms, so they play
        // as recorded. not tuned on a live call yet
        static constexpr float kDefaultGain = 1.0F;

        // -3dBFS. speech at Agc::kDefaultTargetRms peaks ~15dB above it (~0.56), so it passes untouched. only louder
        // peaks, and voice plus sound adding up past it, are bent
        static constexpr float kSoftClipKnee = 0.7F;

        struct Settings {
            // mono at OpusTranscoder::kSampleRate, e.g. from load_mixing_samples(). shared and never changed, so
            // building a mixer doesn't copy the sound
            std::shared_ptr<const std::vector<float>> samples_;
            float gain_ = kDefaultGain;
        };

        // fails if there's no sound (null or empty), a sample isn't finite, or the gain is negative or not finite
        static std::expected<Mixer, std::string> create(Settings settings);

        // adds the next frame's worth of the sound, carrying on from where the last frame stopped
        void process(std::span<float> frame) override;

        // starts the sound over from the beginning
        void reset() override { position_ = 0; }

        // samples up to kSoftClipKnee pass unchanged. past it, tanh bends them toward ±1 with no corner at the knee,
        // so the result never goes past ±1
        [[nodiscard]] static float soft_clip(float sample) noexcept;

        [[nodiscard]] float gain() const noexcept { return gain_; }

    private:
        Mixer(std::shared_ptr<const std::vector<float>> samples, float gain) noexcept;

        std::shared_ptr<const std::vector<float>> samples_;
        float gain_;
        size_t position_ = 0; // the sound's next sample
    };

} // namespace CAM::DSP
