#include "api/coordinator.hpp"
#include "api/types.hpp"
#include "call/RoomManager.hpp"
#include "storage/StorageClient.hpp"
#include "utils/JsonUtils.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace HTTP = boost::beast::http;

using CAM::API::Coordinator;
using CAM::API::WebsocketManager;
using CAM::API::WebsocketSession;
using CAM::Call::RoomManager;
using CAM::Storage::StorageClient;
using CAM::WebRTC::PeerConnection;
using CAM::WebRTC::PeerConnectionManager;

namespace {
    using Response = HTTP::response<HTTP::string_body>;

    // the server without its listener and STT. the io context only runs in saved(), so until then nothing reaches a
    // websocket or the storage service
    class Server {
    public:
        void connect(const std::string& session_id) {
            ws_manager_->add(std::make_shared<WebsocketSession>(CAM::API::TCP::socket(io_context_), nullptr, nullptr,
                                                                session_id),
                             session_id);
            pc_manager_->add(std::make_shared<PeerConnection>(nullptr, nullptr, session_id), session_id);
        }

        // what the timer does after RoomManager::kRoomLifetime
        void expire_room(const std::string& room_id) { coordinator_.expire_room(room_id); }

        void lose_peer(const std::string& session_id) { pc_manager_->remove(session_id); }

        Response post(std::string_view target, const std::string& body) {
            HTTP::request<HTTP::string_body> request{HTTP::verb::post, target, 11};
            request.body() = body;
            return route_(std::move(request));
        }

        Response create_room(const std::string& session_id) {
            return post("/api/create_room", R"({"session_id":")" + session_id + R"("})");
        }

        Response join_room(const std::string& room_id, const std::string& session_id) {
            return post("/api/join_room", R"({"session_id":")" + session_id + R"(","room_id":")" + room_id + R"("})");
        }

        Response end_call(const std::string& session_id) {
            return post("/api/end_call", R"({"session_id":")" + session_id + R"("})");
        }

        // everything sent to the storage service so far
        const std::vector<StorageClient::Request>& saved() {
            io_context_.restart();
            io_context_.poll();
            return saved_;
        }

    private:
        boost::asio::awaitable<std::expected<void, std::string>> save(StorageClient::Request request) {
            saved_.push_back(std::move(request));
            co_return std::expected<void, std::string>{};
        }

        boost::asio::io_context io_context_;
        std::vector<StorageClient::Request> saved_;
        std::shared_ptr<WebsocketManager> ws_manager_ = std::make_shared<WebsocketManager>();
        std::shared_ptr<PeerConnectionManager> pc_manager_ = std::make_shared<PeerConnectionManager>();
        Coordinator coordinator_{io_context_.get_executor(), ws_manager_, pc_manager_, nullptr, nullptr,
                                 std::make_shared<StorageClient>(
                                     io_context_.get_executor(),
                                     [this](StorageClient::Request request) { return save(std::move(request)); })};
        CAM::API::ApiCallback route_ = coordinator_.process_http_callback();
    };

    // empty if there's no room in the response
    std::string room_id_of(const Response& response) {
        const auto body = CAM::Utils::parse_json<CAM::API::HttpCreateRoomResponse>(response.body());
        return body ? body->room_id : "";
    }

    bool has_status(const Response& response, HTTP::status code, std::string_view status) {
        return response.result() == code && response.body() == R"({"status":")" + std::string(status) + R"("})";
    }
}

TEST_CASE("Creating a room returns its ID, and joining it starts the call", "[HttpRouter]") {
    Server server;
    server.connect("creator");
    server.connect("guest");

    const auto created = server.create_room("creator");
    CHECK(created.result() == HTTP::status::ok);
    const auto room_id = room_id_of(created);
    REQUIRE_FALSE(room_id.empty());

    CHECK(has_status(server.join_room(room_id, "guest"), HTTP::status::ok, "success"));
}

TEST_CASE("Room errors reach the frontend as the status", "[HttpRouter]") {
    Server server;
    server.connect("creator");
    server.connect("guest");
    server.connect("third");
    const auto room_id = room_id_of(server.create_room("creator"));

    CHECK(has_status(server.join_room("no-such-room", "guest"), HTTP::status::not_found, RoomManager::kNotFound));
    CHECK(has_status(server.create_room("creator"), HTTP::status::conflict, RoomManager::kAlreadyInRoom));
    CHECK(has_status(server.join_room(room_id, "creator"), HTTP::status::conflict, RoomManager::kAlreadyInRoom));

    REQUIRE(has_status(server.join_room(room_id, "guest"), HTTP::status::ok, "success"));
    CHECK(has_status(server.join_room(room_id, "third"), HTTP::status::conflict, RoomManager::kFull));
}

