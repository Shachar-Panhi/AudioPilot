#pragma once

#include "StorageClient.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace CAM::Storage {

    // why the user who ended a call left it. their partner always gets "partner_left"
    enum class EndReason : std::uint8_t {
        kHangup,     // pressed End
        kDisconnect, // their WebSocket or peer connection closed, e.g. they closed the tab
        kError,      // their peer connection failed
    };

    enum class CommandStatus : std::uint8_t {
        kRecognized,   // the transcript became a command
        kUnrecognized, // it didn't, or there was no speech
        kError,        // the clip was refused, or transcribing it failed
    };

    // one PTT recording. its transcript isn't saved
    struct VoiceCommand {
        std::chrono::system_clock::time_point released_at_;
        std::chrono::milliseconds length_{0};
        bool noise_suppression_ = false;
        std::optional<std::chrono::milliseconds> latency_; // nullopt if it was never transcribed
        CommandStatus status_ = CommandStatus::kError;
    };

    // Saves what happens in calls through the storage service. It gives each call and its two participants new IDs,
    // and knows them by session ID for as long as the call lasts. Session IDs stay in here: whoever has one can act
    // as that user.
    // Not thread-safe: use it on the io executor only
    class CallLog {
    public:
        explicit CallLog(std::shared_ptr<StorageClient> client);

        void start_call(const std::string& session1_id, const std::string& session2_id);

        // for both users. session_id is the one who ended it. does nothing if they aren't in a call
        void end_call(const std::string& session_id, EndReason reason);

        // does nothing if the user isn't in a call
        void save_command(const std::string& session_id, const VoiceCommand& command);

        // nullopt if they aren't in a call
        [[nodiscard]] std::optional<std::string> participant_id(const std::string& session_id) const;

    private:
        struct Participant {
            std::string call_id_;
            std::string participant_id_;
            std::string partner_session_id_;
        };

        std::shared_ptr<StorageClient> client_;
        std::unordered_map<std::string, Participant> participants_; // by session ID
    };

}
