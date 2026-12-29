#include "HttpRouter.hpp"
#include "coordinator.hpp"
#include "../utils/JsonUtils.hpp"
#include "types.hpp"

#include <spdlog/spdlog.h>

namespace CAM::API {

    HttpRouter::HttpRouter(std::shared_ptr<WebsocketManager> ws_manager,
        std::shared_ptr<WebRTC::PeerConnectionManager> pc_manager,
        std::shared_ptr<Call::BridgeManager> bridge_manager,
        std::shared_ptr<Call::RoomManager> room_manager,
        Coordinator& coordinator)
    : ws_manager_(std::move(ws_manager)), pc_manager_(std::move(pc_manager)),
        bridge_manager_(std::move(bridge_manager)), room_manager_(std::move(room_manager)),
        coordinator_(&coordinator) {}

    HTTP::response<HTTP::string_body> HttpRouter::make_json_response(
        HTTP::status status, const std::string& body, unsigned version, bool keep_alive)
    {
        HTTP::response<HTTP::string_body> res{status, version};
        res.set(HTTP::field::access_control_allow_origin, "*");
        res.set(HTTP::field::content_type, "application/json");
        res.keep_alive(keep_alive);
        res.body() = body;
        res.prepare_payload();
        return res;
    }

    HTTP::response<HTTP::string_body> HttpRouter::route(const HTTP::request<HTTP::string_body>& req) {
        if (req.method() == HTTP::verb::options) {
            return handle_options(req);
        }

        if (req.method() == HTTP::verb::post) {
            if (req.target() == "/api/call") {
                return handle_call(req);
            }
            if (req.target() == "/api/create_room") {
                return handle_create_room(req);
            }
            if (req.target() == "/api/join_room") {
                return handle_join_room(req);
            }
            if (req.target() == "/api/end_call") {
                return handle_end_call(req);
            }
        }

        return make_json_response(HTTP::status::bad_request,
            R"({"status":"unknown_endpoint"})", req.version(), req.keep_alive());
    }

    HTTP::response<HTTP::string_body> HttpRouter::handle_options(const HTTP::request<HTTP::string_body>& req) {
        HTTP::response<HTTP::string_body> res{HTTP::status::no_content, req.version()};
        res.set(HTTP::field::access_control_allow_origin, "*");
        res.set(HTTP::field::access_control_allow_methods, "POST, OPTIONS");
        res.set(HTTP::field::access_control_allow_headers, "Content-Type");
        res.keep_alive(req.keep_alive());
        res.prepare_payload();
        return res;
    }

    HTTP::response<HTTP::string_body> HttpRouter::handle_call(const HTTP::request<HTTP::string_body>& req) {
        auto body = CAM::Utils::parse_json<HttpCallRequest>(req.body());
        if (!body) {
            return make_json_response(HTTP::status::bad_request,
                R"({"status":"invalid_body"})", req.version(), req.keep_alive());
        }

        const std::string& session_id = body->session_id;
        const std::string& target_id = body->target_session_id;

        if (target_id == session_id) {
            return make_json_response(HTTP::status::bad_request,
                R"({"status":"cannot_call_self"})", req.version(), req.keep_alive());
        }

        if (!ws_manager_->contains(target_id) || bridge_manager_->contains(target_id)) {
            return make_json_response(HTTP::status::not_found,
                R"({"status":"failed"})", req.version(), req.keep_alive());
        }

        if (!start_call(session_id, target_id)) {
            return make_json_response(HTTP::status::not_found,
                R"({"status":"failed"})", req.version(), req.keep_alive());
        }

        return make_json_response(HTTP::status::ok,
            R"({"status":"success"})", req.version(), req.keep_alive());
    }

