#include "audio/AudioConversion.hpp"
#include "audio/AudioMetrics.hpp"
#include "audio/OpusTranscoder.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <span>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using CAM::Audio::resample;
using CAM::Audio::rms;
using CAM::Audio::stereo_to_mono;
using CAM::Audio::to_db;

namespace {
    // a second of audio at the call's rate
    constexpr auto kFrames = static_cast<size_t>(CAM::Audio::OpusTranscoder::kSampleRate);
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

    constexpr auto kCallRate = static_cast<std::uint32_t>(CAM::Audio::OpusTranscoder::kSampleRate);
    // common rates for downloaded sounds
    constexpr std::uint32_t kStudioRate = 48000;
    constexpr std::uint32_t kCdRate = 44100;
    // a clear tone well inside what the call's rate can hold
    constexpr float kToneHz = 1000.0F;

    // a second of a sine wave
    std::vector<float> sine(float frequency, std::uint32_t rate) {
        std::vector<float> samples(rate);
        for (size_t i = 0; i < samples.size(); ++i) {
            samples[i] = kAmplitude * std::sin(2.0F * std::numbers::pi_v<float> * frequency * static_cast<float>(i) /
                                               static_cast<float>(rate));
        }
        return samples;
    }

    // the middle half, away from the edges, where the filter has nothing to look at before the start or after the end
    std::span<const float> middle(const std::vector<float>& samples) {
        return std::span(samples).subspan(samples.size() / 4, samples.size() / 2);
    }

    // a tone's frequency, from how often it crosses zero: twice per cycle
    float frequency_of(std::span<const float> samples, std::uint32_t rate) {
        size_t crossings = 0;
        for (size_t i = 1; i < samples.size(); ++i) {
            if ((samples[i - 1] < 0.0F) != (samples[i] < 0.0F)) {
                ++crossings;
            }
        }
        const float seconds = static_cast<float>(samples.size()) / static_cast<float>(rate);
        return static_cast<float>(crossings) / 2.0F / seconds;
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
        // a third of the left channel, upside down: ~6.5dB lost, more than any recording in src/effects/sounds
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

TEST_CASE("Resampling to the same rate returns the samples as they were", "[AudioConversion]") {
    const auto tone = sine(kToneHz, kCallRate);
    const auto resampled = resample(tone, kCallRate, kCallRate);
    REQUIRE(resampled);
    CHECK(*resampled == tone);
}

TEST_CASE("A resampled second is a second at the new rate", "[AudioConversion]") {
    for (const std::uint32_t from_rate : {kStudioRate, kCdRate, kCallRate / 2}) {
        CAPTURE(from_rate);
        const auto resampled = resample(sine(kToneHz, from_rate), from_rate, kCallRate);
        REQUIRE(resampled);
        CHECK(resampled->size() == kCallRate);
    }
}

TEST_CASE("A tone keeps its pitch and level when resampled", "[AudioConversion]") {
    // down from common file rates, and up from a lower one
    for (const std::uint32_t from_rate : {kStudioRate, kCdRate, kCallRate / 2}) {
        CAPTURE(from_rate);
        const auto tone = sine(kToneHz, from_rate);
        const auto resampled = resample(tone, from_rate, kCallRate);
        REQUIRE(resampled);
        CHECK_THAT(frequency_of(middle(*resampled), kCallRate), WithinRel(kToneHz, 0.01F));
        CHECK_THAT(to_db(rms(middle(*resampled))) - to_db(rms(middle(tone))), WithinAbs(0.0, 0.1));
    }
}

TEST_CASE("Tones too high for the new rate are filtered out instead of folding back", "[AudioConversion]") {
    // above half the call's rate, so it can't be held at that rate. without filtering it would come back as a false
    // lower tone at about the same level
    constexpr float kTooHighHz = static_cast<float>(kCallRate) * 0.6F;
    const auto tone = sine(kTooHighHz, kStudioRate);
    const auto resampled = resample(tone, kStudioRate, kCallRate);
    REQUIRE(resampled);
    CHECK(to_db(rms(middle(*resampled))) - to_db(rms(middle(tone))) < -60.0F);
}

TEST_CASE("Samples or rates that can't be resampled are rejected", "[AudioConversion]") {
    const auto tone = sine(kToneHz, kCallRate);

    CHECK_FALSE(resample(std::vector<float>{}, kStudioRate, kCallRate));
    CHECK_FALSE(resample(tone, 0, kCallRate));
    CHECK_FALSE(resample(tone, kCallRate, 0));

    // libsamplerate can't change the rate by this much
    const auto too_far = resample(tone, kCallRate, 1);
    REQUIRE_FALSE(too_far);
    CHECK_FALSE(too_far.error().empty());
}
