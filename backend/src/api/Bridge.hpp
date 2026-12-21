#pragma once

#include "CallPipeline.hpp"
#include "PeerConnection.hpp"
#include "PTTHandler.hpp"
#include "STTHandler.hpp"

#include <string>
#include <memory>

namespace CAM::API {
    class Bridge : public std::enable_shared_from_this<Bridge> {
    public:
        Bridge(std::weak_ptr<PeerConnection> peer1,
               std::weak_ptr<PeerConnection> peer2,
               std::string session1_id,
               std::string session2_id,
               const std::shared_ptr<STTHandler>& stt_handler,
               const PTTHandler::TranscriptCallback& on_transcript);

        bool contains(const std::string& session_id) const;
        std::string get_partner(const std::string& session_id) const;
        void setup_routing();

        const std::string& get_session1() const;
        const std::string& get_session2() const;

        void set_ptt(const std::string& session_id, bool active);

    private:
        void bind_peer_audio(const std::weak_ptr<PeerConnection>& source_peer,
                             const std::weak_ptr<PeerConnection>& target_peer,
                             const std::unique_ptr<PTTHandler>& ptt_handler,
                             const std::unique_ptr<CallPipeline>& pipeline);

        std::weak_ptr<PeerConnection> peer1_;
        std::weak_ptr<PeerConnection> peer2_;
        std::string session1_id_;
        std::string session2_id_;

        std::unique_ptr<PTTHandler> ptt_handler1_;
        std::unique_ptr<PTTHandler> ptt_handler2_;

        // named after the user whose voice they carry
        std::unique_ptr<CallPipeline> pipeline1_; // peer1 -> peer2
        std::unique_ptr<CallPipeline> pipeline2_; // peer2 -> peer1
    };
}