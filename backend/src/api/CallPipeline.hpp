#pragma once

#include "CommandRouter.hpp"
#include "OpusTranscoder.hpp"
#include "dsp/AdaptiveAgc.hpp"
#include "dsp/Effect.hpp"
#include "dsp/MixingSampleLoader.hpp"
#include "dsp/PitchShift.hpp"
#include <rtc/rtc.hpp>

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace CAM::API {

    // the effects a user has on, which live in their incoming pipeline. nullopt means off
    struct EffectState {
        std::optional<int> agc_;
        std::optional<int> pitch_;
        std::optional<std::string_view> mixing_; // points into CommandParser::kMixingObjects
        bool operator==(const EffectState&) const = default;
    };

    // one direction of a call: decodes each packet of the source user, and encodes it again for their partner.
    // effects can only change decoded audio, so they go between the two steps.
    // process() runs on the source's libdatachannel thread, one packet at a time
    class CallPipeline {
    public:
        // -100dBFS. a quieter frame counts as silence, which gets no mixing sound. Opus decodes digital silence (PTT, or
        // a muted mic) to about -110dBFS rather than exactly 0, and a room heard through a mic should be well above
        // this. check on a real call that the sound doesn't cut in and out in a quiet room
        static constexpr float kSilenceRms = 1e-5F;

        // session_id is the source user's, for the logs. mixing_samples are the sounds "mixing <object>" can play,
        // and null means none can
        static std::expected<std::unique_ptr<CallPipeline>, std::string>
        create(std::string session_id, std::shared_ptr<const DSP::MixingSamples> mixing_samples);

        ~CallPipeline() = default;

        CallPipeline(const CallPipeline&) = delete;
        CallPipeline& operator=(const CallPipeline&) = delete;
        CallPipeline(CallPipeline&&) = delete;
        CallPipeline& operator=(CallPipeline&&) = delete;

        // the same header with newly encoded audio, silent if muted or undecodable. nullopt means drop it:
        // never send the original instead, it could leak what was said during PTT
        std::optional<rtc::binary> process(const rtc::binary& packet, bool mute_voice);

        // changes the effects for whoever hears this pipeline. runs on the io thread while process() runs, so each
        // effect must take changes safely. the error is the reason for the listener, e.g. an effect that's missing
        std::expected<void, std::string> apply_command(const EffectCommand& command);

        // the effects of whoever hears this pipeline. on the io thread, like apply_command()
        [[nodiscard]] const EffectState& effects() const noexcept { return effects_; }

        // whose voice this carries
        [[nodiscard]] const std::string& session_id() const noexcept { return session_id_; }

    private:
        using Frame = std::array<float, OpusTranscoder::kDecodedPacketSize>;

        CallPipeline(std::string session_id, OpusTranscoder transcoder, std::unique_ptr<DSP::PitchShift> pitch,
                     std::unique_ptr<DSP::AdaptiveAgc> agc, std::shared_ptr<const DSP::MixingSamples> mixing_samples) noexcept;

        Frame decode_voice(std::span<const uint8_t> payload, bool mute_voice);
        void set_pitch(int semitones);
        void set_agc_level(int level);
        std::expected<void, std::string> set_mixing(std::string_view object);
        void replace_mixer(std::unique_ptr<DSP::Effect> mixer);
        void reset_effects();

        std::string session_id_;
        OpusTranscoder transcoder_; // its own, since Opus carries state from one packet to the next
        bool was_muted_ = false;
        std::unique_ptr<DSP::PitchShift> pitch_; // never replaced, like the AGC, since its shift can be set while process() runs
        std::unique_ptr<DSP::AdaptiveAgc> agc_; // never replaced, since its level can be set while process() runs
        std::shared_ptr<const DSP::MixingSamples> mixing_samples_;

        // swapped by commands while process() uses it, so both hold the lock, only briefly
        std::mutex mixer_mutex_;
        std::unique_ptr<DSP::Effect> mixer_; // null while nothing is mixed in
        EffectState effects_; // changed by apply_command() as effects join the pipeline
    };
}
