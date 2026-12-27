#include "WavLoader.hpp"
#include "audio/AudioMetrics.hpp"
#include "audio/OpusTranscoder.hpp"
#include "effects/Agc.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using CAM::Audio::rms;
using CAM::Effects::Agc;

namespace {
    // the live path hands effects one 20ms frame at a time
    constexpr auto kFrameSize = static_cast<size_t>(CAM::Audio::OpusTranscoder::kFrameSize);

    // each clip has the same command said quietly, then loudly
    constexpr std::array<std::string_view, 4> kQuietLoudClips = {
        "agc_ten_quiet_loud.wav", "effect_reset_quiet_loud.wav", "mixing_helicopter_quiet_loud.wav",
        "pitch_minus_five_quiet_loud.wav"};

    std::vector<float> load_clip(std::string_view name) {
        auto clip = CAM::Tests::load_wav(CAM::Tests::test_data_path(name));
        if (!clip) {
            FAIL(clip.error());
        }
        return std::move(*clip);
    }

    void process_in_frames(Agc& agc, std::span<float> samples) {
        for (size_t start = 0; start < samples.size(); start += kFrameSize) {
            agc.process(samples.subspan(start, std::min(kFrameSize, samples.size() - start)));
        }
    }

    // RMS of every full frame, lined up with the frames process_in_frames hands to the Agc
    std::vector<float> frame_levels(std::span<const float> samples) {
        std::vector<float> levels;
        for (size_t start = 0; start + kFrameSize <= samples.size(); start += kFrameSize) {
            levels.push_back(rms(samples.subspan(start, kFrameSize)));
        }
        return levels;
    }
}

TEST_CASE("Quiet and loud recorded speech end up at the same level", "[Agc]") {
    // the quietest level the gain limit can still bring all the way up to the target
    constexpr float kReachable = Agc::kDefaultTargetRms / Agc::kMaxGain;

    for (const auto name : kQuietLoudClips) {
        CAPTURE(name);
        const auto input = load_clip(name);
        auto output = input;
        Agc agc;
        process_in_frames(agc, output);

        const auto before = frame_levels(input);
        const auto after = frame_levels(output);

        std::vector<float> levels_before;
        std::vector<float> levels_after;
        for (size_t frame = 0; frame < before.size(); ++frame) {
            if (before[frame] >= kReachable) {
                levels_before.push_back(before[frame]);
                levels_after.push_back(after[frame]);
            }
        }
        REQUIRE_FALSE(levels_before.empty());

        // the clip really has quieter and louder speech (at least 6dB apart)
        CHECK(std::ranges::max(levels_before) > std::ranges::min(levels_before) * 2.0F);
        // and afterwards every one of those frames sits on the target
        for (const float level : levels_after) {
            CHECK_THAT(level, WithinRel(Agc::kDefaultTargetRms, 0.01F));
        }
    }
}

TEST_CASE("Quiet recorded speech is boosted by the full gain limit", "[Agc]") {
    constexpr float kReachable = Agc::kDefaultTargetRms / Agc::kMaxGain;

    for (const auto name : kQuietLoudClips) {
        CAPTURE(name);
        const auto input = load_clip(name);
        auto output = input;
        Agc agc;
        process_in_frames(agc, output);

        const auto before = frame_levels(input);
        const auto after = frame_levels(output);

        // frames above silence but too quiet to reach the target get the most gain allowed, and no more
        size_t boosted = 0;
        for (size_t frame = 0; frame < before.size(); ++frame) {
            if (before[frame] >= Agc::kSilenceRms && before[frame] < kReachable) {
                ++boosted;
                CHECK_THAT(after[frame] / before[frame], WithinRel(Agc::kMaxGain, 0.01F));
            }
        }
        CHECK(boosted > 0);
    }
}

TEST_CASE("Loud recorded speech is turned down to the target", "[Agc]") {
    for (const auto name : kQuietLoudClips) {
        CAPTURE(name);
        auto samples = load_clip(name);

        // the recordings are quieter than the target, so they're scaled up here. a 0.9 peak leaves room so nothing clips
        const float peak = std::ranges::max(samples, {}, [](float sample) { return std::abs(sample); });
        const float scale = 0.9F / std::abs(peak);
        std::ranges::transform(samples, samples.begin(), [scale](float sample) { return sample * scale; });

        const auto before = frame_levels(samples);
        Agc agc;
        process_in_frames(agc, samples);
        const auto after = frame_levels(samples);

        size_t turned_down = 0;
        for (size_t frame = 0; frame < before.size(); ++frame) {
            if (before[frame] > Agc::kDefaultTargetRms) {
                ++turned_down;
                CHECK_THAT(after[frame], WithinRel(Agc::kDefaultTargetRms, 0.01F));
            }
        }
        CHECK(turned_down > 0);
    }
}

TEST_CASE("Silence between recorded words is left untouched", "[Agc]") {
    for (const auto name : kQuietLoudClips) {
        CAPTURE(name);
        const auto input = load_clip(name);
        auto output = input;
        Agc agc;
        process_in_frames(agc, output);

        size_t silent = 0;
        size_t changed = 0;
        for (size_t start = 0; start + kFrameSize <= input.size(); start += kFrameSize) {
            const auto frame_in = std::span(input).subspan(start, kFrameSize);
            const auto frame_out = std::span(output).subspan(start, kFrameSize);
            if (rms(frame_in) < Agc::kSilenceRms) {
                ++silent;
                changed += std::ranges::equal(frame_in, frame_out) ? 0 : 1;
            }
        }
        CHECK(silent > 0);
        CHECK(changed == 0);
    }
}
