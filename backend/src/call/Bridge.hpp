#pragma once

#include "CallPipeline.hpp"
#include "commands/CommandRouter.hpp"
#include "webrtc/PeerConnection.hpp"
#include "PTTHandler.hpp"
#include "stt/STTHandler.hpp"

#include <expected>
#include <optional>
#include <string>
#include <memory>

namespace CAM::Call {
    // the speaker's pipeline's answer to a command
    struct CommandResult {
        EffectState effects_;                // the speaker's effects afterwards
        std::optional<std::string> refusal_; // why it wasn't applied, for the speaker
    };

    class Bridge : public std::enable_shared_from_this<Bridge> {
    public:
        Bridge(std::weak_ptr<WebRTC::PeerConnection> peer1,
               std::weak_ptr<WebRTC::PeerConnection> peer2,
               std::string session1_id,
               std::string session2_id,
               const std::shared_ptr<STT::STTHandler>& stt_handler,
               const PTTHandler::TranscriptCallback& on_transcript,
               const std::shared_ptr<const Effects::MixingSamples>& mixing_samples);

        bool contains(const std::string& session_id) const;
        std::string get_partner(const std::string& session_id) const;
        void setup_routing();

        const std::string& get_session1() const;
        const std::string& get_session2() const;

        // the pipeline carrying the partner's voice to this user, which their commands change. nullptr if they
        // aren't in this call or it has no pipeline
        [[nodiscard]] CallPipeline* incoming_pipeline(const std::string& session_id);

        // fails if the command can't reach a pipeline, which is a backend problem the speaker can't act on
        std::expected<CommandResult, std::string> apply_command(const std::string& session_id,
                                                                const Commands::EffectCommand& command);

        // nullopt if the user has no incoming pipeline
        [[nodiscard]] std::optional<EffectState> effects(const std::string& session_id);

    private:
        void bind_peer_audio(const std::weak_ptr<WebRTC::PeerConnection>& source_peer,
                             const std::weak_ptr<WebRTC::PeerConnection>& target_peer,
                             const std::unique_ptr<PTTHandler>& ptt_handler,
                             const std::unique_ptr<CallPipeline>& pipeline);
        void bind_peer_ptt(const std::weak_ptr<WebRTC::PeerConnection>& peer,
                           const std::unique_ptr<PTTHandler>& ptt_handler);

        std::weak_ptr<WebRTC::PeerConnection> peer1_;
        std::weak_ptr<WebRTC::PeerConnection> peer2_;
        std::string session1_id_;
        std::string session2_id_;

        std::unique_ptr<PTTHandler> ptt_handler1_;
        std::unique_ptr<PTTHandler> ptt_handler2_;

        // named after the user whose voice they carry
        std::unique_ptr<CallPipeline> pipeline1_; // peer1 -> peer2
        std::unique_ptr<CallPipeline> pipeline2_; // peer2 -> peer1
    };
}