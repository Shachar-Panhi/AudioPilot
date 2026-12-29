#pragma once

#include "WebsocketManager.hpp"
#include "webrtc/PeerConnectionManager.hpp"
#include "call/BridgeManager.hpp"
#include "call/RoomManager.hpp"
#include "storage/CallLog.hpp"

#include <memory>
#include <boost/beast.hpp>
#include <string>

namespace CAM::API {
    namespace HTTP = boost::beast::http;

    class Coordinator;

    class HttpRouter {
    public:
        explicit HttpRouter(std::shared_ptr<WebsocketManager> ws_manager,
            std::shared_ptr<WebRTC::PeerConnectionManager> pc_manager,
            std::shared_ptr<Call::BridgeManager> bridge_manager,
            std::shared_ptr<Call::RoomManager> room_manager,
            std::shared_ptr<Storage::CallLog> call_log,
            Coordinator& coordinator);

        HTTP::response<HTTP::string_body> route(const HTTP::request<HTTP::string_body>& req);

    private:
        static HTTP::response<HTTP::string_body> handle_options(const HTTP::request<HTTP::string_body>& req);
        HTTP::response<HTTP::string_body> handle_create_room(const HTTP::request<HTTP::string_body>& req);
        HTTP::response<HTTP::string_body> handle_join_room(const HTTP::request<HTTP::string_body>& req);
        HTTP::response<HTTP::string_body> handle_end_call(const HTTP::request<HTTP::string_body>& req);

        // false if one of them isn't connected
        bool start_call(const std::string& session1_id, const std::string& session2_id);

        // error is one of RoomManager's
        static HTTP::response<HTTP::string_body> make_room_error(const HTTP::request<HTTP::string_body>& req,
            const std::string& error);
        static HTTP::response<HTTP::string_body> make_json_response(HTTP::status status,
            const std::string& body, unsigned version, bool keep_alive);

        std::shared_ptr<WebsocketManager> ws_manager_;
        std::shared_ptr<WebRTC::PeerConnectionManager> pc_manager_;
        std::shared_ptr<Call::BridgeManager> bridge_manager_;
        std::shared_ptr<Call::RoomManager> room_manager_;
        std::shared_ptr<Storage::CallLog> call_log_;
        Coordinator* coordinator_ = nullptr;
    };
}