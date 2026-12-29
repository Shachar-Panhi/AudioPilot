#include "CallLog.hpp"
#include "types.hpp"
#include "utils/JsonUtils.hpp"
#include "utils/Utils.hpp"

#include <chrono>
#include <string_view>
#include <utility>

#include <spdlog/spdlog.h>

namespace CAM::Storage {
    namespace {
        template <typename Packet>
        void send_packet(StorageClient& client, std::string path, const Packet& packet) {
            auto json = CAM::Utils::serialize_json(packet);
            if (!json) {
                spdlog::error("Storage: failed to serialize the packet for {}", path);
                return;
            }
            client.send({.path_ = std::move(path), .body_ = std::move(*json)});
        }

        constexpr auto kPartnerLeft = "partner_left";

        std::string_view to_string(EndReason reason) {
            switch (reason) {
                case EndReason::kHangup: return "hangup";
                case EndReason::kDisconnect: return "disconnect";
                case EndReason::kError: return "error";
            }
            std::unreachable();
        }

        std::string_view to_string(CommandStatus status) {
            switch (status) {
                case CommandStatus::kRecognized: return "recognized";
                case CommandStatus::kUnrecognized: return "unrecognized";
                case CommandStatus::kError: return "error";
            }
            std::unreachable();
        }

        std::string_view to_string(EffectType type) {
            switch (type) {
                case EffectType::kAgc: return "agc";
                case EffectType::kPitchShift: return "pitch_shift";
                case EffectType::kMixing: return "mixing";
            }
            std::unreachable();
        }

        std::string_view to_string(EffectAction action) {
            switch (action) {
                case EffectAction::kEnable: return "enable";
                case EffectAction::kDisable: return "disable";
                case EffectAction::kUpdate: return "update";
            }
            std::unreachable();
        }

        int to_ms(std::chrono::milliseconds time) { return static_cast<int>(time.count()); }
    }

    CallLog::CallLog(std::shared_ptr<StorageClient> client) : client_(std::move(client)) {}

    void CallLog::start_call(const std::string& session1_id, const std::string& session2_id) {
        const CallStartPacket packet{
            .call_id = CAM::Utils::generate_session_id(),
            .started_at = CAM::Utils::to_utc_string(std::chrono::system_clock::now()),
            .participant_ids = {CAM::Utils::generate_session_id(), CAM::Utils::generate_session_id()}};

        participants_[session1_id] = {.call_id_ = packet.call_id,
                                      .participant_id_ = packet.participant_ids[0],
                                      .partner_session_id_ = session2_id};
        participants_[session2_id] = {.call_id_ = packet.call_id,
                                      .participant_id_ = packet.participant_ids[1],
                                      .partner_session_id_ = session1_id};

        send_packet(*client_, "/api/save_call_start", packet);
    }

    void CallLog::end_call(const std::string& session_id, EndReason reason) {
        const auto leaver = participants_.extract(session_id);
        if (leaver.empty()) {
            return;
        }
        // always there: both are added and removed together
        const auto partner = participants_.extract(leaver.mapped().partner_session_id_);

        const CallEndPacket packet{
            .call_id = leaver.mapped().call_id_,
            .ended_at = CAM::Utils::to_utc_string(std::chrono::system_clock::now()),
            .participants = {{{.participant_id = leaver.mapped().participant_id_,
                               .end_reason = std::string(to_string(reason))},
                              {.participant_id = partner.mapped().participant_id_, .end_reason = kPartnerLeft}}}};
        send_packet(*client_, "/api/save_call_end", packet);
    }

    std::optional<std::string> CallLog::save_command(const std::string& session_id, const VoiceCommand& command) {
        const auto speaker = participant_id(session_id);
        if (!speaker) {
            return std::nullopt;
        }

        const VoiceCommandPacket packet{.command_id = CAM::Utils::generate_session_id(),
                                        .participant_id = *speaker,
                                        .requested_at = CAM::Utils::to_utc_string(command.released_at_),
                                        .audio_ms = to_ms(command.length_),
                                        .ns_enabled = command.noise_suppression_,
                                        .stt_latency_ms = command.latency_.transform(to_ms),
                                        .status = std::string(to_string(command.status_))};
        send_packet(*client_, "/api/save_voice_command", packet);
        return packet.command_id;
    }

    void CallLog::save_effects(const std::string& session_id, const std::optional<std::string>& command_id,
                               const std::vector<EffectEvent>& events) {
        const auto speaker = participant_id(session_id);
        if (!speaker) {
            return;
        }

        const auto now = CAM::Utils::to_utc_string(std::chrono::system_clock::now());
        for (const auto& event : events) {
            send_packet(*client_, "/api/save_effect_event",
                        EffectEventPacket{.event_id = CAM::Utils::generate_session_id(),
                                          .participant_id = *speaker,
                                          .command_id = command_id,
                                          .effect_type = std::string(to_string(event.type_)),
                                          .action = std::string(to_string(event.action_)),
                                          .parameters = event.parameters_,
                                          .occurred_at = now});
        }
    }

    std::optional<std::string> CallLog::participant_id(const std::string& session_id) const {
        const auto iterator = participants_.find(session_id);
        if (iterator == participants_.end()) {
            return std::nullopt;
        }
        return iterator->second.participant_id_;
    }

}