    bool HttpRouter::start_call(const std::string& session1_id, const std::string& session2_id) {
        auto pc1 = pc_manager_->get_peer(session1_id);
        auto pc2 = pc_manager_->get_peer(session2_id);

        if (!pc1 || !pc2) {
            return false;
        }

        spdlog::info("Call started between {} and {}", session1_id, session2_id);

        bridge_manager_->create_bridge(pc1, pc2, session1_id, session2_id);

        const ApiResponsePacket match_res{
            .action = "match",
            .status = "matched"
        };

        if (auto json_str = CAM::Utils::serialize_json(match_res)) {
            ws_manager_->get_session(session1_id)->dispatch_message(json_str.value());
            ws_manager_->get_session(session2_id)->dispatch_message(json_str.value());
        }

        pc1->initialize_webrtc();
        pc2->initialize_webrtc();
        return true;
    }

    HTTP::response<HTTP::string_body> HttpRouter::make_room_error(
        const HTTP::request<HTTP::string_body>& req, const std::string& error)
    {
        const auto status = error == Call::RoomManager::kNotFound ? HTTP::status::not_found : HTTP::status::conflict;
        return make_json_response(status, R"({"status":")" + error + R"("})", req.version(), req.keep_alive());
    }

    HTTP::response<HTTP::string_body> HttpRouter::handle_create_room(const HTTP::request<HTTP::string_body>& req) {
        auto body = CAM::Utils::parse_json<HttpCreateRoomRequest>(req.body());
        if (!body) {
            return make_json_response(HTTP::status::bad_request,
                R"({"status":"invalid_body"})", req.version(), req.keep_alive());
        }

        // a room is only closed when its user disconnects, so without this one it would stay forever
        if (!ws_manager_->contains(body->session_id)) {
            return make_json_response(HTTP::status::not_found,
                R"({"status":"not_connected"})", req.version(), req.keep_alive());
        }

        auto room_id = room_manager_->create(body->session_id);
        if (!room_id) {
            return make_room_error(req, room_id.error());
        }

        const auto json_str = CAM::Utils::serialize_json(
            HttpCreateRoomResponse{.status = "success", .room_id = std::move(*room_id)});
        if (!json_str) {
            room_manager_->leave(body->session_id);
            return make_json_response(HTTP::status::internal_server_error,
                R"({"status":"failed"})", req.version(), req.keep_alive());
        }

        spdlog::info("[{}] Created a room", body->session_id);
        return make_json_response(HTTP::status::ok, *json_str, req.version(), req.keep_alive());
    }

    HTTP::response<HTTP::string_body> HttpRouter::handle_join_room(const HTTP::request<HTTP::string_body>& req) {
        auto body = CAM::Utils::parse_json<HttpJoinRoomRequest>(req.body());
        if (!body) {
            return make_json_response(HTTP::status::bad_request,
                R"({"status":"invalid_body"})", req.version(), req.keep_alive());
        }

        if (!ws_manager_->contains(body->session_id)) {
            return make_json_response(HTTP::status::not_found,
                R"({"status":"not_connected"})", req.version(), req.keep_alive());
        }

        const auto creator_id = room_manager_->join(body->room_id, body->session_id);
        if (!creator_id) {
            return make_room_error(req, creator_id.error());
        }

        if (!start_call(*creator_id, body->session_id)) {
            room_manager_->leave(body->session_id);
            return make_json_response(HTTP::status::not_found,
                R"({"status":"failed"})", req.version(), req.keep_alive());
        }

        return make_json_response(HTTP::status::ok,
            R"({"status":"success"})", req.version(), req.keep_alive());
    }

    HTTP::response<HTTP::string_body> HttpRouter::handle_end_call(const HTTP::request<HTTP::string_body>& req) {
        auto body = CAM::Utils::parse_json<HttpEndCallRequest>(req.body());
        if (!body) {
            return make_json_response(HTTP::status::bad_request,
                R"({"status":"invalid_body"})", req.version(), req.keep_alive());
        }

        const std::string& session_id = body->session_id;
        if (coordinator_ != nullptr) {
            coordinator_->disconnect_session(session_id);
        }

        ApiResponsePacket response{
            .action = "disconnect",
            .status = "disconnected"
        };

        if (auto json_str = CAM::Utils::serialize_json(response); json_str && ws_manager_->contains(session_id)) {
            ws_manager_->get_session(session_id)->dispatch_message(json_str.value());
        }

        return make_json_response(HTTP::status::ok,
            R"({"status":"success"})", req.version(), req.keep_alive());
    }
}