TEST_CASE("Only connected users can create or join a room", "[HttpRouter]") {
    Server server;
    server.connect("creator");
    const auto room_id = room_id_of(server.create_room("creator"));

    CHECK(has_status(server.create_room("stranger"), HTTP::status::not_found, "not_connected"));
    CHECK(has_status(server.join_room(room_id, "stranger"), HTTP::status::not_found, "not_connected"));
    // a missing session ID is read as an empty one
    CHECK(has_status(server.post("/api/create_room", "{}"), HTTP::status::not_found, "not_connected"));

    // the stranger didn't take the place
    server.connect("guest");
    CHECK(has_status(server.join_room(room_id, "guest"), HTTP::status::ok, "success"));
}

TEST_CASE("Room requests with a malformed body are refused", "[HttpRouter]") {
    Server server;
    const std::string target = GENERATE("/api/create_room", "/api/join_room");
    CAPTURE(target);
    CHECK(has_status(server.post(target, "not json"), HTTP::status::bad_request, "invalid_body"));
}

TEST_CASE("Ending the call closes the room", "[HttpRouter]") {
    Server server;
    server.connect("creator");
    server.connect("guest");
    server.connect("third");
    const auto room_id = room_id_of(server.create_room("creator"));

    SECTION("before anyone joined") {
        server.end_call("creator");
    }

    SECTION("for both users during a call") {
        REQUIRE(has_status(server.join_room(room_id, "guest"), HTTP::status::ok, "success"));
        const std::string leaver = GENERATE("creator", "guest");
        server.end_call(leaver);
        CHECK(server.create_room("guest").result() == HTTP::status::ok);
    }

    CHECK(has_status(server.join_room(room_id, "third"), HTTP::status::not_found, RoomManager::kNotFound));
    CHECK(server.create_room("creator").result() == HTTP::status::ok);
}

TEST_CASE("The link of an expired room gets its own error", "[HttpRouter]") {
    Server server;
    server.connect("creator");
    server.connect("guest");
    const auto room_id = room_id_of(server.create_room("creator"));

    server.expire_room(room_id);
    CHECK(has_status(server.join_room(room_id, "guest"), HTTP::status::gone, RoomManager::kExpired));
    CHECK(server.create_room("creator").result() == HTTP::status::ok);
}

TEST_CASE("A call that can't start doesn't leave anyone in the room", "[HttpRouter]") {
    Server server;
    server.connect("creator");
    server.connect("guest");
    const auto room_id = room_id_of(server.create_room("creator"));
    server.lose_peer("creator");

    CHECK(has_status(server.join_room(room_id, "guest"), HTTP::status::not_found, "failed"));
    CHECK(server.create_room("guest").result() == HTTP::status::ok);
}

TEST_CASE("A call is saved once the second user joins", "[HttpRouter]") {
    Server server;
    server.connect("creator");
    server.connect("guest");
    const auto room_id = room_id_of(server.create_room("creator"));
    CHECK(server.saved().empty()); // nobody joined yet

    SECTION("saved when the call starts") {
        REQUIRE(has_status(server.join_room(room_id, "guest"), HTTP::status::ok, "success"));
        REQUIRE(server.saved().size() == 1);
        CHECK(server.saved().front().path_ == "/api/save_call_start");
    }

    SECTION("saved as a hangup when a user ends it") {
        REQUIRE(has_status(server.join_room(room_id, "guest"), HTTP::status::ok, "success"));
        server.end_call("guest");
        REQUIRE(server.saved().size() == 2);
        CHECK(server.saved().back().path_ == "/api/save_call_end");
        CHECK(server.saved().back().body_.contains(R"("end_reason":"hangup")"));
    }

    SECTION("nothing to save when the creator stops waiting") {
        server.end_call("creator");
        CHECK(server.saved().empty());
    }

    SECTION("not saved when it can't start") {
        server.lose_peer("creator");
        REQUIRE(has_status(server.join_room(room_id, "guest"), HTTP::status::not_found, "failed"));
        CHECK(server.saved().empty());
    }
}
