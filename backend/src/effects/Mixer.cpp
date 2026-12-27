#include "Mixer.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <utility>

namespace CAM::Effects {

    namespace {
        // a request holds the sound in its low half and the count of starts in its high half, where it can wrap freely
        constexpr std::uint64_t kOneStart = std::uint64_t{1} << 32U;
        constexpr std::uint64_t kSoundMask = kOneStart - 1;

        std::uint32_t sound_of(std::uint64_t request) {
            return static_cast<std::uint32_t>(request & kSoundMask);
        }

        // a new count, so even the sound already playing starts over
        std::uint64_t next_request(std::uint64_t current, std::uint32_t sound) {
            return ((current & ~kSoundMask) + kOneStart) | sound;
        }
    } // namespace

    std::expected<std::unique_ptr<Mixer>, std::string> Mixer::create(const Settings& settings) {
        if (!std::isfinite(settings.gain_) || settings.gain_ < 0.0F) {
            return std::unexpected("Mixer: the gain must be a finite number of at least 0");
        }

        std::vector<Sound> sounds;
        if (settings.sounds_) {
            for (const auto& [name, samples] : settings.sounds_->sounds_) {
                if (samples) {
                    sounds.push_back({.name_ = name, .samples_ = samples.get()});
                }
            }
        }
        return std::unique_ptr<Mixer>(new Mixer(settings.sounds_, std::move(sounds), settings.gain_));
    }

    Mixer::Mixer(std::shared_ptr<const MixingSamples> samples, std::vector<Sound> sounds, float gain) noexcept
        : samples_(std::move(samples)), sounds_(std::move(sounds)), gain_(gain) {}

    void Mixer::process(std::span<float> frame) {
        const std::uint64_t request = request_.load(std::memory_order_relaxed);
        if (request != applied_request_) {
            applied_request_ = request;
            const std::uint32_t sound = sound_of(request);
            playing_ = sound < sounds_.size() ? sounds_[sound].samples_ : nullptr;
            position_ = 0;
        }
        if (paused_ || playing_ == nullptr) {
            return;
        }

        const std::vector<float>& sound = *playing_;
        for (float& sample : frame) {
            sample = soft_clip(sample + (gain_ * sound[position_]));
            if (++position_ == sound.size()) {
                position_ = 0;
            }
        }
    }

    void Mixer::reset() {
        request_.fetch_add(kOneStart, std::memory_order_relaxed);
    }

    std::expected<void, std::string> Mixer::set_sound(std::string_view name) {
        const auto found = std::ranges::find(sounds_, name, &Sound::name_);
        if (found == sounds_.end()) {
            return std::unexpected(std::format("Mixer: there's no {} sound", name));
        }
        // checked here rather than in create(), so one bad sound doesn't keep the others from playing
        const std::vector<float>& samples = *found->samples_;
        if (samples.empty()) {
            return std::unexpected(std::format("Mixer: the {} sound is empty", name));
        }
        if (!std::ranges::all_of(samples, [](float sample) { return std::isfinite(sample); })) {
            return std::unexpected(std::format("Mixer: the {} sound has a sample that isn't a finite number", name));
        }
        request(static_cast<std::uint32_t>(std::distance(sounds_.begin(), found)));
        return {};
    }

    void Mixer::stop() noexcept {
        request(kNoSound);
    }

    void Mixer::request(std::uint32_t sound) noexcept {
        std::uint64_t current = request_.load(std::memory_order_relaxed);
        while (!request_.compare_exchange_weak(current, next_request(current, sound), std::memory_order_relaxed)) {
            // current now holds what another thread wrote, so try again from it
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

} // namespace CAM::Effects
