#pragma once

#include "audio/OpusTranscoder.hpp"
#include "commands/CommandRouter.hpp"
#include "effects/AdaptiveAgc.hpp"
#include "effects/Effect.hpp"
#include "effects/Mixer.hpp"
#include "effects/MixingSampleLoader.hpp"
#include "effects/PitchShift.hpp"
#include <rtc/rtc.hpp>

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace CAM::Call {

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
        create(std::string session_id, std::shared_ptr<const Effects::MixingSamples> mixing_samples);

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
        std::expected<void, std::string> apply_command(const Commands::EffectCommand& command);

        // the effects of whoever hears this pipeline. on the io thread, like apply_command()
        [[nodiscard]] const EffectState& effect_state() const noexcept { return effect_state_; }

        // whose voice this carries
        [[nodiscard]] const std::string& session_id() const noexcept { return session_id_; }

    private:
        using Frame = std::array<float, Audio::OpusTranscoder::kDecodedPacketSize>;

        CallPipeline(std::string session_id, Audio::OpusTranscoder transcoder,
                     std::unique_ptr<Effects::PitchShift> pitch, std::unique_ptr<Effects::AdaptiveAgc> agc,
                     std::unique_ptr<Effects::Mixer> mixer);

        Frame decode_voice(std::span<const uint8_t> payload, bool mute_voice);
        void set_pitch(int semitones);
        void set_agc_level(int level);
        std::expected<void, std::string> set_mixing(std::string_view object);
        void reset_effects();

        std::string session_id_;
        Audio::OpusTranscoder transcoder_; // its own, since Opus carries state from one packet to the next
        bool was_muted_ = false;

        // owned as themselves, since the commands change them through their own setters while process() runs.
        // built once and never replaced
        std::unique_ptr<Effects::PitchShift> pitch_;
        std::unique_ptr<Effects::AdaptiveAgc> agc_;
        std::unique_ptr<Effects::Mixer> mixer_;
        // the same effects, in the order process() runs them. never changed, so process() runs them without a lock.
        // declared after them, since it's made from them
        std::vector<Effects::Effect*> effects_;

        EffectState effect_state_; // changed by apply_command() as effects are turned on and off
    };
}
