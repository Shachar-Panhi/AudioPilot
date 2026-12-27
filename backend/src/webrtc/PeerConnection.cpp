#include "PeerConnection.hpp"
#include "api/types.hpp"
#include "../utils/JsonUtils.hpp"

#include <spdlog/spdlog.h>
#include <utility>
#include <string_view>

namespace {
    std::string_view state_to_string(rtc::PeerConnection::State state) {
        switch (state) {
            case rtc::PeerConnection::State::New: return "New";
            case rtc::PeerConnection::State::Connecting: return "Connecting";
            case rtc::PeerConnection::State::Connected: return "Connected";
            case rtc::PeerConnection::State::Disconnected: return "Disconnected";
            case rtc::PeerConnection::State::Failed: return "Failed";
            case rtc::PeerConnection::State::Closed: return "Closed";
            default: return "Unknown";
        }
    }
}

namespace CAM::WebRTC {
    PeerConnection::PeerConnection(PeerCallback on_join, PeerCallback on_leave, std::string session_id)
    : on_join_(std::move(on_join)), on_leave_(std::move(on_leave)), session_id_(std::move(session_id)) {}

    void PeerConnection::set_signaling_callback(SignalingCallback callback) {
        send_signaling_ = std::move(callback);
    }

    void PeerConnection::set_audio_callback(AudioPacketCallback callback) {
        on_audio_packet_ = std::move(callback);
    }

    void PeerConnection::set_ptt_callback(PttCallback callback) {
        on_ptt_ = std::move(callback);
    }

    void PeerConnection::set_control_open_callback(ControlOpenCallback callback) {
        on_control_open_ = std::move(callback);
    }

    void PeerConnection::initialize_webrtc() {
        rtc::Configuration config;
        // creating the control channel would otherwise send the offer itself, before everything is set up
        config.disableAutoNegotiation = true;
        rtc_connection_ = std::make_shared<rtc::PeerConnection>(config);

        rtc_connection_->onStateChange([weak_self = weak_from_this()](rtc::PeerConnection::State state) {
            if (auto self = weak_self.lock()) {
                self->handle_state(state);
            }
        });

        rtc_connection_->onLocalDescription([weak_self = weak_from_this()](const rtc::Description& description) {
            if (auto self = weak_self.lock()) {
                self->handle_description(description);
            }
        });

        rtc_connection_->onLocalCandidate([weak_self = weak_from_this()](const rtc::Candidate& candidate) {
            if (auto self = weak_self.lock()) {
                self->handle_candidate(candidate);
            }
        });

        if (on_join_) {
            on_join_(shared_from_this());
        }

        setup_media_tracks();
        setup_control_channel();
        process_packets();

        // sends the offer, so it's last
        rtc_connection_->setLocalDescription();
    }

    void PeerConnection::setup_media_tracks() {
        rtc::Description::Audio media("audio", rtc::Description::Direction::SendRecv);
        media.addOpusCodec(kOpusPayloadType);

        audio_track_ = rtc_connection_->addTrack(media);
        audio_track_->setMediaHandler(std::make_shared<rtc::RtcpReceivingSession>());
    }

    void PeerConnection::setup_control_channel() {
        // reliable and ordered by default, so a PTT release can't overtake its press
        control_channel_ = rtc_connection_->createDataChannel(kControlChannelLabel);

        control_channel_->onOpen([session_id = session_id_, on_open = on_control_open_]() {
            spdlog::info("[{}] Control channel open", session_id);
            if (on_open) {
                on_open();
            }
        });
        control_channel_->onClosed([session_id = session_id_]() {
            spdlog::info("[{}] Control channel closed", session_id);
        });
        // the channel gets its own copy of the callback, so a late message can't reach the next call
        control_channel_->onMessage([session_id = session_id_, on_ptt = on_ptt_](const rtc::message_variant& message) {
            const auto* text = std::get_if<std::string>(&message);
            const auto active = text != nullptr ? parse_ptt(*text) : std::nullopt;
            if (!active) {
                spdlog::warn("[{}] Ignored an unknown control message", session_id);
                return;
            }

            if (on_ptt) {
                on_ptt(*active);
            }
        });
    }

    void PeerConnection::send_control_message(const std::string& message) {
        if (!control_channel_ || !control_channel_->isOpen()) {
            spdlog::warn("[{}] Dropped a control message, the channel isn't open", session_id_);
            return;
        }

        try {
            control_channel_->send(message);
        } catch (const std::exception& error) {
            // the channel can close between the check and the send
            spdlog::warn("[{}] Failed to send a control message: {}", session_id_, error.what());
        }
    }

    std::optional<bool> PeerConnection::parse_ptt(const std::string& message) {
        const auto packet = CAM::Utils::parse_json<API::PttPacket>(message);
        if (!packet || packet->type != "ptt") {
            return std::nullopt;
        }
        return packet->active;
    }

