#include "CallPipeline.hpp"
#include "../ThirdParty/RtpCpp/RtpPacket.hpp"
#include "PeerConnection.hpp"
#include "dsp/AudioMetrics.hpp"
#include "dsp/EffectFactory.hpp"

#include <algorithm>
#include <format>
#include <spdlog/spdlog.h>
#include <type_traits>
#include <utility>

namespace CAM::API {

    namespace {
        // null if the sound didn't load, or no sounds were given
        std::shared_ptr<const std::vector<float>> find_sound(const DSP::MixingSamples* samples, std::string_view object) {
            if (samples == nullptr) {
                return nullptr;
            }
            const auto found = samples->sounds_.find(object);
            return found == samples->sounds_.end() ? nullptr : found->second;
        }
    }

    CallPipeline::CallPipeline(std::string session_id, OpusTranscoder transcoder, std::unique_ptr<DSP::PitchShift> pitch,
                               std::unique_ptr<DSP::AdaptiveAgc> agc,
                               std::shared_ptr<const DSP::MixingSamples> mixing_samples) noexcept
        : session_id_(std::move(session_id)), transcoder_(std::move(transcoder)), pitch_(std::move(pitch)),
          agc_(std::move(agc)), mixing_samples_(std::move(mixing_samples)) {}

    std::expected<std::unique_ptr<CallPipeline>, std::string>
    CallPipeline::create(std::string session_id, std::shared_ptr<const DSP::MixingSamples> mixing_samples) {
        auto transcoder = OpusTranscoder::create();
        if (!transcoder) {
            return std::unexpected("CallPipeline: failed to create OpusTranscoder - " + transcoder.error());
        }
        // at 0 semitones, so it starts off
        auto pitch = DSP::make_effect_as<DSP::PitchShift>(DSP::PitchShift::Settings{});
        if (!pitch) {
            return std::unexpected("CallPipeline: failed to create the pitch shift - " + pitch.error());
        }
        auto agc = DSP::make_effect_as<DSP::AdaptiveAgc>(DSP::AdaptiveAgc::Settings{});
        if (!agc) {
            return std::unexpected("CallPipeline: failed to create the AGC - " + agc.error());
        }
        // every effect starts off
        (*agc)->set_level(0);

        return std::unique_ptr<CallPipeline>(new CallPipeline(std::move(session_id), std::move(*transcoder),
                                                              std::move(*pitch), std::move(*agc),
                                                              std::move(mixing_samples)));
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
        if (rtp.get_header().payload_type_ != PeerConnection::kOpusPayloadType) {
            spdlog::warn("[{}] Call: Not an Opus packet (payload type {})", session_id_, rtp.get_header().payload_type_);
            return std::nullopt;
        }

        // the first packet after PTT still holds the last few ms said during it (Opus lookahead)
        Frame frame = decode_voice(rtp.payload(), mute_voice || was_muted_);
        was_muted_ = mute_voice;

        // first, so the AGC levels the shifted voice, and silence is judged on the voice as it's heard, which the shift
        // delays. it comes after the mute, so nothing said during PTT gets into what it buffers
        pitch_->process(frame);

        // decided before the AGC, whose boost held through a pause could lift silence over the threshold
        const bool silent = DSP::rms(frame) < kSilenceRms;

        // before the mixer, so it levels only the partner's voice. it holds its gain through PTT's silence
        agc_->process(frame);

        // the sound plays only under the partner's audio, so silence stays silent and the sound waits where it was
        if (!silent) {
            const std::scoped_lock lock(mixer_mutex_);
            if (mixer_) {
                mixer_->process(frame);
            }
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

    std::expected<void, std::string> CallPipeline::apply_command(const EffectCommand& command) {
        return std::visit(
            [this](const auto& alternative) -> std::expected<void, std::string> {
                using Command = std::decay_t<decltype(alternative)>;
                if constexpr (std::is_same_v<Command, SetAgc>) {
                    set_agc_level(alternative.level_);
                    return {};
                } else if constexpr (std::is_same_v<Command, SetMixing>) {
                    return set_mixing(alternative.object_);
                } else if constexpr (std::is_same_v<Command, ResetEffects>) {
                    reset_effects();
                    return {};
                } else {
                    static_assert(std::is_same_v<Command, SetPitch>, "every command needs a branch here");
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
        effects_.pitch_ = applied != 0 ? std::optional(applied) : std::nullopt;
    }

    void CallPipeline::set_agc_level(int level) {
        agc_->set_level(level);
        effects_.agc_ = level > 0 ? std::optional(level) : std::nullopt;
    }

    std::expected<void, std::string> CallPipeline::set_mixing(std::string_view object) {
        const auto unavailable = std::format("The {} sound isn't available", object);
        auto sound = find_sound(mixing_samples_.get(), object);
        if (!sound) {
            return std::unexpected(unavailable);
        }

        // a new mixer each time, so the same sound starts over. built here, outside the lock
        auto mixer = DSP::make_effect(DSP::Mixer::Settings{.samples_ = std::move(sound)});
        if (!mixer) {
            spdlog::error("[{}] Call: {}", session_id_, mixer.error());
            return std::unexpected(unavailable);
        }
        replace_mixer(std::move(*mixer));
        effects_.mixing_ = object;
        return {};
    }

    void CallPipeline::replace_mixer(std::unique_ptr<DSP::Effect> mixer) {
        {
            const std::scoped_lock lock(mixer_mutex_);
            std::swap(mixer_, mixer);
        }
        // mixer now holds the old one, freed here on the io thread instead of on the RTP thread
    }

    void CallPipeline::reset_effects() {
        // like at the start of the call. turning the pitch shift off already brings the voice back on time within a
        // frame, so it isn't reset as well: dropping what it buffered would only add a click
        set_pitch(0);
        // the AGC's gain goes straight back to unity on the next frame
        set_agc_level(0);
        // through a reference: the unique_ptr has a reset() of its own
        DSP::AdaptiveAgc& agc = *agc_;
        agc.reset();
        replace_mixer(nullptr);
        effects_ = EffectState{};
    }
}
