#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "api/OpusTranscoder.hpp"

namespace CAM::Tests {

    // path to a recorded clip in tests/data. TEST_DATA_DIR is set by CMake so tests can run from any directory
    inline std::filesystem::path test_data_path(std::string_view file_name) {
        return std::filesystem::path(TEST_DATA_DIR) / file_name;
    }

    // reads a clip as float samples in [-1, 1).
    // expects the format and settings that the clips in tests/data are recorded in. Other clips will fail
    inline std::expected<std::vector<float>, std::string> load_wav(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        const std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};

        // header fields are little-endian
        const auto byte = [&](size_t offset) { return static_cast<std::uint32_t>(bytes[offset]); };
        const auto u16 = [&](size_t offset) { return byte(offset) | (byte(offset + 1) << 8U); };
        const auto tag = [&](size_t offset, std::string_view name) {
            return std::ranges::equal(std::span(bytes).subspan(offset, 4), name);
        };

        constexpr size_t kHeaderSize = 44;
        const bool valid = bytes.size() > kHeaderSize && tag(0, "RIFF") && tag(8, "WAVE") && tag(12, "fmt ") &&
                           tag(36, "data") && u16(20) == 1 && u16(34) == 16 && // PCM, 16-bit
                           std::cmp_equal(u16(22), API::OpusTranscoder::kChannels) &&
                           std::cmp_equal(u16(24) | (u16(26) << 16U), API::OpusTranscoder::kSampleRate);
        if (!valid) {
            return std::unexpected(std::format("load_wav: {} is missing or isn't a 16-bit PCM mono {}Hz WAV",
                                               path.string(), API::OpusTranscoder::kSampleRate));
        }

        std::vector<float> samples((bytes.size() - kHeaderSize) / 2);
        for (size_t i = 0; i < samples.size(); ++i) {
            samples[i] = static_cast<float>(static_cast<std::int16_t>(u16(kHeaderSize + (i * 2)))) / 32768.0F;
        }
        return samples;
    }

} // namespace CAM::Tests
