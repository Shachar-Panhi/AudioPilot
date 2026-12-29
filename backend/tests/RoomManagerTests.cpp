#include "call/RoomManager.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <expected>
#include <string>
#include <string_view>

using CAM::Call::RoomManager;

namespace {
    using Result = std::expected<std::string, std::string>;

    bool failed_with(const Result& result, std::string_view error) {
        return !result && result.error() == error;
    }
}

TEST_CASE("A second user joins with the room ID and gets the creator", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);

    const auto creator = rooms.join(*room_id, "guest");
    REQUIRE(creator);
    CHECK(*creator == "creator");
}

TEST_CASE("Room IDs are unique and don't contain the creator's session ID", "[RoomManager]") {
    RoomManager rooms;
    const auto first = rooms.create("creator-a");
    const auto second = rooms.create("creator-b");
    REQUIRE(first);
    REQUIRE(second);

    CHECK(*first != *second);
    CHECK_FALSE(first->contains("creator-a"));
}

TEST_CASE("A third user can't join a full room", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);
    REQUIRE(rooms.join(*room_id, "guest"));

    CHECK(failed_with(rooms.join(*room_id, "third"), RoomManager::kFull));
    // being refused doesn't count as being in a room
    CHECK(rooms.create("third"));
}

TEST_CASE("Joining a room that doesn't exist fails", "[RoomManager]") {
    RoomManager rooms;
    REQUIRE(rooms.create("creator"));

    CHECK(failed_with(rooms.join("no-such-room", "guest"), RoomManager::kNotFound));
    CHECK(failed_with(rooms.join("", "guest"), RoomManager::kNotFound));
    // a session ID isn't a way in
    CHECK(failed_with(rooms.join("creator", "guest"), RoomManager::kNotFound));
}

TEST_CASE("Creators can't take the second place in their own room", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);

    CHECK(failed_with(rooms.join(*room_id, "creator"), RoomManager::kAlreadyInRoom));
    CHECK(rooms.join(*room_id, "guest"));
}

TEST_CASE("A user in a room can't create or join another", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    const auto other_room_id = rooms.create("other");
    REQUIRE(room_id);
    REQUIRE(other_room_id);
    REQUIRE(rooms.join(*room_id, "guest"));

    const std::string member = GENERATE("creator", "guest");
    CHECK(failed_with(rooms.create(member), RoomManager::kAlreadyInRoom));
    CHECK(failed_with(rooms.join(*other_room_id, member), RoomManager::kAlreadyInRoom));
    // the refused user didn't take the place
    CHECK(rooms.join(*other_room_id, "other guest"));
}

TEST_CASE("Leaving a room nobody joined closes it", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);

    rooms.leave("creator");
    CHECK(failed_with(rooms.join(*room_id, "guest"), RoomManager::kNotFound));

    const auto new_room_id = rooms.create("creator");
    REQUIRE(new_room_id);
    CHECK(*new_room_id != *room_id);
}

TEST_CASE("Either user leaving closes the room for both", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);
    REQUIRE(rooms.join(*room_id, "guest"));

    const std::string leaver = GENERATE("creator", "guest");
    rooms.leave(leaver);

    CHECK(failed_with(rooms.join(*room_id, "third"), RoomManager::kNotFound));
    CHECK(rooms.create("creator"));
    CHECK(rooms.create("guest"));
}

TEST_CASE("A room nobody joined expires", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);

    CHECK(rooms.expire(*room_id) == "creator");
    CHECK(failed_with(rooms.join(*room_id, "guest"), RoomManager::kExpired));
    // being refused doesn't count as being in a room
    CHECK(rooms.create("guest"));
}

TEST_CASE("After their room expired, creators can use another", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    const auto other_room_id = rooms.create("other");
    REQUIRE(room_id);
    REQUIRE(other_room_id);
    REQUIRE(rooms.expire(*room_id));

    SECTION("one they create") {
        const auto new_room_id = rooms.create("creator");
        REQUIRE(new_room_id);
        CHECK(rooms.join(*new_room_id, "guest"));
    }

    SECTION("one they join") {
        CHECK(rooms.join(*other_room_id, "creator") == "other");
        CHECK(failed_with(rooms.create("creator"), RoomManager::kAlreadyInRoom));
    }

    // the old link stays dead either way
    CHECK(failed_with(rooms.join(*room_id, "third"), RoomManager::kNotFound));
}

TEST_CASE("A room someone joined doesn't expire", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);
    REQUIRE(rooms.join(*room_id, "guest"));

    CHECK_FALSE(rooms.expire(*room_id));
    CHECK(failed_with(rooms.join(*room_id, "third"), RoomManager::kFull));
    CHECK(failed_with(rooms.create("creator"), RoomManager::kAlreadyInRoom));
}

TEST_CASE("A closed room doesn't expire, or affect its creator's next one", "[RoomManager]") {
    RoomManager rooms;
    const auto closed_room_id = rooms.create("creator");
    REQUIRE(closed_room_id);
    rooms.leave("creator");
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);

    CHECK_FALSE(rooms.expire(*closed_room_id));
    CHECK(rooms.join(*room_id, "guest"));
}

TEST_CASE("Leaving after a room expired forgets it", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);
    REQUIRE(rooms.expire(*room_id));

    rooms.leave("creator");
    CHECK(failed_with(rooms.join(*room_id, "guest"), RoomManager::kNotFound));
}

TEST_CASE("Leaving doesn't touch other rooms", "[RoomManager]") {
    RoomManager rooms;
    const auto room_id = rooms.create("creator");
    REQUIRE(room_id);
    REQUIRE(rooms.create("other"));

    rooms.leave("other");
    rooms.leave("other"); // a second time, like a disconnect right after ending a call
    rooms.leave("never in a room");

    CHECK(rooms.join(*room_id, "guest"));
}
