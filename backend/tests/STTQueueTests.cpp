#include "api/STTQueue.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <expected>
#include <future>
#include <mutex>
#include <semaphore>
#include <span>
#include <string>
#include <utility>
#include <vector>

using CAM::API::STTQueue;

namespace {
    static_assert(STTQueue::kMaxWaitingClips >= 2, "the order and fairness tests need two clips waiting");
    constexpr auto kMaxWaiting = static_cast<int>(STTQueue::kMaxWaitingClips);

    using Result = std::expected<STTQueue::Transcript, std::string>;

    // only reached when a test fails, so a broken queue fails instead of hanging
    constexpr std::chrono::seconds kTimeout{10};

    // the fake transcribers read a clip's number from its only sample, and return it as the text
    std::vector<float> clip(int number) {
        return {static_cast<float>(number)};
    }

    int number_of(std::span<const float> pcm_samples) {
        return static_cast<int>(pcm_samples.front());
    }

    Result transcript(int number) {
        return STTQueue::Transcript{.text = std::to_string(number), .confidence = 1.0F};
    }

    // holds a fake transcription until open() is called
    class Gate {
    public:
        void open() { opened_.set_value(); }
        void wait() const { future_.wait_for(kTimeout); }

    private:
        std::promise<void> opened_;
        std::shared_future<void> future_ = opened_.get_future().share();
    };

    // collects texts from the worker threads
    class Log {
    public:
        STTQueue::Callback record(std::string prefix = "") {
            return [this, prefix = std::move(prefix)](const Result& result) {
                {
                    const std::scoped_lock lock(mutex_);
                    texts_.push_back(prefix + (result ? result->text : result.error()));
                }
                added_.release();
            };
        }

        bool wait_for(std::size_t count) {
            for (std::size_t i = 0; i < count; ++i) {
                if (!added_.try_acquire_for(kTimeout)) {
                    return false;
                }
            }
            return true;
        }

        std::vector<std::string> texts() {
            const std::scoped_lock lock(mutex_);
            return texts_;
        }

    private:
        std::mutex mutex_;
        std::vector<std::string> texts_;
        std::counting_semaphore<> added_{0};
    };
}

TEST_CASE("different sessions are transcribed at the same time", "[STTQueue]") {
    std::counting_semaphore<> started{0};
    Gate gate;
    const auto transcribe = [&](const std::vector<float>& pcm_samples, std::span<const float>) {
        started.release();
        gate.wait();
        return transcript(number_of(pcm_samples));
    };
    Log log;
    STTQueue queue({transcribe, transcribe});

    queue.push("a", clip(1), {}, log.record());
    queue.push("b", clip(2), {}, log.record());

    // both start although neither can finish yet
    CHECK(started.try_acquire_for(kTimeout));
    CHECK(started.try_acquire_for(kTimeout));

    gate.open();
    CHECK(log.wait_for(2));
}

TEST_CASE("one session's clips are never transcribed at the same time", "[STTQueue]") {
    constexpr int kSlowClip = 0;
    Gate gate;
    std::counting_semaphore<> slow_started{0};
    const auto transcribe = [&](const std::vector<float>& pcm_samples, std::span<const float>) {
        const int number = number_of(pcm_samples);
        if (number == kSlowClip) {
            slow_started.release();
            gate.wait();
        }
        return transcript(number);
    };
    Log log;
    STTQueue queue({transcribe, transcribe});

    queue.push("a", clip(kSlowClip), {}, log.record("a"));
    REQUIRE(slow_started.try_acquire_for(kTimeout));
    queue.push("a", clip(1), {}, log.record("a"));

    // the second worker is free, as it takes b's clips, but it must leave a's next clip alone
    queue.push("b", clip(2), {}, log.record("b"));
    queue.push("b", clip(3), {}, log.record("b"));
    CHECK(log.wait_for(2));
    CHECK(log.texts() == std::vector<std::string>{"b2", "b3"});

    gate.open();
    CHECK(log.wait_for(2));
    CHECK(log.texts() == std::vector<std::string>{"b2", "b3", "a0", "a1"});
}

