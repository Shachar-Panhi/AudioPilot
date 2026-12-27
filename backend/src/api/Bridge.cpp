#include "Bridge.hpp"

#include <spdlog/spdlog.h>
#include <string>
#include <utility>

namespace CAM::API {
    namespace {
        std::unique_ptr<PTTHandler> init_ptt_handler(
            const std::string& session_id,
            const std::shared_ptr<STTHandler>& stt_handler,
            const PTTHandler::TranscriptCallback& on_transcript)
        {
            auto ptt = PTTHandler::create(session_id, stt_handler, on_transcript);
            if (!ptt) {
                spdlog::error("Failed to create PTTHandler for session {}: {}", session_id, ptt.error());
                return nullptr;
            }
            return std::move(ptt.value());
        }

        std::unique_ptr<CallPipeline> init_pipeline(const std::string& session_id,
                                                    const std::shared_ptr<const DSP::MixingSamples>& mixing_samples) {
            auto pipeline = CallPipeline::create(session_id, mixing_samples);
            if (!pipeline) {
                spdlog::error("Failed to create CallPipeline for session {}: {}", session_id, pipeline.error());
                return nullptr;
            }
            return std::move(*pipeline);
        }
    }

    Bridge::Bridge(std::weak_ptr<PeerConnection> peer1,
                   std::weak_ptr<PeerConnection> peer2,
                   std::string session1_id,
                   std::string session2_id,
                   const std::shared_ptr<STTHandler>& stt_handler,
                   const PTTHandler::TranscriptCallback& on_transcript,
                   const std::shared_ptr<const DSP::MixingSamples>& mixing_samples)
        : peer1_(std::move(peer1)),
          peer2_(std::move(peer2)),
          session1_id_(std::move(session1_id)),
          session2_id_(std::move(session2_id)),
          ptt_handler1_(init_ptt_handler(session1_id_, stt_handler, on_transcript)),
          ptt_handler2_(init_ptt_handler(session2_id_, stt_handler, on_transcript)),
          pipeline1_(init_pipeline(session1_id_, mixing_samples)),
          pipeline2_(init_pipeline(session2_id_, mixing_samples)) {}

    bool Bridge::contains(const std::string& session_id) const {
        return session1_id_ == session_id || session2_id_ == session_id;
    }

    std::string Bridge::get_partner(const std::string& session_id) const {
        if (session1_id_ == session_id) {
            return session2_id_;
        }
        if (session2_id_ == session_id) {
            return session1_id_;
        }
        return "";
    }

    void Bridge::setup_routing() {
        bind_peer_audio(peer1_, peer2_, ptt_handler1_, pipeline1_);
        bind_peer_audio(peer2_, peer1_, ptt_handler2_, pipeline2_);
        bind_peer_ptt(peer1_, ptt_handler1_);
        bind_peer_ptt(peer2_, ptt_handler2_);
    }

    void Bridge::bind_peer_audio(const std::weak_ptr<PeerConnection>& source_peer,
                                 const std::weak_ptr<PeerConnection>& target_peer,
                                 const std::unique_ptr<PTTHandler>& ptt_handler,
                                 const std::unique_ptr<CallPipeline>& pipeline) {
        auto source = source_peer.lock();
        if (!source || !pipeline) {
            return;
        }

        // raw pointers are safe: the bridge owns both, and the callback keeps it alive while it runs
        source->set_audio_callback([weak_self = weak_from_this(), target_peer, handler_ptr = ptt_handler.get(),
                                    pipeline_ptr = pipeline.get()](const rtc::binary& packet) {
            auto self = weak_self.lock();
            if (!self) {
                return;
            }

            // during PTT the voice goes to the PTT handler only, and the partner gets silence
            const bool mute_voice = handler_ptr != nullptr && handler_ptr->process_packet(packet);
            const auto processed = pipeline_ptr->process(packet, mute_voice);
            if (!processed) {
                return;
            }

            if (auto target = target_peer.lock()) {
                target->send_audio_packet(*processed);
            }
        });
    }

    void Bridge::bind_peer_ptt(const std::weak_ptr<PeerConnection>& peer,
                               const std::unique_ptr<PTTHandler>& ptt_handler) {
        auto source = peer.lock();
        if (!source || !ptt_handler) {
            return;
        }

        // the raw pointer is safe for the same reason as in bind_peer_audio
        source->set_ptt_callback([weak_self = weak_from_this(), handler_ptr = ptt_handler.get()](bool active) {
            auto self = weak_self.lock();
            if (!self) {
                return;
            }

            if (active) {
                handler_ptr->start();
            } else {
                handler_ptr->stop();
            }
        });
    }

    void Bridge::set_ptt(const std::string& session_id, bool active) {
        const bool is_peer1 = (session_id == session1_id_);
        const bool is_peer2 = (session_id == session2_id_);
        if (!is_peer1 && !is_peer2) {
            return;
        }

        auto& handler = is_peer1 ? ptt_handler1_ : ptt_handler2_;
        if (!handler) {
            return;
        }

        if (active) {
            handler->start();
        } else {
            handler->stop();
        }
    }

    CallPipeline* Bridge::incoming_pipeline(const std::string& session_id) {
        // pipelines are named after whose voice they carry, so a user's incoming one is their partner's
        if (session_id == session1_id_) {
            return pipeline2_.get();
        }
        if (session_id == session2_id_) {
            return pipeline1_.get();
        }
        return nullptr;
    }

    std::expected<CommandResult, std::string> Bridge::apply_command(const std::string& session_id,
                                                                    const EffectCommand& command) {
        auto* pipeline = incoming_pipeline(session_id);
        if (pipeline == nullptr) {
            return std::unexpected("there's no call audio to change");
        }

        auto applied = pipeline->apply_command(command);
        return CommandResult{.effects_ = pipeline->effect_state(),
                             .refusal_ = applied ? std::nullopt : std::optional(std::move(applied.error()))};
    }

    std::optional<EffectState> Bridge::effects(const std::string& session_id) {
        const auto* pipeline = incoming_pipeline(session_id);
        if (pipeline == nullptr) {
            return std::nullopt;
        }
        return pipeline->effect_state();
    }

    const std::string& Bridge::get_session1() const {
        return session1_id_;
    }

    const std::string& Bridge::get_session2() const {
        return session2_id_;
    }
}