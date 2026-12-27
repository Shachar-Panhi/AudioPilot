#include "WavLoader.hpp"
#include "audio/OpusTranscoder.hpp"
#include "commands/CommandParser.hpp"
#include "effects/MixingSampleLoader.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <dr_wav.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::WithinAbs;
using CAM::Effects::kMaxWavDurationSec;
using CAM::Effects::load_mixing_sample;
using CAM::Effects::load_mixing_samples;
using CAM::Effects::read_call_wav;
using CAM::Effects::read_wav;

namespace {
    namespace FS = std::filesystem;

    constexpr auto kCallRate = static_cast<std::uint32_t>(CAM::Audio::OpusTranscoder::kSampleRate);
    constexpr auto kCallChannels = static_cast<std::uint32_t>(CAM::Audio::OpusTranscoder::kChannels);

    // a fresh folder for one test case's files. each case gets its own, since ctest runs them as separate processes
    FS::path scratch_dir(std::string_view name) {
        const auto dir = FS::path(TEST_OUTPUT_DIR) / "MixingSampleLoaderTests" / name;
        FS::remove_all(dir);
        FS::create_directories(dir);
        return dir;
    }

    drwav_data_format wav_format(std::uint32_t format, std::uint32_t channels, std::uint32_t sample_rate,
                                 std::uint32_t bits) {
        return {.container = drwav_container_riff,
                .format = format,
                .channels = channels,
                .sampleRate = sample_rate,
                .bitsPerSample = bits};
    }

    drwav_data_format call_format() {
        return wav_format(DR_WAVE_FORMAT_PCM, kCallChannels, kCallRate, 16);
    }

    // writes data as is into the file's data chunk, so it must already be in the given format
    void write_wav(const FS::path& path, const drwav_data_format& format, std::span<const std::uint8_t> data) {
        drwav wav{};
        REQUIRE(drwav_init_file_write(&wav, path.c_str(), &format, nullptr) == DRWAV_TRUE);
        CHECK(drwav_write_raw(&wav, data.size(), data.data()) == data.size());
        drwav_uninit(&wav);
    }

    // 16-bit PCM samples as little-endian bytes
    std::vector<std::uint8_t> pcm16(std::span<const std::int16_t> samples) {
        std::vector<std::uint8_t> bytes;
        for (const std::int16_t sample : samples) {
            const auto bits = static_cast<std::uint16_t>(sample);
            bytes.push_back(static_cast<std::uint8_t>(bits & 0xFFU));
            bytes.push_back(static_cast<std::uint8_t>(bits >> 8U));
        }
        return bytes;
    }

    std::vector<std::uint8_t> pcm16(std::initializer_list<std::int16_t> samples) {
        return pcm16(std::span(samples.begin(), samples.size()));
    }

    // a second of the same 16-bit sample in every channel, at the given rate
    std::vector<std::uint8_t> pcm16_second(std::uint32_t rate, std::uint32_t channels, std::int16_t sample) {
        return pcm16(std::vector<std::int16_t>(static_cast<size_t>(rate) * channels, sample));
    }
}

TEST_CASE("16-bit PCM is read as floats in [-1, 1]", "[MixingSampleLoader]") {
    const auto path = scratch_dir("pcm16") / "call.wav";
    write_wav(path, call_format(), pcm16({0, 16384, -16384, -32768}));

    const auto audio = read_wav(path);
    REQUIRE(audio);
    CHECK(audio->channels_ == kCallChannels);
    CHECK(audio->sample_rate_ == kCallRate);
    CHECK(audio->samples_ == std::vector<float>{0.0F, 0.5F, -0.5F, -1.0F});
}

