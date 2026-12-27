#include "WavLoader.hpp"
#include "audio/AudioMetrics.hpp"
#include "audio/NoiseSuppressor.hpp"
#include "audio/OpusTranscoder.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <random>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using CAM::Audio::NoiseSuppressor;
using CAM::Audio::rms;

namespace {
    constexpr size_t kSampleRate = CAM::Audio::OpusTranscoder::kSampleRate;
    constexpr size_t kClipSamples = kSampleRate;          // 1s
    constexpr size_t kReferenceSamples = kSampleRate / 2; // 0.5s
    constexpr float kNoiseAmplitude = 0.05F;

    // fixed seed so every run sees the same noise
    std::vector<float> white_noise(size_t count, unsigned seed, float amplitude = kNoiseAmplitude) {
        std::mt19937 generator(seed);
        std::uniform_real_distribution<float> distribution(-amplitude, amplitude);
        std::vector<float> samples(count);
        std::ranges::generate(samples, [&] { return distribution(generator); });
        return samples;
    }

    std::vector<float> sine(size_t count, float frequency, float amplitude) {
        std::vector<float> samples(count);
        for (size_t i = 0; i < count; ++i) {
            const auto time = static_cast<float>(i) / static_cast<float>(kSampleRate);
            samples[i] = amplitude * std::sin(2.0F * std::numbers::pi_v<float> * frequency * time);
        }
        return samples;
    }

    NoiseSuppressor make_suppressor() {
        auto suppressor = NoiseSuppressor::create();
        REQUIRE(suppressor);
        return std::move(*suppressor);
    }

    std::vector<float> load_clip(std::string_view name) {
        auto clip = CAM::Tests::load_wav(CAM::Tests::test_data_path(name));
        if (!clip) {
            FAIL(clip.error());
        }
        return std::move(*clip);
    }

    // RMS of every full 20ms frame
    std::vector<float> frame_levels(std::span<const float> samples) {
        constexpr auto kFrameSize = static_cast<size_t>(CAM::Audio::OpusTranscoder::kFrameSize);
        std::vector<float> levels;
        for (size_t start = 0; start + kFrameSize <= samples.size(); start += kFrameSize) {
            levels.push_back(rms(samples.subspan(start, kFrameSize)));
        }
        return levels;
    }

    // the level that `fraction` of the frames are quieter than
    float percentile(std::vector<float> levels, float fraction) {
        const auto rank = static_cast<size_t>(fraction * static_cast<float>(levels.size() - 1));
        std::ranges::nth_element(levels, levels.begin() + static_cast<std::ptrdiff_t>(rank));
        return levels[rank];
    }
}

TEST_CASE("The noise suppressor can be created", "[NoiseSuppressor]") {
    CHECK(NoiseSuppressor::create().has_value());
}

TEST_CASE("Clips too short to measure are left untouched", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();

    SECTION("empty clip") {
        std::vector<float> samples;
        suppressor.process(samples);
        CHECK(samples.empty());
    }

    SECTION("a handful of samples") {
        auto samples = white_noise(16, 1);
        const auto original = samples;
        suppressor.process(samples);
        CHECK(samples == original);
    }
}

TEST_CASE("Silence stays silent", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();
    std::vector<float> samples(kClipSamples, 0.0F);
    suppressor.process(samples);
    CHECK(std::ranges::all_of(samples, [](float sample) { return sample == 0.0F; }));
}

TEST_CASE("Steady noise is reduced", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();
    auto samples = white_noise(kClipSamples, 2);
    const float input_rms = rms(samples);

    SECTION("with a noise reference") {
        const auto reference = white_noise(kReferenceSamples, 3);
        suppressor.process(samples, reference);
        CHECK(rms(samples) < input_rms * 0.8F);
    }

    SECTION("without a noise reference") {
        suppressor.process(samples);
        CHECK(rms(samples) < input_rms * 0.8F);
    }
}