    void PeerConnection::send_audio_packet(const rtc::binary& packet) {
        if (audio_track_ && audio_track_->isOpen()) {
            audio_track_->send(packet);
        }
    }

    void PeerConnection::process_packets() {
        audio_track_->onMessage([weak_self = weak_from_this()](rtc::message_variant message) {
            auto* data = std::get_if<rtc::binary>(&message);
            if (!data) {
                return;
            }

            if (auto self = weak_self.lock()) {
                if (self->on_audio_packet_) {
                    self->on_audio_packet_(*data);
                }
            }
        });
    }

    std::string PeerConnection::enforce_16khz(std::string sdp) {
        size_t fmtp_pos = sdp.find("a=fmtp:");
        if (fmtp_pos != std::string::npos) {
            size_t end_of_line = sdp.find("\r\n", fmtp_pos);
            
            if (end_of_line != std::string::npos) {
                sdp.insert(end_of_line, ";maxplaybackrate=16000;sprop-maxcapturerate=16000;maxaveragebitrate=64000;cbr=1;usedtx=0;ptime=20;minptime=20;maxptime=20;stereo=0;sprop-stereo=0");
            }
        }

        if (!sdp.contains("a=ptime:")) {
            size_t m_pos = sdp.find("m=audio");
            if (m_pos != std::string::npos) {
                size_t m_end = sdp.find("\r\n", m_pos);
                if (m_end != std::string::npos) {
                    sdp.insert(m_end + 2, "a=ptime:20\r\na=maxptime:20\r\n");
                }
            }
        }
        
        return sdp;
    }

    void PeerConnection::handle_state(rtc::PeerConnection::State state) {
        spdlog::debug("[{}] Current WebRTC State: {}", session_id_, state_to_string(state));

        if (state == rtc::PeerConnection::State::Closed || 
            state == rtc::PeerConnection::State::Failed) {
            if (on_leave_) {
                on_leave_(shared_from_this());
            }
        }
    }

    void PeerConnection::handle_description(const rtc::Description& description) {
        if (!send_signaling_) {
            return;
        }

        API::SdpOfferPacket packet;
        packet.session_id = session_id_;
        
        std::string modified_sdp = enforce_16khz(std::string(description));
        packet.sdp = modified_sdp;
        
        auto json_result = CAM::Utils::serialize_json(packet);
        if (!json_result) {
            spdlog::error("Failed to write the signaling packet to json");
            return;
        }

        send_signaling_(std::move(json_result.value()));
    }

    void PeerConnection::handle_candidate(const rtc::Candidate& candidate) {
        if (!send_signaling_) {
            return;
        }

        API::IceOfferPacket packet;
        packet.session_id = session_id_;
        packet.candidate = std::string(candidate);
        packet.sdpMid = candidate.mid();
        
        auto json_result = CAM::Utils::serialize_json(packet);
        
        if (!json_result) {
            spdlog::error("failed to write candidate to json");
            return;
        }
        
        send_signaling_(std::move(json_result.value()));
    }

    std::expected<void, std::string> PeerConnection::set_remote_description(const std::string& sdp) {
        try {
            std::string sdp_type = "answer"; // the client is the one sending the offer so the server will send the answer
            rtc_connection_->setRemoteDescription(rtc::Description(sdp, sdp_type));
            return {};
        } catch (std::exception& error) {
            return std::unexpected(error.what());
        }
    }

    std::expected<void, std::string> PeerConnection::set_remote_candidate(const std::string& candidate, const std::string& mid) {
        try {
            rtc_connection_->addRemoteCandidate(rtc::Candidate(candidate, mid));
            return {};
        } catch (std::exception& error) {
            return std::unexpected(error.what());
        }
    }

    void PeerConnection::handle_signaling_message(const std::string& message) {

        auto sdp_result = CAM::Utils::parse_json<API::SdpOfferPacket>(message);
        if (sdp_result) {
            spdlog::debug("[{}] Received WebRTC SDP Answer", session_id_);
            
            auto result = set_remote_description(sdp_result.value().sdp);
            if (!result.has_value()) {
                spdlog::error("[{}] Failed to apply remote description: {}", session_id_, result.error());
            }
            return;
        }

        auto ice_result = CAM::Utils::parse_json<API::IceOfferPacket>(message);
        if (ice_result) {
            spdlog::debug("[{}] Received ICE Candidate", session_id_);

            auto result = set_remote_candidate(ice_result.value().candidate, ice_result.value().sdpMid.value_or(""));
            if (!result.has_value()) {
                spdlog::error("[{}] Failed to apply ICE candidate: {}", session_id_, result.error());
            }
            return;
        }

        spdlog::error("json parsing error: message did not match any known struct");
    }

    void PeerConnection::close() {
        if (rtc_connection_) {
            rtc_connection_->close();
        }
    }
}