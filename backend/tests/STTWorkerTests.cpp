#include "api/STTWorker.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>

using Catch::Matchers::ContainsSubstring;
using CAM::API::STTWorker;

// transcribing needs a Whisper model, so only the ways create() can fail are tested here

namespace {
    namespace FS = std::filesystem;

    constexpr bool kUseGpu = false;
    constexpr bool kNoiseSuppression = true;

    // a fresh folder for one test case's files. each case gets its own, since ctest runs them as separate processes
    FS::path scratch_dir(const char* name) {
        const auto dir = FS::path(TEST_OUTPUT_DIR) / "STTWorkerTests" / name;
        FS::remove_all(dir);
        FS::create_directories(dir);
        return dir;
    }
}

TEST_CASE("a missing model file is an error naming the file", "[STTWorker]") {
    const auto path = scratch_dir("missing") / "no-such-model.bin";

    const auto worker = STTWorker::create(path, {}, kUseGpu, kNoiseSuppression, nullptr);

    REQUIRE_FALSE(worker.has_value());
    CHECK_THAT(worker.error(), ContainsSubstring(path.string()));
}

TEST_CASE("a file that isn't a Whisper model is an error naming the file", "[STTWorker]") {
    const auto path = scratch_dir("invalid") / "not-a-model.bin";
    std::ofstream(path) << "not a model";

    const auto worker = STTWorker::create(path, {}, kUseGpu, kNoiseSuppression, nullptr);

    REQUIRE_FALSE(worker.has_value());
    CHECK_THAT(worker.error(), ContainsSubstring(path.string()));
}
