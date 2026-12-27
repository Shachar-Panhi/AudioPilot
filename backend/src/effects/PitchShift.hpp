#pragma once

#include <atomic>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "commands/CommandParser.hpp"
#include "effects/Effect.hpp"

namespace CAM::Effects {

    // shifts the pitch of a voice by whole semitones, keeping its speed and its formants, so it sounds like the same
    // person speaking higher or lower rather than a chipmunk or a giant. built on Signalsmith Stretch.
    // the shifted voice comes out latency_samples() late. at 0 semitones the audio passes through untouched and on time,
    // and turning the shift on or off crossfades between the two, so there's no click.
    // set_semitones() and reset() can be called from any thread while process() runs on the RTP thread. they're picked
    // up at the start of the next frame.
    class PitchShift final : public Effect {
    public:
        // the "pitch <offset>" limit
        static constexpr int kMaxSemitones = Commands::CommandParser::kMaxPitch;

        // the window each slice of audio is analysed over, which is also the delay. tuned on the recorded clips and on
        // deeper and higher versions of them: shorter windows can't separate the close harmonics of a low voice, which
        // then turns rough and loses its pitch (40ms already did on a 90Hz voice shifted down), and longer ones only
        // add delay. 44ms keeps the pitch about as well as the library's default 120ms on a typical voice, though a
        // deep voice shifted down is still rougher
        static constexpr float kBlockMs = 44.0F;

        // how often a new window starts. a third of the window kept the pitch steadier than the library's usual
        // quarter at a window this short, and works out to about one per frame
        static constexpr float kIntervalMs = kBlockMs / 3.0F;

        // one frame. long enough that switching between the on-time and the late voice doesn't click, and short enough
        // that the two aren't heard together for long. not tuned on a live call yet
        static constexpr float kCrossfadeMs = 20.0F;

        struct Settings {
            int semitones_ = 0; // 0 passes the audio through
        };

        // fails if the semitones are beyond ±kMaxSemitones
        static std::expected<std::unique_ptr<PitchShift>, std::string> create(const Settings& settings);
        static std::expected<std::unique_ptr<PitchShift>, std::string> create() { return create(Settings{}); }

        ~PitchShift() override;

        // other threads keep a pointer to it to change the pitch, so it can't move
        PitchShift(const PitchShift&) = delete;
        PitchShift& operator=(const PitchShift&) = delete;
        PitchShift(PitchShift&&) = delete;
        PitchShift& operator=(PitchShift&&) = delete;

        void process(std::span<float> frame) override;

        // drops the audio buffered so far and starts over like a new PitchShift. the semitones stay. it's immediate,
        // with no crossfade
        void reset() override;

        // for "pitch <offset>". clamped to ±kMaxSemitones. 0 turns the shift off
        void set_semitones(int semitones) noexcept;

        [[nodiscard]] int semitones() const noexcept { return semitones_.load(std::memory_order_relaxed); }

        // how late the shifted voice comes out
        [[nodiscard]] int latency_samples() const noexcept { return latency_samples_; }

    private:
        struct Stretcher; // keeps the library's header out of this one
        PitchShift(std::unique_ptr<Stretcher> stretcher, int semitones);

        void restart();
        void apply_semitones(int semitones);
        void mix(std::span<float> dry, std::span<const float> shifted);

        std::unique_ptr<Stretcher> stretcher_;
        int latency_samples_;

        // only touched by process()
        std::vector<float> shifted_; // the stretcher can't write over the audio it reads, so it writes here
        int applied_semitones_ = 0;
        float wet_ = 0.0F; // how far the crossfade is toward the shifted voice, from 0 (dry) to 1

        // set from other threads, read once per frame. relaxed because nothing else is published through them
        std::atomic<int> semitones_;
        std::atomic<bool> reset_requested_{false};
    };

} // namespace CAM::Effects
