#include "AdaptiveAgc.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>

#include "audio/AudioMetrics.hpp"
#include "audio/OpusTranscoder.hpp"

namespace CAM::Effects {

    namespace {
        // the strength while the AGC is off
        constexpr float kOff = 0.0F;

        // this close to the desired gain (~0.01dB), the gain snaps onto it. far too small to hear, and it lets a
        // disabled AGC land on exactly unity, so audio passes through untouched
        constexpr float kSettled = 1e-3F;

        bool valid_time(float time_ms) {
            return std::isfinite(time_ms) && time_ms >= 0.0F;
        }

        // how much of the gap to the desired value is still left after one frame
        float coefficient(float time_constant_ms) {
            if (time_constant_ms <= 0.0F) {
                return 0.0F;
            }
            return std::exp(-static_cast<float>(Audio::OpusTranscoder::kFrameDurationMs) / time_constant_ms);
        }

        // the highest gain a frame can take without its peak passing kMaxPeak. never below unity: it only holds back
        // the AGC's own boost, it doesn't turn down audio that arrived that loud
        float boost_limit(float frame_peak) {
            if (frame_peak * Agc::kMaxGain <= AdaptiveAgc::kMaxPeak) {
                return Agc::kMaxGain;
            }
            return std::max(AdaptiveAgc::kMaxPeak / frame_peak, 1.0F);
        }
    } // namespace

    AdaptiveAgc::AdaptiveAgc(Audio::VoiceActivityDetector vad, const Settings& settings) noexcept
        : vad_(std::move(vad)),
          target_rms_(std::clamp(settings.target_rms_, kMinTargetRms, kMaxTargetRms)),
          attack_coefficient_(coefficient(settings.attack_ms_)),
          release_coefficient_(coefficient(settings.release_ms_)) {}

    std::expected<std::unique_ptr<AdaptiveAgc>, std::string> AdaptiveAgc::create(const Settings& settings) {
        if (!valid_time(settings.attack_ms_) || !valid_time(settings.release_ms_)) {
            return std::unexpected("AdaptiveAgc: attack and release times must be finite and not negative");
        }
        if (std::isnan(settings.target_rms_)) {
            return std::unexpected("AdaptiveAgc: the target is NaN");
        }

        auto vad = Audio::VoiceActivityDetector::create();
        if (!vad) {
            return std::unexpected("AdaptiveAgc: " + vad.error());
        }
        return std::unique_ptr<AdaptiveAgc>(new AdaptiveAgc(std::move(*vad), settings));
    }

    void AdaptiveAgc::process(std::span<float> frame) {
        if (reset_requested_.exchange(false, std::memory_order_relaxed)) {
            vad_.reset();
            gain_ = 1.0F;
            applied_gain_ = 1.0F;
            speech_frames_ = 0;
        }
        if (frame.empty()) {
            return;
        }

        const float level = Audio::rms(frame);
        // capped, since only reaching kMinSpeechFrames matters
        speech_frames_ = is_speech(frame, level) ? std::min(speech_frames_ + 1, kMinSpeechFrames) : 0;
        const float target = target_rms_.load(std::memory_order_relaxed);
        const float strength = strength_.load(std::memory_order_relaxed);

        // without speech the gain is held, so pauses and background noise aren't boosted
        float desired = gain_;
        if (strength == kOff) {
            desired = 1.0F;
        } else if (speech_frames_ == kMinSpeechFrames) {
            // the gain that would reach the target, taken only part of the way in dB. limited after, so a weaker
            // AGC still gets its share of a correction that's beyond the limits
            desired = std::clamp(std::pow(target / level, strength), Agc::kMinGain, Agc::kMaxGain);
        }
        move_gain_toward(desired);

        // the limit only holds back this frame. gain_ stays as it was adapted, so a loud click doesn't turn down the
        // words after it
        const float limit = boost_limit(Audio::peak(frame));
        const float end_gain = std::min(gain_, limit);
        apply_gain(frame, std::min(applied_gain_, limit), end_gain);
        applied_gain_ = end_gain;
    }

    void AdaptiveAgc::reset() {
        reset_requested_.store(true, std::memory_order_relaxed);
    }

    void AdaptiveAgc::set_level(int level) noexcept {
        const float strength = static_cast<float>(std::clamp(level, 0, kMaxLevel)) / static_cast<float>(kMaxLevel);
        strength_.store(strength, std::memory_order_relaxed);
    }

    void AdaptiveAgc::set_target_rms(float target_rms) noexcept {
        if (std::isnan(target_rms)) {
            return;
        }
        target_rms_.store(std::clamp(target_rms, kMinTargetRms, kMaxTargetRms), std::memory_order_relaxed);
    }

    void AdaptiveAgc::set_attack_ms(float attack_ms) noexcept {
        if (valid_time(attack_ms)) {
            attack_coefficient_.store(coefficient(attack_ms), std::memory_order_relaxed);
        }
    }

    void AdaptiveAgc::set_release_ms(float release_ms) noexcept {
        if (valid_time(release_ms)) {
            release_coefficient_.store(coefficient(release_ms), std::memory_order_relaxed);
        }
    }

    bool AdaptiveAgc::is_speech(std::span<const float> frame, float level) {
        if (frame.size() != Audio::VoiceActivityDetector::kFrameSize) {
            return false;
        }
        // asked on every frame, silent ones too, so the VAD's noise model keeps adapting
        const bool speech = vad_.is_speech(frame.first<Audio::VoiceActivityDetector::kFrameSize>());
        // the VAD keeps saying speech for a few frames after a word ends. those can be as quiet as silence and would
        // pull the gain up
        return speech && level >= Agc::kSilenceRms;
    }

    void AdaptiveAgc::move_gain_toward(float desired) {
        // smoothed as 1/gain^2, which is the speech's power relative to the target, the way an RMS meter averages
        // power: loud frames weigh in fully, while a near-silent one can only lift the gain a little. so the target is
        // the RMS of the speech, and moving the target moves the output by the same amount
        const float coefficient = desired < gain_ ? attack_coefficient_.load(std::memory_order_relaxed)
                                                  : release_coefficient_.load(std::memory_order_relaxed);
        const float power = 1.0F / (gain_ * gain_);
        const float desired_power = 1.0F / (desired * desired);
        gain_ = 1.0F / std::sqrt(desired_power + (coefficient * (power - desired_power)));

        if (std::abs(gain_ - desired) <= desired * kSettled) {
            gain_ = desired;
        }
    }

    void AdaptiveAgc::apply_gain(std::span<float> frame, float start_gain, float end_gain) {
        if (start_gain == 1.0F && end_gain == 1.0F) {
            return;
        }

        // a straight line from the gain the last frame ended on, so the gain doesn't step at a frame boundary unless the
        // peak limit cut start_gain. no clamping needed: that limit already keeps every boosted sample under kMaxPeak
        const float step = (end_gain - start_gain) / static_cast<float>(frame.size());
        for (auto [index, sample] : std::views::enumerate(frame)) {
            sample *= start_gain + (step * static_cast<float>(index + 1));
        }
    }

} // namespace CAM::Effects
