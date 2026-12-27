#pragma once

#include <span>

#include "effects/Effect.hpp"

namespace CAM::Effects {

    // baseline automatic gain control: scales each frame so its RMS level moves to a target.
    // every frame is handled on its own, with no smoothing between frames, so the gain can jump.
    class Agc final : public Effect {
    public:
        // -20dBFS, a common speech level for calls that leaves headroom for peaks. not tuned yet
        static constexpr float kDefaultTargetRms = 0.1F;

        // +20dB. lifts quiet speech without turning background noise too high
        static constexpr float kMaxGain = 10.0F;

        // -20dB. enough to tame shouting, so loud frames aren't reduced to nothing
        static constexpr float kMinGain = 0.1F;

        // -60dBFS. quieter frames are treated as silence and left alone, since dividing by ~0 explodes the gain
        static constexpr float kSilenceRms = 0.001F;

        // for make_effect, which picks the effect by its settings type
        struct Settings {
            float target_rms_ = kDefaultTargetRms;
        };

        // the target is clamped to (kSilenceRms, 1], the range an RMS level can usefully take
        explicit Agc(float target_rms = kDefaultTargetRms) noexcept;

        void process(std::span<float> frame) override;

        // no state is kept between frames, so there's nothing to clear
        void reset() override {}

        [[nodiscard]] float target_rms() const noexcept { return target_rms_; }

    private:
        float target_rms_;
    };

} // namespace CAM::Effects