TEST_CASE("Speech over noise is kept while the noise around it is reduced", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();

    // a tone in the middle half of the clip stands in for speech. a tone that never stops would look like hum
    const size_t speech_start = kClipSamples / 4;
    const size_t speech_end = 3 * kClipSamples / 4;
    const auto tone = sine(kClipSamples, 1000.0F, 0.3F);
    auto samples = white_noise(kClipSamples, 4);
    for (size_t i = speech_start; i < speech_end; ++i) {
        samples[i] += tone[i];
    }
    const auto noisy = samples;
    const auto reference = white_noise(kReferenceSamples, 5);

    suppressor.process(samples, reference);

    const auto speech = std::span(samples).subspan(speech_start, speech_end - speech_start);
    const auto clean_speech = std::span(tone).subspan(speech_start, speech_end - speech_start);
    const auto quiet_part = std::span(samples).first(speech_start);
    const auto noisy_quiet_part = std::span(noisy).first(speech_start);

    // the tone's loudness is mostly kept
    CHECK(rms(speech) > rms(clean_speech) * 0.8F);
    // and the noise-only part gets quieter
    CHECK(rms(quiet_part) < rms(noisy_quiet_part) * 0.8F);
}

TEST_CASE("Output stays within [-1, 1]", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();
    // loud noise with a full-scale tone on top, so the rebuilt audio overshoots before clamping
    auto samples = white_noise(kClipSamples, 6, 0.5F);
    const auto tone = sine(kClipSamples, 200.0F, 1.0F);
    for (size_t i = kClipSamples / 2; i < kClipSamples; ++i) {
        samples[i] = std::clamp(samples[i] + tone[i], -1.0F, 1.0F);
    }

    suppressor.process(samples);

    CHECK(std::ranges::all_of(samples, [](float sample) { return sample >= -1.0F && sample <= 1.0F; }));
}

TEST_CASE("The suppressor can be reused across clips of different lengths", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();

    auto long_clip = white_noise(kClipSamples, 7);
    suppressor.process(long_clip, white_noise(kReferenceSamples, 8));

    // a shorter clip after a longer one: buffers from the first call must not leak into the second
    auto short_clip = white_noise(kClipSamples / 4, 9);
    auto fresh_clip = short_clip;
    suppressor.process(short_clip);
    make_suppressor().process(fresh_clip);

    CHECK(short_clip == fresh_clip);
}

TEST_CASE("Recorded fan noise is reduced", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();
    auto fan = load_clip("noise_fan.wav");
    const float input_rms = rms(fan);

    suppressor.process(fan);

    // a steady fan is the noise the suppressor is built for, so expect much more than the white noise cases above
    CHECK(rms(fan) < input_rms * 0.5F);
}

TEST_CASE("Recorded speech mixed with recorded fan noise comes out closer to the clean speech", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();
    const auto speech = load_clip("speech_clean.wav");
    const auto fan = load_clip("noise_fan.wav");

    // the fan is looped to the speech's length and boosted so the noise is loud enough to matter
    constexpr float kNoiseBoost = 4.0F;
    const auto looped_fan = [&](size_t count, size_t offset) {
        std::vector<float> samples(count);
        for (size_t i = 0; i < count; ++i) {
            samples[i] = kNoiseBoost * fan[(i + offset) % fan.size()];
        }
        return samples;
    };
    const auto noise = looped_fan(speech.size(), 0);
    // the reference is a different stretch of the fan, so the suppressor has to measure the noise, not match it
    const auto reference = looped_fan(kReferenceSamples, fan.size() / 2);

    std::vector<float> samples(speech.size());
    std::ranges::transform(speech, noise, samples.begin(), std::plus{});
    suppressor.process(samples, reference);

    std::vector<float> error(samples.size());
    std::ranges::transform(samples, speech, error.begin(), std::minus{});

    // what's left differs from the clean speech by much less than the noise did
    CHECK(rms(error) < rms(noise) * 0.6F);
    // and the speech keeps its loudness
    CHECK(rms(samples) > rms(speech) * 0.9F);
}

TEST_CASE("A real noisy recording keeps its speech while the fan between words is reduced", "[NoiseSuppressor]") {
    auto suppressor = make_suppressor();
    const auto recording = load_clip("speech_noisy.wav");

    // the clip starts with fan only, so its first second is the noise reference
    const auto reference = std::span(recording).first(kSampleRate);
    std::vector<float> samples(recording.begin() + kSampleRate, recording.end());
    const auto before = frame_levels(samples);

    suppressor.process(samples, reference);
    const auto after = frame_levels(samples);

    // the quietest frames are the fan between words, the loudest are speech
    CHECK(percentile(after, 0.1F) < percentile(before, 0.1F) * 0.5F);
    CHECK(percentile(after, 0.9F) > percentile(before, 0.9F) * 0.9F);
}
