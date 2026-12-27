#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "effects/MixingSampleLoader.hpp"

namespace CAM::Tests {

    // path to a recorded clip in tests/data. TEST_DATA_DIR is set by CMake so tests can run from any directory
    inline std::filesystem::path test_data_path(std::string_view file_name) {
        return std::filesystem::path(TEST_DATA_DIR) / file_name;
    }

    // reads a clip as float samples in [-1, 1], through the same dr_wav reader the backend uses.
    // fails unless the clip is PCM, mono, at OpusTranscoder::kSampleRate
    inline std::expected<std::vector<float>, std::string> load_wav(const std::filesystem::path& path) {
        return Effects::read_call_wav(path);
    }

} // namespace CAM::Tests
