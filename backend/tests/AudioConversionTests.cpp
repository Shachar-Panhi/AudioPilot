#include "api/OpusTranscoder.hpp"
#include "dsp/AudioConversion.hpp"
#include "dsp/AudioMetrics.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <random>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using CAM::DSP::rms;
using CAM::DSP::stereo_to_mono;
using CAM::DSP::to_db;

namespace {
    // a second of audio at the call's rate
    constexpr auto kFrames = static_cast<size_t>(CAM::API::OpusTranscoder::kSampleRate);
    constexpr float kAmplitude = 0.25F;

    // fixed seed so every run sees the same noise
    std::vector<float> noise(unsigned seed) {
        std::mt19937 generator(seed);
        std::uniform_real_distribution<float> distribution(-kAmplitude, kAmplitude);
        std::vector<float> samples(kFrames);
        for (float& sample : samples) {
            sample = distribution(generator);
        }
        return samples;
    }

    std::vector<float> interleave(const std::vector<float>& left, const std::vector<float>& right) {
        std::vector<float> stereo;
        stereo.reserve(left.size() * 2);
        for (size_t i = 0; i < left.size(); ++i) {
            stereo.push_back(left[i]);
            stereo.push_back(right[i]);
        }
        return stereo;
    }

    // right is left scaled by `scale`, e.g. -1 for left upside down
    std::vector<float> scaled(const std::vector<float>& samples, float scale) {
        std::vector<float> result;
        result.reserve(samples.size());
        for (const float sample : samples) {
            result.push_back(sample * scale);
        }
        return result;
    }
}

TEST_CASE("Each left/right pair is averaged into one sample", "[AudioConversion]") {
    const auto mono = stereo_to_mono(std::vector<float>{0.5F, 0.5F, 0.5F, 0.0F, -0.5F, -0.25F});
    REQUIRE(mono);
    CHECK(*mono == std::vector<float>{0.5F, 0.25F, -0.375F});
}

TEST_CASE("Full-scale channels don't clip", "[AudioConversion]") {
    const auto mono = stereo_to_mono(std::vector<float>{1.0F, 1.0F, -1.0F, -1.0F, 1.0F, 1.0F});
    REQUIRE(mono);
    CHECK(*mono == std::vector<float>{1.0F, -1.0F, 1.0F});
}

TEST_CASE("Normal stereo keeps its level within 3dB", "[AudioConversion]") {
    const auto left = noise(1);
    const float channel_rms = rms(left);

    SECTION("the same sound in both channels keeps its level") {
        const auto mono = stereo_to_mono(interleave(left, left));
        REQUIRE(mono);
        CHECK(*mono == left);
    }

    SECTION("a silent channel halves it") {
        const auto mono = stereo_to_mono(interleave(left, std::vector<float>(kFrames, 0.0F)));
        REQUIRE(mono);
        CHECK_THAT(rms(*mono), WithinRel(channel_rms / 2.0F, 1e-5F));
    }

    SECTION("unrelated channels lose about 3dB") {
        const auto right = noise(2);
        const auto mono = stereo_to_mono(interleave(left, right));
        REQUIRE(mono);
        const float both_rms = rms(interleave(left, right));
        CHECK_THAT(to_db(rms(*mono)) - to_db(both_rms), WithinAbs(-3.0, 0.2));
    }

    SECTION("channels that partly pull against each other still load") {
        // a third of the left channel, upside down: ~6.5dB lost, more than any recording in src/dsp/sounds
        const auto mono = stereo_to_mono(interleave(left, scaled(left, -0.3F)));
        REQUIRE(mono);
    }
}

TEST_CASE("Channels that cancel out are rejected", "[AudioConversion]") {
    const auto left = noise(3);

    for (const float scale : {-1.0F, -0.95F}) {
        CAPTURE(scale);
        const auto mono = stereo_to_mono(interleave(left, scaled(left, scale)));
        REQUIRE_FALSE(mono);
        CHECK_FALSE(mono.error().empty());
    }
}

TEST_CASE("Silent stereo turns into silent mono, not a cancellation", "[AudioConversion]") {
    const auto mono = stereo_to_mono(std::vector<float>(4, 0.0F));
    REQUIRE(mono);
    CHECK(*mono == std::vector<float>(2, 0.0F));
}

TEST_CASE("Samples that aren't whole left/right pairs are rejected", "[AudioConversion]") {
    CHECK_FALSE(stereo_to_mono(std::vector<float>{}));
    CHECK_FALSE(stereo_to_mono(std::vector<float>{0.5F, 0.5F, 0.5F}));
}
