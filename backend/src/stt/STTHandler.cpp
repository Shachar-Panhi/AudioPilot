#include "STTHandler.hpp"

#include <span>
#include <spdlog/spdlog.h>
#include <utility>

namespace CAM::STT {

    namespace {
        std::vector<STTQueue::Transcribe> transcribe_functions(const std::vector<std::unique_ptr<STTWorker>>& workers) {
            std::vector<STTQueue::Transcribe> functions;
            functions.reserve(workers.size());
            for (const auto& worker : workers) {
                functions.emplace_back([worker = worker.get()](std::vector<float> pcm_samples,
                                                               std::span<const float> noise_reference) {
                    return worker->transcribe(std::move(pcm_samples), noise_reference);
                });
            }
            return functions;
        }
    }

    STTHandler::STTHandler(std::vector<std::unique_ptr<STTWorker>> workers, bool noise_suppression)
        : noise_suppression_(noise_suppression),
          workers_(std::move(workers)),
          queue_(transcribe_functions(workers_)) {}

    std::expected<std::shared_ptr<STTHandler>, std::string>
    STTHandler::create(const std::filesystem::path& model_path,
                       const std::filesystem::path& vad_model_path,
                       bool use_gpu,
                       bool enable_noise_suppression,
                       const std::filesystem::path& grammar_path) {
        whisper_log_set([](enum ggml_log_level, const char*, void*) {}, nullptr);

        std::shared_ptr<const Commands::CommandGrammar> grammar;
        if (!grammar_path.empty()) {
            auto loaded = Commands::CommandGrammar::load(grammar_path);
            if (!loaded) {
                return std::unexpected(loaded.error());
            }
            grammar = std::make_shared<const Commands::CommandGrammar>(std::move(*loaded));
            spdlog::info("Whisper command grammar enabled: {}", grammar_path.string());
        }

        std::filesystem::path valid_vad_path;
        if (!vad_model_path.empty() && std::filesystem::exists(vad_model_path)) {
            valid_vad_path = vad_model_path;
            spdlog::info("Whisper VAD model enabled: {}", valid_vad_path.string());
        }

        std::vector<std::unique_ptr<STTWorker>> workers;
        workers.reserve(kNumWorkers);
        for (size_t i = 0; i < kNumWorkers; ++i) {
            auto worker = STTWorker::create(model_path, valid_vad_path, use_gpu, enable_noise_suppression, grammar);
            if (!worker) {
                return std::unexpected(std::move(worker.error()));
            }
            workers.push_back(std::move(*worker));
        }

        spdlog::info("Whisper STT initialized ({}, {} workers, server noise suppression {}). System optimizations: {}",
                     model_path.filename().string(),
                     workers.size(),
                     enable_noise_suppression ? "on" : "off",
                     whisper_print_system_info());

        return std::shared_ptr<STTHandler>(new STTHandler(std::move(workers), enable_noise_suppression));
    }

    void STTHandler::transcribe_async(const std::string& session_id, std::vector<float> pcm_samples,
                                      std::vector<float> noise_reference, TranscribeCallback callback) {
        queue_.push(session_id, std::move(pcm_samples), std::move(noise_reference), std::move(callback));
    }

}
