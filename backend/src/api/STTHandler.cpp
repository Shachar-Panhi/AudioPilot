#include "STTHandler.hpp"

#include <spdlog/spdlog.h>
#include <utility>

namespace CAM::API {

    STTHandler::STTHandler(std::unique_ptr<STTWorker> worker)
        : worker_(std::move(worker)) {}

    STTHandler::~STTHandler() {
        worker_pool_.join();
    }

    std::expected<std::shared_ptr<STTHandler>, std::string>
    STTHandler::create(const std::filesystem::path& model_path,
                       const std::filesystem::path& vad_model_path,
                       bool use_gpu,
                       bool enable_noise_suppression,
                       const std::filesystem::path& grammar_path) {
        whisper_log_set([](enum ggml_log_level, const char*, void*) {}, nullptr);

        std::shared_ptr<const CommandGrammar> grammar;
        if (!grammar_path.empty()) {
            auto loaded = CommandGrammar::load(grammar_path);
            if (!loaded) {
                return std::unexpected(loaded.error());
            }
            grammar = std::make_shared<const CommandGrammar>(std::move(*loaded));
            spdlog::info("Whisper command grammar enabled: {}", grammar_path.string());
        }

        std::filesystem::path valid_vad_path;
        if (!vad_model_path.empty() && std::filesystem::exists(vad_model_path)) {
            valid_vad_path = vad_model_path;
            spdlog::info("Whisper VAD model enabled: {}", valid_vad_path.string());
        }

        auto worker = STTWorker::create(model_path, valid_vad_path, use_gpu, enable_noise_suppression,
                                        std::move(grammar));
        if (!worker) {
            return std::unexpected(std::move(worker.error()));
        }

        spdlog::info("Whisper STT initialized ({}, server noise suppression {}). System optimizations: {}",
                     model_path.filename().string(),
                     enable_noise_suppression ? "on" : "off",
                     whisper_print_system_info());

        return std::shared_ptr<STTHandler>(new STTHandler(std::move(*worker)));
    }

    std::expected<STTHandler::Transcript, std::string>
    STTHandler::transcribe(std::vector<float> pcm_samples, std::span<const float> noise_reference) {
        const std::scoped_lock lock(mutex_);
        return worker_->transcribe(std::move(pcm_samples), noise_reference);
    }

    void STTHandler::transcribe_async(std::vector<float> pcm_samples, std::vector<float> noise_reference,
                                      TranscribeCallback callback) {
        boost::asio::post(worker_pool_, [self = shared_from_this(),
                                         samples = std::move(pcm_samples),
                                         reference = std::move(noise_reference),
                                         callback = std::move(callback)]() mutable {
            auto result = self->transcribe(std::move(samples), reference);
            if (callback) {
                callback(std::move(result));
            }
        });
    }

}
