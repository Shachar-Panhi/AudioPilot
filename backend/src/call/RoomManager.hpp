#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace CAM::Call {
    // Two-person rooms, joined with the room ID from an invite link. It only keeps track of who is in which room,
    // starting the call is up to the caller.
    // Not thread-safe: use it on the io executor only, so two users can't take the same last place
    class RoomManager {
    public:
        // sent to the frontend as the response's status
        static constexpr std::string_view kNotFound = "room_not_found";
        static constexpr std::string_view kFull = "room_full";
        static constexpr std::string_view kAlreadyInRoom = "already_in_room";

        // returns the new room's ID
        std::expected<std::string, std::string> create(const std::string& session_id);

        // returns the creator's session ID. creators get kAlreadyInRoom for their own room
        std::expected<std::string, std::string> join(const std::string& room_id, const std::string& session_id);

        // closes the user's room for their partner too, so its link stops working. does nothing without a room
        void leave(const std::string& session_id);

    private:
        struct Room {
            std::string creator_;
            std::optional<std::string> guest_;
        };

        std::unordered_map<std::string, Room> rooms_;                 // by room ID
        std::unordered_map<std::string, std::string> session_rooms_;  // session ID -> room ID
    };
}
