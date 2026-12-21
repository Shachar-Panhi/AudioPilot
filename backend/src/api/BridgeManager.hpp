#pragma once

#include "Bridge.hpp"
#include "STTHandler.hpp"

#include <expected>
#include <optional>
#include <unordered_map>
#include <memory>
#include <string>

namespace CAM::API {
    class BridgeManager {
    public:
        BridgeManager(std::shared_ptr<STTHandler> stt_handler, PTTHandler::TranscriptCallback on_transcript,
                      std::shared_ptr<const DSP::MixingSamples> mixing_samples);

        void create_bridge(const std::shared_ptr<PeerConnection>& pc1,
                           const std::shared_ptr<PeerConnection>& pc2,
                           const std::string& session1_id,
                           const std::string& session2_id);
        void remove_bridge(const std::string& session_id);

        bool contains(const std::string& session_id) const;
        std::string get_partner(const std::string& session_id) const;

        bool set_ptt(const std::string& session_id, bool active);

        // changes how the speaker hears their partner. fails if it can't reach their pipeline, e.g. the call ended
        std::expected<CommandResult, std::string> apply_command(const std::string& session_id,
                                                                const EffectCommand& command);

        // nullopt if they aren't in a call
        [[nodiscard]] std::optional<EffectState> effects(const std::string& session_id) const;

    private:
        std::shared_ptr<STTHandler> stt_handler_;
        PTTHandler::TranscriptCallback on_transcript_;
        std::shared_ptr<const DSP::MixingSamples> mixing_samples_;
        std::unordered_map<std::string, std::shared_ptr<Bridge>> bridged_sessions_;
    };
}