TEST_CASE("the next clip waits until the previous callback returns", "[STTQueue]") {
    const auto transcribe = [](const std::vector<float>& pcm_samples, std::span<const float>) {
        return transcript(number_of(pcm_samples));
    };
    Gate gate;
    std::counting_semaphore<> callback_started{0};
    Log log;
    STTQueue queue({transcribe, transcribe});

    queue.push("a", clip(0), {}, [&](const Result&) {
        callback_started.release();
        gate.wait();
    });
    REQUIRE(callback_started.try_acquire_for(kTimeout));
    queue.push("a", clip(1), {}, log.record("a"));

    // the second worker is free, as it takes b's clips, but it must leave a's next clip alone
    queue.push("b", clip(2), {}, log.record("b"));
    queue.push("b", clip(3), {}, log.record("b"));
    CHECK(log.wait_for(2));
    CHECK(log.texts() == std::vector<std::string>{"b2", "b3"});

    gate.open();
    CHECK(log.wait_for(1));
    CHECK(log.texts() == std::vector<std::string>{"b2", "b3", "a1"});
}

TEST_CASE("a session with many clips doesn't hold up the others", "[STTQueue]") {
    Gate gate;
    std::counting_semaphore<> started{0};
    const auto transcribe = [&](const std::vector<float>& pcm_samples, std::span<const float>) {
        const int number = number_of(pcm_samples);
        if (number == 0) {
            started.release();
            gate.wait();
        }
        return transcript(number);
    };
    Log log;
    STTQueue queue({transcribe}); // one worker, so the order is always the same

    queue.push("a", clip(0), {}, log.record("a"));
    REQUIRE(started.try_acquire_for(kTimeout));
    for (int number = 1; number <= 2; ++number) {
        queue.push("a", clip(number), {}, log.record("a"));
    }
    for (int number = 1; number <= 2; ++number) {
        queue.push("b", clip(number), {}, log.record("b"));
    }
    queue.push("c", clip(1), {}, log.record("c"));
    gate.open();

    CHECK(log.wait_for(6));
    CHECK(log.texts() == std::vector<std::string>{"a0", "b1", "c1", "a1", "b2", "a2"});
}

TEST_CASE("every result reaches its own session, in order", "[STTQueue]") {
    constexpr int kSessions = 100;
    constexpr int kClips = kMaxWaiting;
    const auto transcribe = [](const std::vector<float>& pcm_samples, std::span<const float>) {
        return transcript(number_of(pcm_samples));
    };
    std::vector<Log> logs(kSessions);
    std::vector<std::vector<std::string>> expected(kSessions);
    {
        STTQueue queue({transcribe, transcribe, transcribe});
        for (int number = 0; number < kClips; ++number) {
            for (int session = 0; session < kSessions; ++session) {
                const int unique = (session * kClips) + number;
                const auto index = static_cast<std::size_t>(session);
                queue.push("session" + std::to_string(session), clip(unique), {}, logs[index].record());
                expected[index].push_back(std::to_string(unique));
            }
        }
    }

    for (std::size_t session = 0; session < kSessions; ++session) {
        CAPTURE(session);
        CHECK(logs[session].texts() == expected[session]);
    }
}

TEST_CASE("the clip and its noise reference reach the transcriber", "[STTQueue]") {
    std::vector<float> seen_clip;
    std::vector<float> seen_reference;
    const std::vector<float> pcm_samples{0.1F, 0.2F, 0.3F};
    const std::vector<float> noise_reference{0.4F, 0.5F};
    {
        STTQueue queue({[&](std::vector<float> samples, std::span<const float> reference) {
            seen_clip = std::move(samples);
            seen_reference.assign(reference.begin(), reference.end());
            return transcript(0);
        }});
        queue.push("a", pcm_samples, noise_reference, nullptr); // a missing callback is fine
    }

    CHECK(seen_clip == pcm_samples);
    CHECK(seen_reference == noise_reference);
}

