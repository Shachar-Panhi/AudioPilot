#include "CallPipeline.hpp"
#include "../ThirdParty/RtpCpp/RtpPacket.hpp"
#include "PeerConnection.hpp"
#include "dsp/EffectFactory.hpp"

#include <algorithm>
#include <format>
#include <spdlog/spdlog.h>
#include <type_traits>
#include <utility>

namespace CAM::API {

    namespace {
        std::string_view effect_name(const SetPitch& /*command*/) { return "Pitch shift"; }
        std::string_view effect_name(const SetMixing& /*command*/) { return "Mixing"; }
        std::string_view effect_name(const ResetEffects& /*command*/) { return "Reset"; }
    }

    CallPipeline::CallPipeline(std::string session_id, OpusTranscoder transcoder,
                               std::unique_ptr<DSP::AdaptiveAgc> agc) noexcept
        : session_id_(std::move(session_id)), transcoder_(std::move(transcoder)), agc_(std::move(agc)) {}

    std::expected<std::unique_ptr<CallPipeline>, std::string> CallPipeline::create(std::string session_id) {
        auto transcoder = OpusTranscoder::create();
        if (!transcoder) {
            return std::unexpected("CallPipeline: failed to create OpusTranscoder - " + transcoder.error());
        }
        auto agc = DSP::make_effect_as<DSP::AdaptiveAgc>(DSP::AdaptiveAgc::Settings{});
        if (!agc) {
            return std::unexpected("CallPipeline: failed to create the AGC - " + agc.error());
        }
        // every effect starts off
        (*agc)->set_level(0);

        return std::unique_ptr<CallPipeline>(
            new CallPipeline(std::move(session_id), std::move(*transcoder), std::move(*agc)));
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

        // first, so it levels only the partner's voice. it holds its gain through PTT's silence
        agc_->process(frame);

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
                } else {
                    // each effect takes over its command once it's in the pipeline
                    return std::unexpected(std::format("{} isn't available yet", effect_name(alternative)));
                }
            },
            command);
    }

    void CallPipeline::set_agc_level(int level) {
        agc_->set_level(level);
        effects_.agc_ = level > 0 ? std::optional(level) : std::nullopt;
    }
}