TEST_CASE("PCM at other bit depths, rates and channel counts is read in its own format", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("other_pcm");

    SECTION("stereo at another rate keeps its channels interleaved") {
        constexpr std::uint32_t kRate = kCallRate * 2;
        write_wav(dir / "stereo.wav", wav_format(DR_WAVE_FORMAT_PCM, 2, kRate, 16), pcm16({16384, -16384, 0, 0}));
        const auto audio = read_wav(dir / "stereo.wav");
        REQUIRE(audio);
        CHECK(audio->channels_ == 2);
        CHECK(audio->sample_rate_ == kRate);
        CHECK(audio->samples_ == std::vector<float>{0.5F, -0.5F, 0.0F, 0.0F});
    }

    SECTION("8-bit, which is unsigned around 128") {
        const std::vector<std::uint8_t> data = {128, 0};
        write_wav(dir / "pcm8.wav", wav_format(DR_WAVE_FORMAT_PCM, kCallChannels, kCallRate, 8), data);
        const auto audio = read_wav(dir / "pcm8.wav");
        REQUIRE(audio);
        REQUIRE(audio->samples_.size() == 2);
        CHECK_THAT(audio->samples_[0], WithinAbs(0.0, 0.01));
        CHECK_THAT(audio->samples_[1], WithinAbs(-1.0, 1e-6));
    }

    SECTION("24-bit") {
        const std::vector<std::uint8_t> data = {0x00, 0x00, 0x40, 0x00, 0x00, 0xC0}; // half scale, then minus half
        write_wav(dir / "pcm24.wav", wav_format(DR_WAVE_FORMAT_PCM, kCallChannels, kCallRate, 24), data);
        const auto audio = read_wav(dir / "pcm24.wav");
        REQUIRE(audio);
        CHECK(audio->samples_ == std::vector<float>{0.5F, -0.5F});
    }
}

TEST_CASE("Codecs and float samples stored as WAV are rejected", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("codecs");
    const std::vector<std::uint8_t> data(64, 0x55);

    // G.711, the issue's example of a WAV that isn't PCM
    write_wav(dir / "alaw.wav", wav_format(DR_WAVE_FORMAT_ALAW, kCallChannels, kCallRate, 8), data);
    write_wav(dir / "mulaw.wav", wav_format(DR_WAVE_FORMAT_MULAW, kCallChannels, kCallRate, 8), data);
    write_wav(dir / "float.wav", wav_format(DR_WAVE_FORMAT_IEEE_FLOAT, kCallChannels, kCallRate, 32), data);

    for (const auto* name : {"alaw.wav", "mulaw.wav", "float.wav"}) {
        CAPTURE(name);
        const auto audio = read_wav(dir / name);
        REQUIRE_FALSE(audio);
        CHECK_FALSE(audio.error().empty());
    }
}

TEST_CASE("Files that aren't usable WAVs are rejected", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("unusable");

    SECTION("missing") {
        CHECK_FALSE(read_wav(dir / "missing.wav"));
        CHECK_FALSE(read_wav(dir)); // a folder, not a file
    }

    SECTION("empty or not a WAV") {
        std::ofstream(dir / "empty.wav").close();
        std::ofstream(dir / "text.wav") << "not a wav file, just some text that's long enough to be a header";
        CHECK_FALSE(read_wav(dir / "empty.wav"));
        CHECK_FALSE(read_wav(dir / "text.wav"));
    }

    SECTION("no samples") {
        write_wav(dir / "silent.wav", call_format(), {});
        CHECK_FALSE(read_wav(dir / "silent.wav"));
    }

}

TEST_CASE("A file cut short is read up to where it ends", "[MixingSampleLoader]") {
    const auto path = scratch_dir("cut") / "cut.wav";
    const std::vector<std::uint8_t> data(1000, 0);
    write_wav(path, call_format(), data);
    FS::resize_file(path, FS::file_size(path) - (data.size() / 2));

    // dr_wav shrinks the data chunk to what the file holds, so the samples that made it are still usable
    const auto audio = read_wav(path);
    REQUIRE(audio);
    CHECK(audio->samples_.size() == data.size() / 2 / sizeof(std::int16_t));
}

