//NOLINTBEGIN

#pragma once

#include <string>
#include <optional>

namespace CAM::API {
    struct ConnectionPacket {
        std::string session_id;
    };

    struct SdpOfferPacket {
        std::string session_id;
        std::string sdp;
    };

    struct IceOfferPacket {
        std::string session_id;
        std::string candidate;
        std::optional<std::string> sdpMid;
    };

    struct HttpCallRequest {
        std::string session_id;
        std::string target_session_id;
    };

    struct HttpCreateRoomRequest {
        std::string session_id;
    };

    struct HttpCreateRoomResponse {
        std::string status;
        std::string room_id;
    };

    struct HttpJoinRoomRequest {
        std::string session_id;
        std::string room_id;
    };

    struct HttpEndCallRequest {
        std::string session_id;
    };

    // sent over the control channel when the user presses or releases PTT
    struct PttPacket {
        std::string type; // no default, so a message without a type isn't taken for PTT
        bool active = false;
    };

    struct SttResultPacket {
        std::string type = "stt_result";
        std::string status;
        std::string text;
        std::string command;
    };

    // the full effect state of the user it's sent to, and nobody else. null means off
    struct EffectsUpdatePacket {
        std::string type = "effects_update";
        std::optional<int> agc;
        std::optional<int> pitch;
        std::optional<std::string> mixing;
        std::optional<std::string> error; // why their last command wasn't applied
    };

    struct ApiResponsePacket {
        std::string type = "api_response";
        std::string action;
        std::string status;
    };
}

//NOLINTEND