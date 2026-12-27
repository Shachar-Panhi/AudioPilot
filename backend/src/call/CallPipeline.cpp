#include "CallPipeline.hpp"
#include "../ThirdParty/RtpCpp/RtpPacket.hpp"
#include "audio/AudioMetrics.hpp"
#include "effects/EffectFactory.hpp"
#include "webrtc/PeerConnection.hpp"

#include <algorithm>
#include <format>
#include <spdlog/spdlog.h>
#include <type_traits>
#include <utility>

namespace CAM::Call {

    CallPipeline::CallPipeline(std::string session_id, Audio::OpusTranscoder transcoder,
                               std::unique_ptr<Effects::PitchShift> pitch, std::unique_ptr<Effects::AdaptiveAgc> agc,
                               std::unique_ptr<Effects::Mixer> mixer)
        : session_id_(std::move(session_id)), transcoder_(std::move(transcoder)), pitch_(std::move(pitch)),
          agc_(std::move(agc)), mixer_(std::move(mixer)),
          // the pitch shift first, so the AGC levels the voice as it's heard, which makes up for upward shifts coming
          // out quieter. the AGC before the mixer, so it levels only the partner's voice. the mixer last, so its sound
          // is neither shifted nor levelled, and its soft clip is the last step
          effects_{pitch_.get(), agc_.get(), mixer_.get()} {}

    std::expected<std::unique_ptr<CallPipeline>, std::string>
    CallPipeline::create(std::string session_id, std::shared_ptr<const Effects::MixingSamples> mixing_samples) {
        auto transcoder = Audio::OpusTranscoder::create();
        if (!transcoder) {
            return std::unexpected("CallPipeline: failed to create OpusTranscoder - " + transcoder.error());
        }
        // at 0 semitones, so it starts off
        auto pitch = Effects::make_effect_as<Effects::PitchShift>(Effects::PitchShift::Settings{});
        if (!pitch) {
            return std::unexpected("CallPipeline: failed to create the pitch shift - " + pitch.error());
        }
        auto agc = Effects::make_effect_as<Effects::AdaptiveAgc>(Effects::AdaptiveAgc::Settings{});
        if (!agc) {
            return std::unexpected("CallPipeline: failed to create the AGC - " + agc.error());
        }
        // every effect starts off
        (*agc)->set_level(0);
        // plays nothing until a sound is picked
        auto mixer = Effects::make_effect_as<Effects::Mixer>(
            Effects::Mixer::Settings{.sounds_ = std::move(mixing_samples)});
        if (!mixer) {
            return std::unexpected("CallPipeline: failed to create the mixer - " + mixer.error());
        }

        return std::unique_ptr<CallPipeline>(new CallPipeline(std::move(session_id), std::move(*transcoder),
                                                              std::move(*pitch), std::move(*agc), std::move(*mixer)));
    }

    std::optional<rtc::binary> CallPipeline::process(const rtc::binary& packet, bool mute_voice) {
        if (packet.size() > RtpCpp::kMaxRtpPacketSize) {
            spdlog::warn("[{}] Call: RTP packet too big ({})", session_id_, packet.size());
            return std::nullopt;
        }

        // filled through buffer(), because the constructor that takes one overwrites the version bits
        RtpCpp::StaticRtpPacket rtp;
        std::ranges::copy(packet, std::as_writable_bytes(std::span(rtp.buffer())).begin());

        // RtpCpp only asserts that padding fits after a header extension, so in release builds the size can wrap
        if (rtp.parse(packet.size()) != RtpCpp::Result::kSuccess || rtp.get_payload_size() > packet.size()) {
            spdlog::warn("[{}] Call: Failed to parse RTP packet", session_id_);
            return std::nullopt;
        }
        if (rtp.get_header().payload_type_ != WebRTC::PeerConnection::kOpusPayloadType) {
            spdlog::warn("[{}] Call: Not an Opus packet (payload type {})", session_id_, rtp.get_header().payload_type_);
            return std::nullopt;
        }

        // the first packet after PTT still holds the last few ms said during it (Opus lookahead). muted here, before
        // the effects, so nothing said during PTT gets into the audio they buffer
        Frame frame = decode_voice(rtp.payload(), mute_voice || was_muted_);
        was_muted_ = mute_voice;

        // the sound plays only under the partner's audio, so silence stays silent and the sound waits where it was.
        // judged before the effects, since silence comes from the partner (PTT, or a muted mic), and the AGC's boost
        // held through a pause could lift it over the threshold
        mixer_->set_paused(Audio::rms(frame) < kSilenceRms);

        for (Effects::Effect* effect : effects_) {
            effect->process(frame);
        }

        const auto encoded = transcoder_.encode(frame);
        if (!encoded) {
            spdlog::warn("[{}] Call: Failed to encode: {}", session_id_, encoded.error());
            return std::nullopt;
        }

        // resize before copying, because set_payload_size() writes over the packet's last byte
        if (rtp.set_payload_size(static_cast<uint16_t>(encoded->size())) != RtpCpp::Result::kSuccess) {
            spdlog::warn("[{}] Call: The encoded audio doesn't fit in the packet", session_id_);
            return std::nullopt;
        }
        std::ranges::copy(*encoded, rtp.payload().begin());

        const auto bytes = std::as_bytes(rtp.packet());
        return rtc::binary(bytes.begin(), bytes.end());
    }