TEST_CASE("Files up to kMaxWavDurationSec are read and longer ones are rejected", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("duration");
    // the lowest common rate at 8 bits keeps the files small
    constexpr std::uint32_t kRate = 8000;
    const auto format = wav_format(DR_WAVE_FORMAT_PCM, 1, kRate, 8);

    const std::vector<std::uint8_t> longest(static_cast<size_t>(kRate) * kMaxWavDurationSec, 128);
    write_wav(dir / "longest.wav", format, longest);
    CHECK(read_wav(dir / "longest.wav"));

    const std::vector<std::uint8_t> too_long(longest.size() + 1, 128);
    write_wav(dir / "too_long.wav", format, too_long);
    CHECK_FALSE(read_wav(dir / "too_long.wav"));
}

TEST_CASE("read_call_wav only accepts the call's format", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("call_format");
    const auto data = pcm16({100, -100});

    write_wav(dir / "call.wav", call_format(), data);
    const auto call = read_call_wav(dir / "call.wav");
    REQUIRE(call);
    CHECK(call->size() == 2);

    write_wav(dir / "stereo.wav", wav_format(DR_WAVE_FORMAT_PCM, kCallChannels + 1, kCallRate, 16), data);
    write_wav(dir / "rate.wav", wav_format(DR_WAVE_FORMAT_PCM, kCallChannels, kCallRate * 2, 16), data);
    CHECK_FALSE(read_call_wav(dir / "stereo.wav"));
    CHECK_FALSE(read_call_wav(dir / "rate.wav"));
}

TEST_CASE("Every mixing object has a sound that loads", "[MixingSampleLoader]") {
    for (const auto name : CAM::Commands::CommandParser::kMixingObjects) {
        CAPTURE(name);
        const auto sound = load_mixing_sample(MIXING_SOUNDS_DIR, name);
        CHECK(sound);
        CHECK_FALSE(sound.value_or(std::vector<float>{}).empty());
    }
}

TEST_CASE("load_mixing_sample reads <name>.wav from the folder it's given", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("mixing_sample");
    const auto name = CAM::Commands::CommandParser::kMixingObjects.front();
    const auto file = dir / std::format("{}.wav", name);

    SECTION("a file in the call's format") {
        write_wav(file, call_format(), pcm16({16384, -16384}));
        const auto sound = load_mixing_sample(dir, name);
        REQUIRE(sound);
        CHECK(*sound == std::vector<float>{0.5F, -0.5F});
    }

    SECTION("a missing file") {
        CHECK_FALSE(load_mixing_sample(dir, name));
    }
}

TEST_CASE("load_mixing_sample converts other formats to the call's", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("mixing_conversion");
    const auto name = CAM::Commands::CommandParser::kMixingObjects.front();
    const auto file = dir / std::format("{}.wav", name);
    // a common rate for downloaded sounds
    constexpr std::uint32_t kStudioRate = 48000;
    constexpr std::int16_t kHalfScale = 16384;

    SECTION("stereo is mixed down to mono") {
        write_wav(file, wav_format(DR_WAVE_FORMAT_PCM, 2, kCallRate, 16), pcm16({kHalfScale, 0, -kHalfScale, -kHalfScale}));
        const auto sound = load_mixing_sample(dir, name);
        REQUIRE(sound);
        CHECK(*sound == std::vector<float>{0.25F, -0.5F});
    }

    SECTION("another rate is resampled to the call's") {
        write_wav(file, wav_format(DR_WAVE_FORMAT_PCM, 1, kStudioRate, 16), pcm16_second(kStudioRate, 1, kHalfScale));
        const auto sound = load_mixing_sample(dir, name);
        REQUIRE(sound);
        CHECK(sound->size() == kCallRate);
    }

    SECTION("stereo at another rate gets both") {
        write_wav(file, wav_format(DR_WAVE_FORMAT_PCM, 2, kStudioRate, 16), pcm16_second(kStudioRate, 2, kHalfScale));
        const auto sound = load_mixing_sample(dir, name);
        REQUIRE(sound);
        CHECK(sound->size() == kCallRate);
    }

    SECTION("more than 2 channels are rejected") {
        write_wav(file, wav_format(DR_WAVE_FORMAT_PCM, 3, kCallRate, 16), pcm16({0, 0, 0}));
        const auto sound = load_mixing_sample(dir, name);
        REQUIRE_FALSE(sound);
        CHECK_FALSE(sound.error().empty());
    }

    SECTION("stereo whose channels cancel out is rejected") {
        write_wav(file, wav_format(DR_WAVE_FORMAT_PCM, 2, kCallRate, 16), pcm16({kHalfScale, -kHalfScale}));
        const auto sound = load_mixing_sample(dir, name);
        REQUIRE_FALSE(sound);
        CHECK_FALSE(sound.error().empty());
    }
}

