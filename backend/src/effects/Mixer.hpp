#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "effects/Effect.hpp"
#include "effects/MixingSampleLoader.hpp"

namespace CAM::Effects {

    // mixes a looping sound, like rain for "mixing rain", into every frame. the sound wraps back to its start when it
    // ends, and the sum is soft clipped so loud peaks bend toward ±1 instead of clipping harshly.
    // it's built with every sound it can play, and plays none until set_sound() picks one.
    // set_sound(), stop() and reset() can be called from any thread while process() runs on the RTP thread. they're
    // picked up at the start of the next frame.
    class Mixer final : public Effect {
    public:
        // the sounds in src/effects/sounds are levelled to sit well under speech at Agc::kDefaultTargetRms, so they play
        // as recorded. not tuned on a live call yet
        static constexpr float kDefaultGain = 1.0F;

        // -3dBFS. speech at Agc::kDefaultTargetRms peaks ~15dB above it (~0.56), so it passes untouched. only louder
        // peaks, and voice plus sound adding up past it, are bent
        static constexpr float kSoftClipKnee = 0.7F;

        struct Settings {
            // the sounds set_sound() can pick, e.g. from load_mixing_samples(). shared and never changed, so the mixer
            // doesn't copy them. null means none
            std::shared_ptr<const MixingSamples> sounds_;
            float gain_ = kDefaultGain;
        };

        // fails if the gain is negative or not finite
        static std::expected<std::unique_ptr<Mixer>, std::string> create(const Settings& settings);

        ~Mixer() override = default;

        // other threads keep a pointer to it to change the sound, so it can't move
        Mixer(const Mixer&) = delete;
        Mixer& operator=(const Mixer&) = delete;
        Mixer(Mixer&&) = delete;
        Mixer& operator=(Mixer&&) = delete;

        // adds the next frame's worth of the sound, carrying on from where the last frame stopped. leaves the frame
        // alone while paused or while no sound plays
        void process(std::span<float> frame) override;

        // starts the sound over from the beginning
        void reset() override;

        // for "mixing <object>": plays that sound from its start in place of the current one, even if it's the same.
        // fails if there's no such sound, or it's empty or has a sample that isn't finite, and the current one plays on
        std::expected<void, std::string> set_sound(std::string_view name);

        // no sound until set_sound() picks one
        void stop() noexcept;

        // while paused, process() leaves the frame alone and the sound waits where it was. set once per frame, so only
        // from the thread that calls process()
        void set_paused(bool paused) noexcept { paused_ = paused; }

        // samples up to kSoftClipKnee pass unchanged. past it, tanh bends them toward ±1 with no corner at the knee,
        // so the result never goes past ±1
        [[nodiscard]] static float soft_clip(float sample) noexcept;

        [[nodiscard]] float gain() const noexcept { return gain_; }

    private:
        // past any sound, so it plays nothing
        static constexpr std::uint32_t kNoSound = std::numeric_limits<std::uint32_t>::max();

        struct Sound {
            std::string_view name_;
            const std::vector<float>* samples_;
        };

        Mixer(std::shared_ptr<const MixingSamples> samples, std::vector<Sound> sounds, float gain) noexcept;

        void request(std::uint32_t sound) noexcept;

        std::shared_ptr<const MixingSamples> samples_; // keeps sounds_ alive
        std::vector<Sound> sounds_;                    // numbered by their place here
        float gain_;

        // only touched on the thread that runs process()
        const std::vector<float>* playing_ = nullptr; // null while no sound plays
        size_t position_ = 0;                         // the sound's next sample
        std::uint64_t applied_request_ = kNoSound;
        bool paused_ = false;

        // the sound to play and a count of the times it was asked to start, in one value: with two, a frame could take
        // a new sound without its start, and carry on past the end of a shorter one. relaxed, because the sounds were
        // all published before the mixer was shared
        std::atomic<std::uint64_t> request_{kNoSound};
    };

} // namespace CAM::Effects
