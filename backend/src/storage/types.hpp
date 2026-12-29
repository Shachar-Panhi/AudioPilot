//NOLINTBEGIN

#pragma once

#include <array>
#include <map>
#include <optional>
#include <string>
#include <variant>

// what the storage service gets. must match storage-service/src/packets.ts field for field.
// IDs are UUIDs made for the database, never session IDs. times are from Utils::to_utc_string()
namespace CAM::Storage {
    struct CallStartPacket {
        std::string call_id;
        std::string started_at;
        std::array<std::string, 2> participant_ids;
    };

    struct ParticipantEndPacket {
        std::string participant_id;
        std::string end_reason;
    };

    struct CallEndPacket {
        std::string call_id;
        std::string ended_at;
        std::array<ParticipantEndPacket, 2> participants;
    };

    struct VoiceCommandPacket {
        std::string command_id;
        std::string participant_id;
        std::string requested_at;
        int audio_ms = 0;
        bool ns_enabled = false;
        std::optional<int> stt_latency_ms;
        std::string status;
    };

    struct EffectEventPacket {
        std::string event_id;
        std::string participant_id;
        std::optional<std::string> command_id;
        std::string effect_type;
        std::string action;
        std::map<std::string, std::variant<int, std::string>> parameters;
        std::string occurred_at;
    };
}

//NOLINTEND