TEST_CASE("a failed transcription is reported, and the session's next clip still runs", "[STTQueue]") {
    Log log;
    {
        STTQueue queue({[](const std::vector<float>& pcm_samples, std::span<const float>) -> Result {
            const int number = number_of(pcm_samples);
            if (number == 0) {
                return std::unexpected("whisper failed");
            }
            return transcript(number);
        }});
        queue.push("a", clip(0), {}, log.record());
        queue.push("a", clip(1), {}, log.record());
    }

    CHECK(log.texts() == std::vector<std::string>{"whisper failed", "1"});
}

TEST_CASE("a clip over the limit is refused right away, and the waiting ones are kept", "[STTQueue]") {
    Gate gate;
    std::counting_semaphore<> started{0};
    const auto transcribe = [&](const std::vector<float>& pcm_samples, std::span<const float>) {
        started.release();
        gate.wait();
        return transcript(number_of(pcm_samples));
    };
    Log log;
    Log refused;
    Log other;
    std::vector<std::string> expected{"0"};
    STTQueue queue({transcribe});

    queue.push("a", clip(0), {}, log.record());
    REQUIRE(started.try_acquire_for(kTimeout)); // being transcribed, so it doesn't count as waiting
    for (int number = 1; number <= kMaxWaiting; ++number) {
        queue.push("a", clip(number), {}, log.record());
        expected.push_back(std::to_string(number));
    }

    queue.push("a", clip(kMaxWaiting + 1), {}, refused.record());
    queue.push("a", clip(kMaxWaiting + 2), {}, nullptr); // a missing callback is fine
    CHECK(refused.texts() == std::vector<std::string>{std::string(STTQueue::kTooManyWaiting)});
    CHECK(log.texts().empty());

    // the limit is per session, so others aren't refused
    queue.push("b", clip(0), {}, other.record());
    CHECK(other.texts().empty());

    gate.open();
    CHECK(log.wait_for(expected.size()));
    CHECK(log.texts() == expected);
    CHECK(other.wait_for(1));
    CHECK(other.texts() == std::vector<std::string>{"0"});
}

TEST_CASE("each finished clip makes room for one more", "[STTQueue]") {
    std::counting_semaphore<> started{0};
    std::counting_semaphore<> finish{0};
    const auto transcribe = [&](const std::vector<float>& pcm_samples, std::span<const float>) {
        started.release();
        (void)finish.try_acquire_for(kTimeout);
        return transcript(number_of(pcm_samples));
    };
    Log log;
    Log refused;
    STTQueue queue({transcribe});

    queue.push("a", clip(0), {}, log.record());
    REQUIRE(started.try_acquire_for(kTimeout));
    for (int number = 1; number <= kMaxWaiting; ++number) {
        queue.push("a", clip(number), {}, log.record());
    }
    queue.push("a", clip(0), {}, refused.record());
    CHECK(refused.texts().size() == 1);

    // the first clip is done and the second is being transcribed, so one place is free
    finish.release();
    REQUIRE(started.try_acquire_for(kTimeout));
    queue.push("a", clip(kMaxWaiting + 1), {}, log.record());
    CHECK(refused.texts().size() == 1);
    queue.push("a", clip(0), {}, refused.record());
    CHECK(refused.texts().size() == 2);

    finish.release(kMaxWaiting + 1);
    CHECK(log.wait_for(STTQueue::kMaxWaitingClips + 2));
    CHECK(log.texts().back() == std::to_string(kMaxWaiting + 1));
}

TEST_CASE("destroying the queue finishes the waiting clips first", "[STTQueue]") {
    Gate gate;
    std::counting_semaphore<> started{0};
    const auto transcribe = [&](const std::vector<float>& pcm_samples, std::span<const float>) {
        const int number = number_of(pcm_samples);
        if (number == 0) {
            started.release();
            gate.wait();
        }
        return transcript(number);
    };
    Log log;
    std::vector<std::string> expected;
    {
        STTQueue queue({transcribe, transcribe});
        for (int number = 0; number < kMaxWaiting; ++number) {
            queue.push("a", clip(number), {}, log.record());
            expected.push_back(std::to_string(number));
        }
        REQUIRE(started.try_acquire_for(kTimeout));
        gate.open();
    }

    CHECK(log.texts() == expected);
}
