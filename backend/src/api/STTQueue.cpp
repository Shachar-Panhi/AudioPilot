#include "STTQueue.hpp"

#include <utility>

namespace CAM::API {

    STTQueue::STTQueue(std::vector<Transcribe> workers) {
        threads_.reserve(workers.size());
        for (auto& transcribe : workers) {
            threads_.emplace_back([this, transcribe = std::move(transcribe)] { run_worker(transcribe); });
        }
    }

    STTQueue::~STTQueue() {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        work_ready_.notify_all();
        threads_.clear(); // joins them while the queues still exist
    }

    void STTQueue::push(const std::string& session_id, std::vector<float> pcm_samples,
                        std::vector<float> noise_reference, Callback callback) {
        std::unique_lock lock(mutex_);
        const auto [session, is_new] = waiting_.try_emplace(session_id);
        auto& clips = session->second;
        if (clips.size() >= kMaxWaitingClips) {
            lock.unlock(); // the callback isn't ours, so it never runs under the lock
            if (callback) {
                callback(std::unexpected(std::string(kTooManyWaiting)));
            }
            return;
        }

        clips.push_back({.pcm_samples_ = std::move(pcm_samples),
                         .noise_reference_ = std::move(noise_reference),
                         .callback_ = std::move(callback)});
        if (!is_new) {
            return; // already in line, or its worker puts it back when the current clip is done
        }
        line_.push_back(session_id);
        lock.unlock();
        work_ready_.notify_one();
    }

    void STTQueue::run_worker(const Transcribe& transcribe) {
        std::unique_lock lock(mutex_);
        while (true) {
            work_ready_.wait(lock, [this] { return stopping_ || !line_.empty(); });
            if (line_.empty()) {
                return; // stopping. a session that's still being transcribed is finished by its own worker
            }

            const std::string session_id = std::move(line_.front());
            line_.pop_front();
            auto& clips = waiting_.at(session_id); // stays valid while unlocked: only this worker removes it
            Job job = std::move(clips.front());
            clips.pop_front();

            lock.unlock();
            auto result = transcribe(std::move(job.pcm_samples_), job.noise_reference_);
            if (job.callback_) {
                job.callback_(std::move(result));
            }
            lock.lock();

            if (clips.empty()) {
                waiting_.erase(session_id);
            } else {
                line_.push_back(session_id);
                work_ready_.notify_one();
            }
        }
    }

}
