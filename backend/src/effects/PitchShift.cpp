#include "PitchShift.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <ranges>
#include <utility>

#include <signalsmith-stretch/signalsmith-stretch.h>

#include "audio/OpusTranscoder.hpp"

namespace CAM::Effects {

    namespace {
        constexpr float kMsPerSecond = 1000.0F;
        constexpr float kSamplesPerMs = static_cast<float>(Audio::OpusTranscoder::kSampleRate) / kMsPerSecond;

        int to_samples(float milliseconds) {
            return static_cast<int>(std::lround(milliseconds * kSamplesPerMs));
        }

        // how far the crossfade moves in one sample
        constexpr float kCrossfadeStep = 1.0F / (PitchShift::kCrossfadeMs * kSamplesPerMs);

        // the default constructor seeds from std::random_device, which can throw. the random numbers are only used for
        // time stretches past 2x, never for a pitch shift, so any seed gives the same audio
        constexpr long kSeed = 0;
    } // namespace

    struct PitchShift::Stretcher {
        signalsmith::stretch::SignalsmithStretch<float> stretch_{kSeed};
    };

    std::expected<std::unique_ptr<PitchShift>, std::string> PitchShift::create(const Settings& settings) {
        if (settings.semitones_ < -kMaxSemitones || settings.semitones_ > kMaxSemitones) {
            return std::unexpected(std::format("PitchShift: the shift must be within ±{} semitones, not {}",
                                               kMaxSemitones, settings.semitones_));
        }

        // configure() allocates everything the stretcher needs, so process() doesn't
        auto stretcher = std::make_unique<Stretcher>();
        stretcher->stretch_.configure(Audio::OpusTranscoder::kChannels, to_samples(kBlockMs), to_samples(kIntervalMs));
        // formants follow the pitch unless compensated for, which is what makes a chipmunk voice
        stretcher->stretch_.setFormantFactor(1.0F, true);
        return std::unique_ptr<PitchShift>(new PitchShift(std::move(stretcher), settings.semitones_));
    }

    PitchShift::PitchShift(std::unique_ptr<Stretcher> stretcher, int semitones)
        : stretcher_(std::move(stretcher)),
          latency_samples_(stretcher_->stretch_.inputLatency() + stretcher_->stretch_.outputLatency()),
          shifted_(Audio::OpusTranscoder::kFrameSize), semitones_(semitones) {
        restart();
    }

    PitchShift::~PitchShift() = default;

    void PitchShift::process(std::span<float> frame) {
        if (reset_requested_.exchange(false, std::memory_order_relaxed)) {
            restart();
        }
        apply_semitones(semitones_.load(std::memory_order_relaxed));

        // in pieces that fit shifted_, so longer frames need no more room
        while (!frame.empty()) {
            const std::span<float> dry = frame.first(std::min(frame.size(), shifted_.size()));
            const std::span<float> shifted = std::span(shifted_).first(dry.size());

            // fed even while off, so turning it on carries on from the voice so far instead of starting from nothing.
            // one buffer per channel, and the call has one
            const std::array<const float*, 1> inputs = {dry.data()};
            const std::array<float*, 1> outputs = {shifted.data()};
            const auto length = static_cast<int>(dry.size());
            stretcher_->stretch_.process(inputs, length, outputs, length);

            mix(dry, shifted);
            frame = frame.subspan(dry.size());
        }
    }

    void PitchShift::reset() {
        reset_requested_.store(true, std::memory_order_relaxed);
    }

    void PitchShift::set_semitones(int semitones) noexcept {
        semitones_.store(std::clamp(semitones, -kMaxSemitones, kMaxSemitones), std::memory_order_relaxed);
    }

    void PitchShift::restart() {
        stretcher_->stretch_.reset();
        applied_semitones_ = semitones_.load(std::memory_order_relaxed);
        stretcher_->stretch_.setTransposeSemitones(static_cast<float>(applied_semitones_));
        wet_ = applied_semitones_ == 0 ? 0.0F : 1.0F;
    }

    void PitchShift::apply_semitones(int semitones) {
        if (semitones == applied_semitones_) {
            return;
        }
        // turning it off keeps the last shift, so the voice fading out stays shifted
        if (semitones != 0) {
            stretcher_->stretch_.setTransposeSemitones(static_cast<float>(semitones));
        }
        applied_semitones_ = semitones;
    }

    void PitchShift::mix(std::span<float> dry, std::span<const float> shifted) {
        const float target = applied_semitones_ == 0 ? 0.0F : 1.0F;
        if (wet_ == target) {
            if (wet_ == 1.0F) {
                std::ranges::copy(shifted, dry.begin());
            }
            return;
        }
        for (auto [index, sample] : std::views::enumerate(dry)) {
            if (wet_ != target) {
                wet_ = target > wet_ ? std::min(wet_ + kCrossfadeStep, target) : std::max(wet_ - kCrossfadeStep, target);
            }
            if (wet_ == 1.0F) {
                sample = shifted[static_cast<size_t>(index)];
            } else if (wet_ > 0.0F) {
                // equal power: the two voices are latency_samples() apart, so they don't line up and their levels add
                // like noise rather than like copies of one signal
                const float angle = wet_ * std::numbers::pi_v<float> / 2.0F;
                sample = (std::cos(angle) * sample) + (std::sin(angle) * shifted[static_cast<size_t>(index)]);
            }
        }
    }

} // namespace CAM::Effects
