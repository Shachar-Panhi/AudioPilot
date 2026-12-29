#include "CallLog.hpp"
#include "types.hpp"
#include "utils/JsonUtils.hpp"
#include "utils/Utils.hpp"

#include <chrono>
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

    void CallLog::end_call(const std::string& session_id) {
        const auto participant = participants_.extract(session_id);
        if (!participant.empty()) {
            participants_.erase(participant.mapped().partner_session_id_);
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
