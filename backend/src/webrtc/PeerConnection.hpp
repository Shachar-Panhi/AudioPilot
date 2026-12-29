#pragma once

#include <string>
#include <functional>
#include <memory>
#include <rtc/rtc.hpp>
#include <expected>
#include <optional>

namespace CAM::WebRTC {
    class PeerConnection : public std::enable_shared_from_this<PeerConnection> {
    public:
        static constexpr int kOpusPayloadType = 111;
        static constexpr auto kControlChannelLabel = "control";

        using SignalingCallback = std::function<void(std::string)>;
        using PeerCallback = std::function<void(const std::shared_ptr<PeerConnection>&)>;
        // the state is Closed or Failed
        using LeaveCallback = std::function<void(rtc::PeerConnection::State)>;
        using AudioPacketCallback = std::function<void(const rtc::binary&)>;
        using PttCallback = std::function<void(bool active)>;
        using ControlOpenCallback = std::function<void()>;

        PeerConnection(PeerCallback on_join, LeaveCallback on_leave, std::string session_id);
        void set_signaling_callback(SignalingCallback callback);
        void initialize_webrtc();

        std::expected<void, std::string> set_remote_description(const std::string& sdp);
        std::expected<void, std::string> set_remote_candidate(const std::string& candidate, const std::string& mid);
        void handle_signaling_message(const std::string& message);

        void set_audio_callback(AudioPacketCallback callback);
        void send_audio_packet(const rtc::binary& packet);

        // both run on a libdatachannel thread. set them before initialize_webrtc()
        void set_ptt_callback(PttCallback callback);
        void set_control_open_callback(ControlOpenCallback callback);

        // dropped if the channel isn't open. must run on the io executor, which also replaces the channel
        void send_control_message(const std::string& message);

        // whether PTT was pressed or released. nullopt if it isn't a PTT message
        static std::optional<bool> parse_ptt(const std::string& message);

        void setup_media_tracks();
        void setup_control_channel();
        void process_packets();
        static std::string enforce_16khz(std::string sdp);

        void close();

        void handle_state(rtc::PeerConnection::State state);
        void handle_description(const rtc::Description& description);
        void handle_candidate(const rtc::Candidate& candidate);

    private:
        std::string session_id_;
        
        std::shared_ptr<rtc::PeerConnection> rtc_connection_;
        std::shared_ptr<rtc::Track> audio_track_;
        std::shared_ptr<rtc::DataChannel> control_channel_; // a new one for each call

        SignalingCallback send_signaling_;
        AudioPacketCallback on_audio_packet_;
        PttCallback on_ptt_;
        ControlOpenCallback on_control_open_;
        
        PeerCallback on_join_;
        LeaveCallback on_leave_;
    };
}