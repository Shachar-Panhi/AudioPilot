#pragma once

#include <boost/asio/post.hpp>
#include <boost/asio/thread_pool.hpp>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "STTWorker.hpp"

namespace CAM::API {
    class STTHandler : public std::enable_shared_from_this<STTHandler> {
    public:
        using Transcript = STTWorker::Transcript;
        using TranscribeCallback = std::function<void(std::expected<Transcript, std::string>)>;

        // below this confidence a transcript isn't run as a command (the user is asked to repeat).
        // 0.5 blocks most prompt echoes (~0.5) while keeping real commands (~0.95); higher rejects short commands
        static constexpr float kMinCommandConfidence = 0.5F;

        static std::expected<std::shared_ptr<STTHandler>, std::string>
        create(const std::filesystem::path& model_path,
               const std::filesystem::path& vad_model_path = {},
               bool use_gpu = true,
               bool enable_noise_suppression = false,
               const std::filesystem::path& grammar_path = {});

        ~STTHandler();

        STTHandler(const STTHandler&) = delete;
        STTHandler& operator=(const STTHandler&) = delete;

        STTHandler(STTHandler&&) = delete;
        STTHandler& operator=(STTHandler&&) = delete;

        // noise_reference is the audio just before the clip. it's used to measure noise, not transcribed
        std::expected<Transcript, std::string>
        transcribe(std::vector<float> pcm_samples, std::span<const float> noise_reference = {});

        void transcribe_async(std::vector<float> pcm_samples, std::vector<float> noise_reference,
                              TranscribeCallback callback);

    private:
        explicit STTHandler(std::unique_ptr<STTWorker> worker);

        std::unique_ptr<STTWorker> worker_;
        std::mutex mutex_; // the worker handles one clip at a time
        boost::asio::thread_pool worker_pool_{1};
    };
}
