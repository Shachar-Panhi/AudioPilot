#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "STTQueue.hpp"
#include "STTWorker.hpp"

namespace CAM::STT {
    class STTHandler {
    public:
        using Transcript = STTWorker::Transcript;
        using TranscribeCallback = STTQueue::Callback;

        // below this confidence a transcript isn't run as a command (the user is asked to repeat).
        // 0.5 blocks most prompt echoes (~0.5) while keeping real commands (~0.95); higher rejects short commands
        static constexpr float kMinCommandConfidence = 0.5F;

        // clips transcribed at the same time. each worker loads its own copy of the model. on a 7-core CPU, 2 cut the
        // last user's wait by a quarter, a third added almost nothing and a fourth made it slower
        static constexpr size_t kNumWorkers = 2;

        static std::expected<std::shared_ptr<STTHandler>, std::string>
        create(const std::filesystem::path& model_path,
               const std::filesystem::path& vad_model_path = {},
               bool use_gpu = true,
               bool enable_noise_suppression = false,
               const std::filesystem::path& grammar_path = {});

        ~STTHandler() = default;

        STTHandler(const STTHandler&) = delete;
        STTHandler& operator=(const STTHandler&) = delete;

        STTHandler(STTHandler&&) = delete;
        STTHandler& operator=(STTHandler&&) = delete;

        // noise_reference is the audio just before the clip. it's used to measure noise, not transcribed.
        // one session's callbacks come in the order of its calls, from a worker thread. a session with too many clips
        // waiting gets an error right away instead (STTQueue::kMaxWaitingClips)
        void transcribe_async(const std::string& session_id, std::vector<float> pcm_samples,
                              std::vector<float> noise_reference, TranscribeCallback callback);

        // whether clips go through noise suppression before Whisper
        [[nodiscard]] bool noise_suppression() const noexcept { return noise_suppression_; }

    private:
        STTHandler(std::vector<std::unique_ptr<STTWorker>> workers, bool noise_suppression);

        bool noise_suppression_;
        std::vector<std::unique_ptr<STTWorker>> workers_;
        STTQueue queue_; // after workers_, so its threads stop before the workers are destroyed
    };
}
