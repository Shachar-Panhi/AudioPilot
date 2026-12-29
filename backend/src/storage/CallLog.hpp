#pragma once

#include "StorageClient.hpp"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace CAM::Storage {

    // Saves what happens in calls through the storage service. It gives each call and its two participants new IDs,
    // and knows them by session ID for as long as the call lasts. Session IDs stay in here: whoever has one can act
    // as that user.
    // Not thread-safe: use it on the io executor only
    class CallLog {
    public:
        explicit CallLog(std::shared_ptr<StorageClient> client);

        void start_call(const std::string& session1_id, const std::string& session2_id);

        // for both users. does nothing if they aren't in a call
        void end_call(const std::string& session_id);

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
