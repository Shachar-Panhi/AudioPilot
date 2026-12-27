#pragma once

#include <atomic>
#include <expected>
#include <memory>
#include <span>
#include <string>

#include "audio/VoiceActivityDetector.hpp"
#include "commands/CommandParser.hpp"
#include "effects/Agc.hpp"
#include "effects/Effect.hpp"

namespace CAM::Effects {

    // automatic gain control for a live call. it moves speech toward a target RMS level within Agc's gain limits, by as
    // much of the way as set_level() asks for, but:
    //   - it adapts only on speech (VoiceActivityDetector) and holds the gain through pauses, so noise isn't pumped up
    //   - the gain falls quickly when speech gets louder (attack) and rises slowly when it gets quieter (release),
    //     and it's ramped sample by sample, so it doesn't jump
    //   - it never boosts a frame's peak past kMaxPeak, so a sudden loud word isn't clipped before the attack catches up.
    //     that's the one place the gain can drop at once, since a step is better than clipping
    // the setters and reset() can be called from any thread while process() runs on the RTP thread. they're picked up
    // at the start of the next frame.
    class AdaptiveAgc final : public Effect {
    public:
        // the targets set_target_rms() takes: -26dBFS to -14dBFS, 6dB either side of Agc's default target.
        // speech peaks reach ~15dB above its RMS, so louder targets would keep running into kMaxPeak
        static constexpr float kMinTargetRms = 0.05F;
        static constexpr float kMaxTargetRms = 0.2F;

        // the top of the "agc <level>" scale
        static constexpr int kMaxLevel = Commands::CommandParser::kMaxAgc;

        // tuned on the recorded clips. 50ms turns a sudden loud word down within its first syllable. 20ms levelled
        // barely better but moved the gain more between frames, and 100ms let loud words through for twice as long
        static constexpr float kDefaultAttackMs = 50.0F;

        // tuned on the recorded clips. 250ms catches up with a new or quieter talker within about a second of speech.
        // 500ms left the first sentence after a reset ~5dB quieter, and shorter times levelled barely better but made
        // the gain swell more between syllables
        static constexpr float kDefaultReleaseMs = 250.0F;

        // speech only counts once it has lasted this many frames (60ms), so a click or tap the VAD mistakes for speech
        // doesn't turn the gain down for the words after it. tuned on bursts in the recorded pauses: 2 frames let more
        // of a short bump through, and 4 or more slowed down how fast the gain settles on a new talker
        static constexpr int kMinSpeechFrames = 3;

        // -1dBFS, the usual headroom for lossy codecs like Opus, whose decoded peaks can overshoot the input's
        static constexpr float kMaxPeak = 0.89F;

        // the times are time constants of the smoothed speech power the gain is set from: in one, it closes all but
        // 1/e (~37%) of its gap. 0 is instant
        struct Settings {
            float target_rms_ = Agc::kDefaultTargetRms;
            float attack_ms_ = kDefaultAttackMs;   // speech got louder: how fast the gain falls
            float release_ms_ = kDefaultReleaseMs; // speech got quieter: how fast the gain rises
        };

        // fails if the VAD can't be created, the target is NaN, or a time is negative or not finite.
        // the target is clamped like set_target_rms()
        static std::expected<std::unique_ptr<AdaptiveAgc>, std::string> create(const Settings& settings);
        static std::expected<std::unique_ptr<AdaptiveAgc>, std::string> create() { return create(Settings{}); }

        ~AdaptiveAgc() override = default;

        // other threads keep a pointer to it to change the target, so it can't move
        AdaptiveAgc(const AdaptiveAgc&) = delete;
        AdaptiveAgc& operator=(const AdaptiveAgc&) = delete;
        AdaptiveAgc(AdaptiveAgc&&) = delete;
        AdaptiveAgc& operator=(AdaptiveAgc&&) = delete;

        // frames other than VoiceActivityDetector::kFrameSize long can't be checked for speech, so the gain doesn't
        // adapt on them
        void process(std::span<float> frame) override;

        // forgets the speech heard so far and goes back to unity gain, like a new AdaptiveAgc. the target stays.
        // the gain then needs about a second of speech to settle again
        void reset() override;

        // for "agc <level>": how much of the correction toward the target is applied, as level / kMaxLevel of it in dB.
        // so kMaxLevel brings speech all the way to the target, kMaxLevel / 2 halfway (the standard amount), and less
        // only a little. 0 turns the AGC off: the gain glides back to unity and stays there. like any adapting, the
        // gain only moves toward a new amount while there's speech
        void set_level(int level) noexcept;

        // clamped to [kMinTargetRms, kMaxTargetRms]. NaN is ignored
        void set_target_rms(float target_rms) noexcept;

        // change the times create() was given, e.g. for testbed experiments. invalid times (negative, NaN or
        // infinite) are ignored
        void set_attack_ms(float attack_ms) noexcept;
        void set_release_ms(float release_ms) noexcept;

        [[nodiscard]] float target_rms() const noexcept { return target_rms_.load(std::memory_order_relaxed); }

        // the share of the correction applied, from 0 (off) to 1 (all of it), which is how a new AGC starts
        [[nodiscard]] float strength() const noexcept { return strength_.load(std::memory_order_relaxed); }

    private:
        AdaptiveAgc(Audio::VoiceActivityDetector vad, const Settings& settings) noexcept;

        [[nodiscard]] bool is_speech(std::span<const float> frame, float level);
        void move_gain_toward(float desired);
        static void apply_gain(std::span<float> frame, float start_gain, float end_gain);

        Audio::VoiceActivityDetector vad_;

        // only touched by process()
        float gain_ = 1.0F;         // the gain adapted to the speech so far
        float applied_gain_ = 1.0F; // the gain the last frame ended on, which the peak limit may have held below gain_
        int speech_frames_ = 0;     // speech frames in a row, up to the current one

        // set from other threads, read once per frame. lock-free because process() must not block, and relaxed
        // because nothing else is published through them
        static_assert(std::atomic<float>::is_always_lock_free);
        std::atomic<float> target_rms_;
        std::atomic<float> strength_{1.0F}; // 0 while off
        std::atomic<float> attack_coefficient_;
        std::atomic<float> release_coefficient_;
        std::atomic<bool> reset_requested_{false};
    };

} // namespace CAM::Effects