    CallPipeline::Frame CallPipeline::decode_voice(std::span<const uint8_t> payload, bool mute_voice) {
        // the decoder would take an empty payload as a lost packet and make up audio for it
        if (payload.empty()) {
            return Frame{};
        }

        // decoded while muted too, so the decoder is up to date when the voice comes back
        const auto decoded = transcoder_.decode(payload);
        if (!decoded) {
            spdlog::warn("[{}] Call: Failed to decode, sending silence: {}", session_id_, decoded.error());
            return Frame{};
        }
        return mute_voice ? Frame{} : *decoded;
    }

    std::expected<void, std::string> CallPipeline::apply_command(const Commands::EffectCommand& command) {
        return std::visit(
            [this](const auto& alternative) -> std::expected<void, std::string> {
                using Command = std::decay_t<decltype(alternative)>;
                if constexpr (std::is_same_v<Command, Commands::SetAgc>) {
                    set_agc_level(alternative.level_);
                    return {};
                } else if constexpr (std::is_same_v<Command, Commands::SetMixing>) {
                    return set_mixing(alternative.object_);
                } else if constexpr (std::is_same_v<Command, Commands::ResetEffects>) {
                    reset_effects();
                    return {};
                } else {
                    static_assert(std::is_same_v<Command, Commands::SetPitch>, "every command needs a branch here");
                    set_pitch(alternative.semitones_);
                    return {};
                }
            },
            command);
    }

    void CallPipeline::set_pitch(int semitones) {
        pitch_->set_semitones(semitones);
        // what it took, since it keeps the shift within its range
        const int applied = pitch_->semitones();
        effect_state_.pitch_ = applied != 0 ? std::optional(applied) : std::nullopt;
    }

    void CallPipeline::set_agc_level(int level) {
        agc_->set_level(level);
        effect_state_.agc_ = level > 0 ? std::optional(level) : std::nullopt;
    }

    std::expected<void, std::string> CallPipeline::set_mixing(std::string_view object) {
        // starts the sound over, even if it's the one playing
        const auto played = mixer_->set_sound(object);
        if (!played) {
            // the log gets the mixer's reason, and the listener a plain one
            spdlog::warn("[{}] Call: {}", session_id_, played.error());
            return std::unexpected(std::format("The {} sound isn't available", object));
        }
        effect_state_.mixing_ = object;
        return {};
    }

    void CallPipeline::reset_effects() {
        // like at the start of the call. turning the pitch shift off already brings the voice back on time within a
        // frame, so it isn't reset as well: dropping what it buffered would only add a click
        set_pitch(0);
        // the AGC's gain goes straight back to unity on the next frame
        set_agc_level(0);
        // through a reference: the unique_ptr has a reset() of its own
        Effects::AdaptiveAgc& agc = *agc_;
        agc.reset();
        mixer_->stop();
        effect_state_ = EffectState{};
    }
}