TEST_CASE("load_mixing_sample only looks up mixing objects", "[MixingSampleLoader]") {
    const auto name = std::string(CAM::Commands::CommandParser::kMixingObjects.front());

    // the last two point at the real sound through the path, which mustn't work
    const std::vector<std::string> bad_names = {"", "dog", "../sounds/" + name,
                                                (FS::path(MIXING_SOUNDS_DIR) / name).string()};
    for (const auto& bad : bad_names) {
        CAPTURE(bad);
        const auto sound = load_mixing_sample(MIXING_SOUNDS_DIR, bad);
        REQUIRE_FALSE(sound);
        CHECK_FALSE(sound.error().empty());
    }
}

TEST_CASE("Every recorded test clip loads in the call's format", "[MixingSampleLoader]") {
    size_t clips = 0;
    for (const auto& entry : FS::directory_iterator(CAM::Tests::test_data_path(""))) {
        if (entry.path().extension() != ".wav") {
            continue;
        }
        CAPTURE(entry.path().filename().string());
        CHECK(CAM::Tests::load_wav(entry.path()));
        ++clips;
    }
    CHECK(clips > 0);
}

TEST_CASE("load_mixing_samples loads every mixing sound from the backend's folder", "[MixingSampleLoader]") {
    const auto samples = load_mixing_samples(MIXING_SOUNDS_DIR);
    CHECK(samples.errors_.empty());
    REQUIRE(samples.sounds_.size() == CAM::Commands::CommandParser::kMixingObjects.size());
    for (const auto name : CAM::Commands::CommandParser::kMixingObjects) {
        CAPTURE(name);
        const auto found = samples.sounds_.find(name);
        REQUIRE(found != samples.sounds_.end());
        REQUIRE(found->second != nullptr);
        CHECK(*found->second == load_mixing_sample(MIXING_SOUNDS_DIR, name).value_or(std::vector<float>{}));
    }
}

TEST_CASE("A sound that doesn't load is left out, and the rest still load", "[MixingSampleLoader]") {
    const auto dir = scratch_dir("mixing_samples");
    const auto loads = CAM::Commands::CommandParser::kMixingObjects.front();
    const auto broken = CAM::Commands::CommandParser::kMixingObjects.back();
    write_wav(dir / std::format("{}.wav", loads), call_format(), pcm16({16384, -16384}));
    {
        std::ofstream not_a_wav(dir / std::format("{}.wav", broken));
        not_a_wav << "not a wav file";
    }

    // every other object has no file at all
    const auto samples = load_mixing_samples(dir);
    REQUIRE(samples.sounds_.size() == 1);
    REQUIRE(samples.sounds_.contains(loads));
    CHECK(*samples.sounds_.at(loads) == std::vector<float>{0.5F, -0.5F});
    CHECK(samples.errors_.size() == CAM::Commands::CommandParser::kMixingObjects.size() - 1);
    CHECK(std::ranges::any_of(samples.errors_, [&](const std::string& error) { return error.contains(broken); }));
}
