#pragma once

#include "WebsocketSession.hpp"
#include "WebsocketManager.hpp"
#include "webrtc/PeerConnectionManager.hpp"
#include "call/BridgeManager.hpp"
#include "call/RoomManager.hpp"
#include "storage/CallLog.hpp"
#include "storage/StorageClient.hpp"
#include "HttpRouter.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <string>

namespace CAM::API {
    using TCP = boost::asio::ip::tcp;
    namespace HTTP = boost::beast::http;
    
    using WsCallback = std::function<void(TCP::socket, HTTP::request<HTTP::string_body>)>;
    using ApiCallback = std::function<HTTP::response<HTTP::string_body>(HTTP::request<HTTP::string_body>)>;
    
    class Coordinator {
    public:
        Coordinator(boost::asio::any_io_executor executor,
            std::shared_ptr<WebsocketManager> ws_manager,
            std::shared_ptr<WebRTC::PeerConnectionManager> pc_manager,
            std::shared_ptr<STT::STTHandler> stt_handler,
            std::shared_ptr<const Effects::MixingSamples> mixing_samples,
            std::shared_ptr<Storage::StorageClient> storage_client);
        
        WsCallback process_ws_callback(); 
        ApiCallback process_http_callback();  
        
        // ends the call if the user is in one, and closes their room. reason is why they left the call
        void disconnect_session(const std::string& session_id, Storage::EndReason reason);

        // expires the room after RoomManager::kRoomLifetime, unless someone joined by then
        void schedule_room_expiry(const std::string& room_id);
        // tells the creator if the room expired. must run on the io executor
        void expire_room(const std::string& room_id);

        // sends the user their effects, e.g. at the start of a call. must run on the io executor
        void send_effects_update(const std::string& session_id);

    private:
        Call::PTTHandler::TranscriptCallback make_transcript_callback();

        // command_id is the command's ID in the call log. must run on the io executor
        void apply_command(const std::string& session_id, const std::string& command_text,
                           const std::optional<Commands::EffectCommand>& command,
                           const std::optional<std::string>& command_id);
        void send_effects_update(const std::string& session_id, const Call::EffectState& effects,
                                 std::optional<std::string> error);

        boost::asio::any_io_executor executor_;
        bool noise_suppression_; // on voice commands, for the call log
        std::shared_ptr<WebsocketManager> ws_manager_;    
        std::shared_ptr<WebRTC::PeerConnectionManager> pc_manager_;    
        std::shared_ptr<Call::BridgeManager> bridge_manager_;
        std::shared_ptr<Call::RoomManager> room_manager_;
        std::shared_ptr<Storage::CallLog> call_log_;
        HttpRouter router_;
    };
}