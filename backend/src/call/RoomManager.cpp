#include "RoomManager.hpp"
#include "utils/Utils.hpp"

namespace CAM::Call {

    std::expected<std::string, std::string> RoomManager::create(const std::string& session_id) {
        if (session_rooms_.contains(session_id)) {
            return std::unexpected(std::string(kAlreadyInRoom));
        }

        // a new random ID, not the creator's: whoever has the link must not learn their session ID
        auto room_id = CAM::Utils::generate_session_id();
        rooms_[room_id].creator_ = session_id;
        session_rooms_[session_id] = room_id;
        return room_id;
    }

    std::expected<std::string, std::string> RoomManager::join(const std::string& room_id,
                                                              const std::string& session_id) {
        if (session_rooms_.contains(session_id)) {
            return std::unexpected(std::string(kAlreadyInRoom));
        }

        const auto iterator = rooms_.find(room_id);
        if (iterator == rooms_.end()) {
            return std::unexpected(std::string(kNotFound));
        }

        auto& room = iterator->second;
        if (room.guest_) {
            return std::unexpected(std::string(kFull));
        }

        room.guest_ = session_id;
        session_rooms_[session_id] = room_id;
        return room.creator_;
    }

    void RoomManager::leave(const std::string& session_id) {
        const auto iterator = session_rooms_.find(session_id);
        if (iterator == session_rooms_.end()) {
            return;
        }

        const auto room = rooms_.extract(iterator->second);
        session_rooms_.erase(room.mapped().creator_);
        if (const auto& guest = room.mapped().guest_) {
            session_rooms_.erase(*guest);
        }
    }
}
