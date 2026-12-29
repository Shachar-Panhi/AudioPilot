#include "coordinator.hpp"
#include "EffectEvents.hpp"
#include "commands/CommandParser.hpp"
#include "commands/CommandRouter.hpp"
#include "../utils/Utils.hpp"
#include "../utils/JsonUtils.hpp"
#include "types.hpp"

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace CAM::API {
    namespace {
        // serializes a packet and sends it to a session's websocket, if that session is still connected.
        // must run on the io executor.
        template <typename Packet>
        void send_to_session(const WebsocketManager& ws_manager, const std::string& session_id, const Packet& packet) {
            auto session = ws_manager.get_session(session_id);
            if (!session) {
                return;
            }

            auto json_str = CAM::Utils::serialize_json(packet);
            if (!json_str) {
                spdlog::error("[{}] Failed to serialize packet", session_id);
                return;
            }

            session->dispatch_message(std::move(*json_str));
        }

        // serializes a packet and sends it over the user's control channel. must run on the io executor.
        template <typename Packet>
        void send_to_peer(const WebRTC::PeerConnectionManager& pc_manager, const std::string& session_id,
                          const Packet& packet) {
            const auto peer = pc_manager.get_peer(session_id);
            if (!peer) {
                return;
            }

            const auto json_str = CAM::Utils::serialize_json(packet);
            if (!json_str) {
                spdlog::error("[{}] Failed to serialize packet", session_id);
                return;
            }

            peer->send_control_message(*json_str);
        }
    }

    Coordinator::Coordinator(boost::asio::any_io_executor executor,
        std::shared_ptr<WebsocketManager> ws_manager,
        std::shared_ptr<WebRTC::PeerConnectionManager> pc_manager, std::shared_ptr<STT::STTHandler> stt_handler,
        std::shared_ptr<const Effects::MixingSamples> mixing_samples,
        std::shared_ptr<Storage::StorageClient> storage_client)
    : executor_(std::move(executor)), noise_suppression_(stt_handler && stt_handler->noise_suppression()),
        ws_manager_(std::move(ws_manager)), pc_manager_(std::move(pc_manager)),
        bridge_manager_(std::make_shared<Call::BridgeManager>(std::move(stt_handler),
                                                              make_transcript_callback(),
                                                              std::move(mixing_samples))),
        room_manager_(std::make_shared<Call::RoomManager>()),
        call_log_(std::make_shared<Storage::CallLog>(std::move(storage_client))),
        router_(ws_manager_, pc_manager_, bridge_manager_, room_manager_, call_log_, *this) {}

    Call::PTTHandler::TranscriptCallback Coordinator::make_transcript_callback() {
        // called from any thread. the coordinator outlives the io loop, so `this` is safe, like in on_peer_leave
        return [this](const std::string& session_id, const Call::PTTHandler::Clip& clip,
                      std::expected<STT::STTHandler::Transcript, std::string> transcript) {
            SttResultPacket packet;
            packet.status = transcript ? "success" : "error";
            if (transcript && transcript->confidence >= STT::STTHandler::kMinCommandConfidence) {
                packet.command = Commands::CommandParser::parse(transcript->text).value_or("");
            }
            packet.text = transcript ? std::move(transcript->text) : std::move(transcript.error());
            auto command = Commands::CommandRouter::route(packet.command);

            auto status = Storage::CommandStatus::kError;
            if (transcript) {
                status = packet.command.empty() ? Storage::CommandStatus::kUnrecognized
                                                : Storage::CommandStatus::kRecognized;
            }
            const Storage::VoiceCommand saved{.released_at_ = clip.released_at_,
                                              .length_ = clip.length_,
                                              .noise_suppression_ = noise_suppression_,
                                              .latency_ = clip.latency_,
                                              .status_ = status};

            boost::asio::post(executor_, [this, session_id, packet = std::move(packet), command, saved]() {
                send_to_peer(*pc_manager_, session_id, packet);
                const auto command_id = call_log_->save_command(session_id, saved);
                if (!packet.command.empty()) {
                    apply_command(session_id, packet.command, command, command_id);
                }
            });
        };
    }

    void Coordinator::apply_command(const std::string& session_id, const std::string& command_text,
                                    const std::optional<Commands::EffectCommand>& command,
                                    const std::optional<std::string>& command_id) {
        if (!command) {
            // CommandParser returned a form CommandRouter doesn't know, so the two are out of sync
            spdlog::error("[{}] No route for command \"{}\"", session_id, command_text);
            return;
        }

        const auto before = bridge_manager_->effects(session_id);
        auto result = bridge_manager_->apply_command(session_id, *command);
        if (!result) {
            // a backend problem the user can't act on, so it stays in the logs
            spdlog::info("[{}] \"{}\" didn't reach a pipeline: {}", session_id, command_text, result.error());
            return;
        }

        if (result->refusal_) {
            spdlog::info("[{}] Didn't apply \"{}\": {}", session_id, command_text, *result->refusal_);
        } else {
            spdlog::info("[{}] Applied \"{}\" to their incoming audio", session_id, command_text);
        }
        if (before) {
            call_log_->save_effects(session_id, command_id, effect_events(*command, *before, *result));
        }
        send_effects_update(session_id, result->effects_, std::move(result->refusal_));
    }

    void Coordinator::send_effects_update(const std::string& session_id) {
        if (const auto effects = bridge_manager_->effects(session_id)) {
            send_effects_update(session_id, *effects, std::nullopt);
        }
    }

    void Coordinator::send_effects_update(const std::string& session_id, const Call::EffectState& effects,
                                          std::optional<std::string> error) {
        const EffectsUpdatePacket packet{
            .agc = effects.agc_,
            .pitch = effects.pitch_,
            .mixing = effects.mixing_.transform([](std::string_view object) { return std::string(object); }),
            .error = std::move(error)};
        send_to_peer(*pc_manager_, session_id, packet);
    }

    WsCallback Coordinator::process_ws_callback() {
        return [this](TCP::socket socket, HTTP::request<HTTP::string_body> req) {
            auto executor = socket.get_executor();
            
            auto session_id = CAM::Utils::generate_session_id();
            
            auto on_peer_join = [](const std::shared_ptr<WebRTC::PeerConnection>&) {};
            // fired from a libdatachannel thread, so hop onto the io executor before touching the managers
            auto on_peer_leave = [this, session_id](rtc::PeerConnection::State state) {
                const auto reason = state == rtc::PeerConnection::State::Failed ? Storage::EndReason::kError
                                                                                : Storage::EndReason::kDisconnect;
                boost::asio::post(executor_, [this, session_id, reason]() {
                    // on a bad connection it fires seconds late, when the user may already wait in a new room
                    if (bridge_manager_->contains(session_id)) {
                        disconnect_session(session_id, reason);
                    }
                });
            };

            auto peer_connection = std::make_shared<WebRTC::PeerConnection>(on_peer_join, on_peer_leave, session_id);

            // shows the user that every effect starts off. fired from a libdatachannel thread too
            peer_connection->set_control_open_callback([this, session_id]() {
                boost::asio::post(executor_, [this, session_id]() { send_effects_update(session_id); });
            });

            auto on_ws_join = [](const std::shared_ptr<WebsocketSession>&) {};
            auto on_ws_leave = [this, session_id](const std::shared_ptr<WebsocketSession>&) {
                disconnect_session(session_id, Storage::EndReason::kDisconnect);
                ws_manager_->remove(session_id);
                pc_manager_->remove(session_id);
            };
            
            auto websocket_session = std::make_shared<WebsocketSession>(std::move(socket), on_ws_join, on_ws_leave, session_id);

            ws_manager_->add(websocket_session, session_id);
            pc_manager_->add(peer_connection, session_id);

            peer_connection->set_signaling_callback([weak_ws = std::weak_ptr<WebsocketSession>(websocket_session)](std::string msg) {
                if (auto websocket = weak_ws.lock()) {
                    websocket->dispatch_message(std::move(msg));
                }
            });

            websocket_session->set_message_callback([peer = peer_connection](const std::string& msg) {
                peer->handle_signaling_message(msg);
            });

            boost::asio::co_spawn(executor, websocket_session->start(std::move(req)), boost::asio::detached);
        };
    }

    ApiCallback Coordinator::process_http_callback() {
        return [this](const HTTP::request<HTTP::string_body>& req) -> HTTP::response<HTTP::string_body> {
            return router_.route(req);
        };
    }

    void Coordinator::schedule_room_expiry(const std::string& room_id) {
        // the handler keeps the timer alive. closing the room doesn't cancel it, but expire_room() does nothing then
        auto timer = std::make_shared<boost::asio::steady_timer>(executor_, Call::RoomManager::kRoomLifetime);
        timer->async_wait([this, timer, room_id](const boost::system::error_code& errc) {
            if (!errc) {
                expire_room(room_id);
            }
        });
    }

    void Coordinator::expire_room(const std::string& room_id) {
        const auto creator_id = room_manager_->expire(room_id);
        if (!creator_id) {
            return;
        }

        spdlog::info("[{}] Their room expired", *creator_id);
        send_to_session(*ws_manager_, *creator_id,
                        ApiResponsePacket{.action = "disconnect", .status = std::string(Call::RoomManager::kExpired)});
    }

    void Coordinator::disconnect_session(const std::string& session_id, Storage::EndReason reason) {
        room_manager_->leave(session_id);

        if (pc_manager_->contains(session_id)) {
            pc_manager_->get_peer(session_id)->close();
        }

        if (bridge_manager_->contains(session_id)) {
            std::string partner_id = bridge_manager_->get_partner(session_id);
            bridge_manager_->remove_bridge(session_id);
            call_log_->end_call(session_id, reason);

            if (pc_manager_->contains(partner_id)) {
                pc_manager_->get_peer(partner_id)->close();
            }

            spdlog::info("Call ended between {} and {}", session_id, partner_id);

            ApiResponsePacket partner_res;
            partner_res.action = "disconnect";
            partner_res.status = "partner_disconnected";
            send_to_session(*ws_manager_, partner_id, partner_res);
        }
    }
}