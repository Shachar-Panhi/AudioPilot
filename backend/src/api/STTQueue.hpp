#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <expected>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "STTWorker.hpp"

namespace CAM::API {

    // Shares the STT workers between sessions. Each session has its own queue, and the sessions wait in one line:
    //   1. A free worker takes the first session in line and transcribes its oldest clip.
    //   2. If the session has more clips, it goes to the back of the line.
    // A session leaves the line while its clip is transcribed, so its results come back in order, and a session
    // with many clips gets one turn at a time like everyone else.
    class STTQueue {
    public:
        using Transcript = STTWorker::Transcript;
        using Transcribe =
            std::function<std::expected<Transcript, std::string>(std::vector<float>, std::span<const float>)>;
        using Callback = std::function<void(std::expected<Transcript, std::string>)>;

        // clips a session can have waiting, not counting the one being transcribed. 3 is enough for a few quick
        // commands in a row while the server is busy. with more, commands would take effect long after they were said
        static constexpr size_t kMaxWaitingClips = 3;

        // shown to the user
        static constexpr std::string_view kTooManyWaiting =
            "too many commands are still waiting. Please try again in a moment.";

        // starts one thread per worker. each function is only ever called from its own thread
        explicit STTQueue(std::vector<Transcribe> workers);

        // finishes every waiting clip first
        ~STTQueue();

        STTQueue(const STTQueue&) = delete;
        STTQueue& operator=(const STTQueue&) = delete;

        STTQueue(STTQueue&&) = delete;
        STTQueue& operator=(STTQueue&&) = delete;

        // the callback runs on a worker thread, and the session's next clip waits until it returns.
        // a clip over kMaxWaitingClips is refused: its callback gets kTooManyWaiting before push() returns.
        // the waiting clips are kept, since skipping a command would change the user's final effects
        void push(const std::string& session_id, std::vector<float> pcm_samples, std::vector<float> noise_reference,
                  Callback callback);

    private:
        struct Job {
            std::vector<float> pcm_samples_;
            std::vector<float> noise_reference_;
            Callback callback_;
        };

        void run_worker(const Transcribe& transcribe);

        std::mutex mutex_;
        std::condition_variable work_ready_;
        // clips waiting per session. a session stays here while its last clip is transcribed, then it's removed
        std::unordered_map<std::string, std::deque<Job>> waiting_;
        std::deque<std::string> line_; // sessions waiting for a worker, each at most once
        bool stopping_ = false;

        std::vector<std::jthread> threads_;
    };

}
