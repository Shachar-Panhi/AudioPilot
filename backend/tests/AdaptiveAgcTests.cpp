#include "WavLoader.hpp"
#include "audio/AudioMetrics.hpp"
#include "audio/OpusTranscoder.hpp"
#include "audio/VoiceActivityDetector.hpp"
#include "effects/AdaptiveAgc.hpp"
#include "effects/Agc.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using CAM::Audio::VoiceActivityDetector;
using CAM::Audio::peak;
using CAM::Audio::rms;
using CAM::Audio::to_db;
using CAM::Effects::AdaptiveAgc;
using CAM::Effects::Agc;

namespace {
    // the live path hands effects one 20ms frame at a time
    constexpr size_t kFrameSize = VoiceActivityDetector::kFrameSize;
    constexpr auto kFrameMs = static_cast<float>(CAM::Audio::OpusTranscoder::kFrameDurationMs);

    // each clip has the same command said quietly, then loudly, with the longest pause of the clip between them
    constexpr std::array<std::string_view, 4> kQuietLoudClips = {
        "agc_ten_quiet_loud.wav", "effect_reset_quiet_loud.wav", "mixing_helicopter_quiet_loud.wav",
        "pitch_minus_five_quiet_loud.wav"};

    // trimmed to whole frames, the way the live path delivers audio
    std::vector<float> load_clip(std::string_view name) {
        auto clip = CAM::Tests::load_wav(CAM::Tests::test_data_path(name));
        if (!clip) {
            FAIL(clip.error());
        }
        clip->resize(clip->size() - (clip->size() % kFrameSize));
        return std::move(*clip);
    }

    std::unique_ptr<AdaptiveAgc> make_agc(const AdaptiveAgc::Settings& settings = {}) {
        auto agc = AdaptiveAgc::create(settings);
        REQUIRE(agc);
        return std::move(*agc);
    }

    void process_in_frames(AdaptiveAgc& agc, std::span<float> samples, size_t frame_size = kFrameSize) {
        for (size_t start = 0; start < samples.size(); start += frame_size) {
            agc.process(samples.subspan(start, std::min(frame_size, samples.size() - start)));
        }
    }

    std::vector<float> scaled(std::span<const float> samples, float factor) {
        std::vector<float> result(samples.begin(), samples.end());
        std::ranges::transform(result, result.begin(), [factor](float sample) { return sample * factor; });
        return result;
    }

    std::span<const float> frame_at(std::span<const float> samples, size_t index) {
        return samples.subspan(index * kFrameSize, kFrameSize);
    }

    // the frame with the highest peak
    size_t loudest_frame(std::span<const float> samples) {
        size_t loudest = 0;
        for (size_t index = 0; index < samples.size() / kFrameSize; ++index) {
            if (peak(frame_at(samples, index)) > peak(frame_at(samples, loudest))) {
                loudest = index;
            }
        }
        return loudest;
    }

    // the audio from its loudest frame on, so the AGC meets the loudest part first, with no quieter lead-in to adapt on
    std::vector<float> from_loudest_frame(std::span<const float> samples) {
        return {samples.begin() + static_cast<std::ptrdiff_t>(loudest_frame(samples) * kFrameSize), samples.end()};
    }

    // the frames the AGC adapts on: speech to the VAD, and not silence. the VAD is deterministic, so a second one fed
    // the same audio makes the same calls as the AGC's own
    std::vector<bool> speech_frames(std::span<const float> samples) {
        auto vad = VoiceActivityDetector::create();
        REQUIRE(vad);
        std::vector<bool> speech;
        for (size_t index = 0; index < samples.size() / kFrameSize; ++index) {
            const auto frame = frame_at(samples, index).first<kFrameSize>();
            speech.push_back(vad->is_speech(frame) && rms(frame) >= Agc::kSilenceRms);
        }
        return speech;
    }

    // the frame right after the first `count` speech frames
    size_t after_speech_frames(const std::vector<bool>& speech, size_t count) {
        size_t index = 0;
        for (size_t seen = 0; seen < count; ++index) {
            REQUIRE(index < speech.size());
            seen += speech[index] ? 1 : 0;
        }
        return index;
    }

    // how loud the speech frames in [first, last) are together, in dBFS. louder frames count for more, as they do to
    // a listener, so this is the RMS of all their samples rather than an average of each frame's dB
    float speech_level_db(std::span<const float> samples, const std::vector<bool>& speech, size_t first, size_t last) {
        double mean_square_sum = 0.0;
        size_t count = 0;
        for (size_t index = first; index < last; ++index) {
            if (speech[index]) {
                const double level = rms(frame_at(samples, index));
                mean_square_sum += level * level;
                ++count;
            }
        }
        REQUIRE(count > 0);
        return to_db(static_cast<float>(std::sqrt(mean_square_sum / static_cast<double>(count))));
    }

    // the longest stretch without speech that has speech on both sides, as [first frame, first frame after it)
    std::pair<size_t, size_t> longest_pause(const std::vector<bool>& speech) {
        const auto first_speech = static_cast<size_t>(std::distance(speech.begin(), std::ranges::find(speech, true)));
        std::pair<size_t, size_t> longest;
        for (size_t index = first_speech; index < speech.size();) {
            const size_t pause_start = index;
            while (index < speech.size() && !speech[index]) {
                ++index;
            }
            if (index < speech.size() && index - pause_start > longest.second - longest.first) {
                longest = {pause_start, index};
            }
            while (index < speech.size() && speech[index]) {
                ++index;
            }
        }
        REQUIRE(longest.second > longest.first);
        return longest;
    }

    // the largest change in gain between neighbouring samples, in dB. near-silent samples are skipped, since their
    // ratio is mostly rounding
    float max_gain_step_db(std::span<const float> input, std::span<const float> output) {
        constexpr float kLoudEnough = 1e-3F;
        float largest = 0.0F;
        for (size_t i = 1; i < input.size(); ++i) {
            if (std::abs(input[i]) >= kLoudEnough && std::abs(input[i - 1]) >= kLoudEnough) {
                const float step = to_db(output[i] / input[i]) - to_db(output[i - 1] / input[i - 1]);
                largest = std::max(largest, std::abs(step));
            }
        }
        return largest;
    }

    // feeds a steady probe signal and returns the gain each frame ended on. with the AGC off the gain heads for unity
    // whatever comes in, so this traces its glide
    std::vector<float> gain_path(AdaptiveAgc& agc, size_t frames) {
        constexpr float kProbe = 0.01F;
        std::vector<float> path;
        std::vector<float> probe(kFrameSize);
        for (size_t frame = 0; frame < frames; ++frame) {
            std::ranges::fill(probe, kProbe);
            agc.process(probe);
            path.push_back(probe.back() / kProbe);
        }
        return path;
    }

    // how long a path took to close all but 1/e (~37%) of its gap to unity from start_gain. measured on 1/gain^2, the
    // smoothed power the time constants apply to
    float measured_time_constant_ms(const std::vector<float>& path, float start_gain) {
        const auto power_gap = [](float gain) { return std::abs((1.0F / (gain * gain)) - 1.0F); };
        const auto reached = std::ranges::find_if(
            path, [&](float gain) { return power_gap(gain) <= power_gap(start_gain) / std::numbers::e_v<float>; });
        return static_cast<float>(std::distance(path.begin(), reached) + 1) * kFrameMs;
    }

    // long enough to settle on exactly unity from anywhere within Agc's gain limits
    size_t frames_to_settle(float time_constant_ms) {
        return static_cast<size_t>(std::ceil(20.0F * time_constant_ms / kFrameMs));
    }

    // quiet recorded speech leaves the gain boosted. returns that gain
    float boost(AdaptiveAgc& agc) {
        auto quiet = load_clip("speech_clean.wav");
        process_in_frames(agc, quiet);
        const float gain = gain_path(agc, 1).back();
        REQUIRE(gain > 2.0F);
        return gain;
    }

    // loud recorded speech aimed at the quietest target, up to its loudest frame, leaves the gain cut. returns that gain
    float cut(AdaptiveAgc& agc) {
        const auto speech = load_clip("speech_clean.wav");
        auto loud = scaled(speech, 0.8F / peak(speech));
        agc.set_target_rms(AdaptiveAgc::kMinTargetRms);
        process_in_frames(agc, std::span(loud).first((loudest_frame(loud) + 1) * kFrameSize));
        const float gain = gain_path(agc, 1).back();
        REQUIRE(gain < 0.5F);
        return gain;
    }
}

TEST_CASE("The AGC can be created with the default or custom settings", "[AdaptiveAgc]") {
    CHECK(AdaptiveAgc::create().has_value());
    CHECK(AdaptiveAgc::create({.attack_ms_ = 10.0F, .release_ms_ = 2000.0F}).has_value());
    CHECK(AdaptiveAgc::create({.attack_ms_ = 0.0F, .release_ms_ = 0.0F}).has_value());
}

TEST_CASE("With zero attack and release times, every speech frame ends on Agc's gain for it", "[AdaptiveAgc]") {
    const auto input = load_clip("speech_clean.wav");
    const auto speech = speech_frames(input);
    auto output = input;
    auto agc = make_agc({.attack_ms_ = 0.0F, .release_ms_ = 0.0F});
    process_in_frames(*agc, output);

    size_t checked = 0;
    int speech_in_a_row = 0;
    for (size_t index = 0; index < speech.size(); ++index) {
        speech_in_a_row = speech[index] ? speech_in_a_row + 1 : 0;
        const auto frame_in = frame_at(input, index);
        const float agc_gain = std::clamp(Agc::kDefaultTargetRms / rms(frame_in), Agc::kMinGain, Agc::kMaxGain);
        // only speech that has lasted kMinSpeechFrames adapts. also skip frames whose last sample is too small to read
        // a gain off, or that the peak limit holds back
        if (speech_in_a_row < AdaptiveAgc::kMinSpeechFrames || std::abs(frame_in.back()) < 1e-3F ||
            peak(frame_in) * agc_gain > AdaptiveAgc::kMaxPeak) {
            continue;
        }
        CAPTURE(index);
        CHECK_THAT(frame_at(output, index).back() / frame_in.back(), WithinRel(agc_gain, 1e-4F));
        ++checked;
    }
    CHECK(checked > 100);
}

TEST_CASE("Invalid settings are rejected", "[AdaptiveAgc]") {
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInfinity = std::numeric_limits<float>::infinity();

    CHECK_FALSE(AdaptiveAgc::create({.attack_ms_ = -1.0F}));
    CHECK_FALSE(AdaptiveAgc::create({.release_ms_ = -1.0F}));
    CHECK_FALSE(AdaptiveAgc::create({.attack_ms_ = kNan}));
    CHECK_FALSE(AdaptiveAgc::create({.release_ms_ = kInfinity}));
    CHECK_FALSE(AdaptiveAgc::create({.target_rms_ = kNan}));
}

TEST_CASE("Targets are kept within the supported range", "[AdaptiveAgc]") {
    CHECK(make_agc()->target_rms() == Agc::kDefaultTargetRms);
    CHECK(make_agc({.target_rms_ = 1.0F})->target_rms() == AdaptiveAgc::kMaxTargetRms);
    CHECK(make_agc({.target_rms_ = 0.0F})->target_rms() == AdaptiveAgc::kMinTargetRms);

    auto agc = make_agc();
    agc->set_target_rms(AdaptiveAgc::kMaxTargetRms * 2.0F);
    CHECK(agc->target_rms() == AdaptiveAgc::kMaxTargetRms);
    agc->set_target_rms(-1.0F);
    CHECK(agc->target_rms() == AdaptiveAgc::kMinTargetRms);

    SECTION("NaN leaves the target as it was") {
        agc->set_target_rms(std::numeric_limits<float>::quiet_NaN());
        CHECK(agc->target_rms() == AdaptiveAgc::kMinTargetRms);
    }
}

TEST_CASE("Voice command levels set how much of the correction is applied", "[AdaptiveAgc]") {
    auto agc = make_agc();
    CHECK(agc->strength() == 1.0F);

    SECTION("level 0 turns the AGC off, the middle level applies half and the top level all of it") {
        agc->set_level(0);
        CHECK(agc->strength() == 0.0F);
        agc->set_level(AdaptiveAgc::kMaxLevel / 2);
        CHECK_THAT(agc->strength(), WithinAbs(0.5F, 1e-6F));
        agc->set_level(AdaptiveAgc::kMaxLevel);
        CHECK(agc->strength() == 1.0F);
    }

    SECTION("every level adds the same share") {
        for (int level = 0; level <= AdaptiveAgc::kMaxLevel; ++level) {
            CAPTURE(level);
            agc->set_level(level);
            CHECK_THAT(agc->strength(),
                       WithinAbs(static_cast<float>(level) / static_cast<float>(AdaptiveAgc::kMaxLevel), 1e-6F));
        }
    }

    SECTION("levels outside the scale are clamped to it") {
        agc->set_level(AdaptiveAgc::kMaxLevel + 1);
        CHECK(agc->strength() == 1.0F);
        agc->set_level(-1);
        CHECK(agc->strength() == 0.0F);
    }

    SECTION("the level and the target are set independently") {
        const float target = agc->target_rms();
        agc->set_level(AdaptiveAgc::kMaxLevel / 4);
        CHECK(agc->target_rms() == target);
        agc->set_target_rms(AdaptiveAgc::kMaxTargetRms);
        CHECK_THAT(agc->strength(), WithinAbs(0.25F, 1e-6F));
    }
}

TEST_CASE("Background noise on its own is left untouched", "[AdaptiveAgc]") {
    const auto input = load_clip("noise_fan.wav");

    // the fan is mostly above Agc's silence level, so an AGC going by level alone would boost it
    size_t above_silence = 0;
    for (size_t index = 0; index < input.size() / kFrameSize; ++index) {
        above_silence += rms(frame_at(input, index)) >= Agc::kSilenceRms ? 1 : 0;
    }
    REQUIRE(above_silence > input.size() / kFrameSize / 2);

    auto output = input;
    auto agc = make_agc();
    process_in_frames(*agc, output);

    // no speech was heard, so the gain never left unity
    CHECK(output == input);
}

TEST_CASE("The gain is held through the pauses in noisy recorded speech", "[AdaptiveAgc]") {
    const auto input = load_clip("speech_noisy.wav");
    const auto speech = speech_frames(input);
    auto output = input;
    auto agc = make_agc();
    process_in_frames(*agc, output);

    // between two frames without speech the gain doesn't move, so the fan between words isn't pumped up
    size_t held = 0;
    for (size_t index = 1; index < speech.size(); ++index) {
        if (!speech[index] && !speech[index - 1]) {
            CAPTURE(index);
            const float gain = rms(frame_at(output, index)) / rms(frame_at(input, index));
            const float previous_gain = rms(frame_at(output, index - 1)) / rms(frame_at(input, index - 1));
            CHECK_THAT(gain, WithinRel(previous_gain, 1e-4F));
            ++held;
        }
    }
    CHECK(held > 0);

    // and the gain did rise for the speech, so it's a raised gain being held
    const auto first_speech = static_cast<size_t>(std::distance(speech.begin(), std::ranges::find(speech, true)));
    CHECK(speech_level_db(output, speech, first_speech, speech.size()) >
          speech_level_db(input, speech, first_speech, speech.size()) + 6.0F);
}

TEST_CASE("A click in a pause doesn't turn down the speech after it", "[AdaptiveAgc]") {
    const auto input = load_clip("speech_noisy.wav");
    const auto [pause_start, pause_end] = longest_pause(speech_frames(input));

    // a 5ms burst of loud noise in the middle of the longest pause, like a key click or a tap on the mic
    auto clicked = input;
    const size_t click_frame = (pause_start + pause_end) / 2;
    constexpr size_t kClickSamples = CAM::Audio::OpusTranscoder::kSampleRate / 200;
    std::mt19937 generator(1);
    std::uniform_real_distribution<float> noise(-0.6F, 0.6F);
    for (size_t i = 0; i < kClickSamples; ++i) {
        clicked[(click_frame * kFrameSize) + i] += noise(generator);
    }

    auto clean_output = input;
    process_in_frames(*make_agc(), clean_output);
    auto clicked_output = clicked;
    process_in_frames(*make_agc(), clicked_output);

    // the VAD takes the click for speech, and the gain held from the speech before would boost it past kMaxPeak
    REQUIRE(speech_frames(clicked)[click_frame]);
    const float held_gain = rms(frame_at(clean_output, click_frame)) / rms(frame_at(input, click_frame));
    REQUIRE(peak(frame_at(clicked, click_frame)) * held_gain > AdaptiveAgc::kMaxPeak);
    CHECK(peak(frame_at(clicked_output, click_frame)) <= AdaptiveAgc::kMaxPeak * (1.0F + 1e-5F));

    // yet the speech after the pause comes out the same as without the click
    const size_t second_later = std::min(pause_end + static_cast<size_t>(1000.0F / kFrameMs), input.size() / kFrameSize);
    for (size_t index = pause_end; index < second_later; ++index) {
        CAPTURE(index);
        const float difference_db = to_db(rms(frame_at(clicked_output, index)) / rms(frame_at(clean_output, index)));
        CHECK(std::abs(difference_db) < 0.25F);
    }
}

TEST_CASE("Quiet and loud recorded speech end up closer to each other and to the target", "[AdaptiveAgc]") {
    const float target_db = to_db(Agc::kDefaultTargetRms);

    for (const auto name : kQuietLoudClips) {
        CAPTURE(name);
        const auto input = load_clip(name);
        const auto speech = speech_frames(input);
        const size_t split = longest_pause(speech).second; // where the loud command starts

        // a new AGC starts at unity and takes about a second of speech to settle, so it hears the clip once first,
        // like it would have heard the talker earlier in the call
        auto agc = make_agc();
        auto warm_up = input;
        process_in_frames(*agc, warm_up);
        auto output = input;
        process_in_frames(*agc, output);

        const float quiet_before = speech_level_db(input, speech, 0, split);
        const float loud_before = speech_level_db(input, speech, split, speech.size());
        const float quiet_after = speech_level_db(output, speech, 0, split);
        const float loud_after = speech_level_db(output, speech, split, speech.size());
        CAPTURE(quiet_before, loud_before, quiet_after, loud_after);

        // the clip really has a quieter and a louder command, both well below the target
        REQUIRE(loud_before - quiet_before > 3.0F);
        REQUIRE(target_db - loud_before > 10.0F);

        // the gap between them is at least halved
        CHECK(std::abs(loud_after - quiet_after) < (loud_before - quiet_before) / 2.0F);
        // and both come out near the target. the gain follows the louder syllables, so speech sits a little below it
        CHECK_THAT(quiet_after, WithinAbs(target_db, 6.0F));
        CHECK_THAT(loud_after, WithinAbs(target_db, 6.0F));
    }
}

TEST_CASE("With zero attack and release times, every speech frame ends on the level's share of Agc's gain", "[AdaptiveAgc]") {
    const int level = GENERATE(AdaptiveAgc::kMaxLevel / 10, AdaptiveAgc::kMaxLevel / 2);
    CAPTURE(level);
    const auto input = load_clip("speech_clean.wav");
    const auto speech = speech_frames(input);
    auto output = input;
    auto agc = make_agc({.attack_ms_ = 0.0F, .release_ms_ = 0.0F});
    agc->set_level(level);
    process_in_frames(*agc, output);

    const float share = static_cast<float>(level) / static_cast<float>(AdaptiveAgc::kMaxLevel);
    size_t checked = 0;
    int speech_in_a_row = 0;
    for (size_t index = 0; index < speech.size(); ++index) {
        speech_in_a_row = speech[index] ? speech_in_a_row + 1 : 0;
        const auto frame_in = frame_at(input, index);
        // the share in dB of the gain that would reach the target, then Agc's limits
        const float gain = std::clamp(std::pow(Agc::kDefaultTargetRms / rms(frame_in), share), Agc::kMinGain,
                                      Agc::kMaxGain);
        // skipped like in the full-strength test above
        if (speech_in_a_row < AdaptiveAgc::kMinSpeechFrames || std::abs(frame_in.back()) < 1e-3F ||
            peak(frame_in) * gain > AdaptiveAgc::kMaxPeak) {
            continue;
        }
        CAPTURE(index);
        CHECK_THAT(frame_at(output, index).back() / frame_in.back(), WithinRel(gain, 1e-4F));
        ++checked;
    }
    CHECK(checked > 100);
}

TEST_CASE("A higher level moves quiet and loud speech further toward the target", "[AdaptiveAgc]") {
    const auto clip = load_clip("speech_clean.wav");
    constexpr std::array<int, 3> kLevels = {AdaptiveAgc::kMaxLevel / 10, AdaptiveAgc::kMaxLevel / 2,
                                            AdaptiveAgc::kMaxLevel};

    // the speech level once the AGC has settled on a first pass of the same clip
    const auto settled_db = [](std::span<const float> input, const std::vector<bool>& speech, int level,
                               float target_rms) {
        auto agc = make_agc({.target_rms_ = target_rms});
        agc->set_level(level);
        auto warm_up = std::vector<float>(input.begin(), input.end());
        process_in_frames(*agc, warm_up);
        auto output = std::vector<float>(input.begin(), input.end());
        process_in_frames(*agc, output);
        return speech_level_db(output, speech, 0, speech.size());
    };

    SECTION("quiet speech is raised more at each level, never past the target") {
        const float target_db = to_db(Agc::kDefaultTargetRms);
        const auto input = scaled(clip, 0.05F / peak(clip));
        const auto speech = speech_frames(input);
        float previous_db = speech_level_db(input, speech, 0, speech.size());
        REQUIRE(previous_db < target_db - 10.0F);
        for (const int level : kLevels) {
            CAPTURE(level);
            const float level_db = settled_db(input, speech, level, Agc::kDefaultTargetRms);
            CHECK(level_db > previous_db + 0.5F);
            CHECK(level_db < target_db + 1.0F);
            previous_db = level_db;
        }
    }

    SECTION("loud speech is lowered more at each level, ending near the target") {
        // the quietest target: even at kMaxPeak, the clip's speech is only a few dB above the default one
        const float target_db = to_db(AdaptiveAgc::kMinTargetRms);
        const auto input = scaled(clip, AdaptiveAgc::kMaxPeak / peak(clip));
        const auto speech = speech_frames(input);
        float previous_db = speech_level_db(input, speech, 0, speech.size());
        REQUIRE(previous_db > target_db + 5.0F);
        for (const int level : kLevels) {
            CAPTURE(level);
            const float level_db = settled_db(input, speech, level, AdaptiveAgc::kMinTargetRms);
            CHECK(level_db < previous_db - 0.5F);
            // the gain follows the louder syllables, so speech sits a little below the target, as in the test above
            CHECK(level_db > target_db - 6.0F);
            previous_db = level_db;
        }
    }
}

TEST_CASE("The gain never jumps, between frames or inside them", "[AdaptiveAgc]") {
    for (const std::string_view name : {"agc_ten_quiet_loud.wav", "speech_noisy.wav"}) {
        CAPTURE(name);
        const auto input = load_clip(name);

        auto output = input;
        auto agc = make_agc();
        process_in_frames(*agc, output);

        // Agc picks a new gain at every frame boundary, so the measurement does catch jumps
        auto jumpy = input;
        Agc baseline;
        for (size_t start = 0; start < jumpy.size(); start += kFrameSize) {
            baseline.process(std::span(jumpy).subspan(start, kFrameSize));
        }
        REQUIRE(max_gain_step_db(input, jumpy) > 1.0F);

        // a fraction of a dB between neighbouring samples is far too small to hear
        CHECK(max_gain_step_db(input, output) < 0.1F);
    }
}

TEST_CASE("Speech that suddenly gets louder is turned down within a few attack times", "[AdaptiveAgc]") {
    const auto quiet = load_clip("speech_clean.wav");
    // 8dB louder: little enough that the boost the quiet speech settles on keeps it under kMaxPeak, so the attack
    // alone has to turn it down
    const auto loud = scaled(quiet, 2.5F);
    const auto speech = speech_frames(loud);

    // one AGC settled on the quiet speech, and one already settled on the loud speech to compare against
    auto switched = make_agc();
    auto settled = make_agc();
    for (int pass = 0; pass < 2; ++pass) {
        auto quiet_pass = quiet;
        process_in_frames(*switched, quiet_pass);
        auto loud_pass = loud;
        process_in_frames(*settled, loud_pass);
    }
    auto switched_output = loud;
    process_in_frames(*switched, switched_output);
    auto settled_output = loud;
    process_in_frames(*settled, settled_output);
    REQUIRE(peak(switched_output) < AdaptiveAgc::kMaxPeak);

    // both got the same audio, so the ratio of their outputs is how much more gain the switched one still has
    const auto excess_db = [&](size_t index) {
        return to_db(rms(frame_at(switched_output, index)) / rms(frame_at(settled_output, index)));
    };
    REQUIRE(excess_db(0) > 2.0F);

    // five attack times of speech in, it's as good as settled for the next second of speech. (much later the two
    // drift slightly apart: their VADs were warmed up on different audio, so they don't call every frame the same)
    const auto attack_frames = static_cast<size_t>(std::ceil(5.0F * AdaptiveAgc::kDefaultAttackMs / kFrameMs));
    const auto second_frames = static_cast<size_t>(1000.0F / kFrameMs);
    const size_t second_later = after_speech_frames(speech, attack_frames + second_frames);
    for (size_t index = after_speech_frames(speech, attack_frames); index < second_later; ++index) {
        CAPTURE(index);
        CHECK(std::abs(excess_db(index)) < 0.25F);
    }
}

TEST_CASE("A loud word right after the largest boost isn't clipped", "[AdaptiveAgc]") {
    const auto clip = load_clip("speech_clean.wav");

    // very quiet speech takes the gain up to Agc's limit
    auto agc = make_agc();
    const auto quiet = scaled(clip, 0.1F);
    auto quiet_output = quiet;
    process_in_frames(*agc, quiet_output);
    const size_t last = (quiet.size() / kFrameSize) - 1;
    REQUIRE_THAT(rms(frame_at(quiet_output, last)) / rms(frame_at(quiet, last)), WithinRel(Agc::kMaxGain, 1e-3F));

    // then the same speech loud enough that this boost would clip it many times over, from its loudest frame on
    const auto loud = from_loudest_frame(scaled(clip, 0.8F / peak(clip)));
    auto output = loud;
    process_in_frames(*agc, output);

    CHECK(peak(output) <= AdaptiveAgc::kMaxPeak * (1.0F + 1e-5F));
}

TEST_CASE("Turning the AGC off glides the gain to unity at the attack or release speed", "[AdaptiveAgc]") {
    auto agc = make_agc();

    SECTION("falling from a boost takes the attack time") {
        const float start_gain = boost(*agc);
        agc->set_level(0);
        const auto path = gain_path(*agc, frames_to_settle(AdaptiveAgc::kDefaultAttackMs));
        CHECK_THAT(measured_time_constant_ms(path, start_gain), WithinAbs(AdaptiveAgc::kDefaultAttackMs, kFrameMs));
        CHECK(std::ranges::is_sorted(path, std::ranges::greater{}));
        CHECK(path.back() == 1.0F);
    }

    SECTION("rising from a cut takes the release time") {
        const float start_gain = cut(*agc);
        agc->set_level(0);
        const auto path = gain_path(*agc, frames_to_settle(AdaptiveAgc::kDefaultReleaseMs));
        CHECK_THAT(measured_time_constant_ms(path, start_gain), WithinAbs(AdaptiveAgc::kDefaultReleaseMs, kFrameMs));
        CHECK(std::ranges::is_sorted(path));
        CHECK(path.back() == 1.0F);
    }
}

TEST_CASE("Attack and release times can be changed while the AGC runs", "[AdaptiveAgc]") {
    // not whole numbers of frames, so the 1/e crossing doesn't sit right on a frame boundary
    constexpr float kAttackMs = 3.0F * AdaptiveAgc::kDefaultAttackMs;
    constexpr float kReleaseMs = 3.0F * AdaptiveAgc::kDefaultReleaseMs;
    constexpr std::array<float, 3> kInvalidTimes = {
        -1.0F, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
    auto agc = make_agc();

    SECTION("a new attack time") {
        const float start_gain = boost(*agc);
        agc->set_attack_ms(kAttackMs);
        agc->set_level(0);
        const auto path = gain_path(*agc, frames_to_settle(kAttackMs));
        CHECK_THAT(measured_time_constant_ms(path, start_gain), WithinAbs(kAttackMs, kFrameMs));
    }

    SECTION("a new release time") {
        const float start_gain = cut(*agc);
        agc->set_release_ms(kReleaseMs);
        agc->set_level(0);
        const auto path = gain_path(*agc, frames_to_settle(kReleaseMs));
        CHECK_THAT(measured_time_constant_ms(path, start_gain), WithinAbs(kReleaseMs, kFrameMs));
    }

    SECTION("invalid attack times are ignored") {
        const float start_gain = boost(*agc);
        for (const float time : kInvalidTimes) {
            agc->set_attack_ms(time);
        }
        agc->set_level(0);
        const auto path = gain_path(*agc, frames_to_settle(AdaptiveAgc::kDefaultAttackMs));
        CHECK_THAT(measured_time_constant_ms(path, start_gain), WithinAbs(AdaptiveAgc::kDefaultAttackMs, kFrameMs));
    }

    SECTION("invalid release times are ignored") {
        const float start_gain = cut(*agc);
        for (const float time : kInvalidTimes) {
            agc->set_release_ms(time);
        }
        agc->set_level(0);
        const auto path = gain_path(*agc, frames_to_settle(AdaptiveAgc::kDefaultReleaseMs));
        CHECK_THAT(measured_time_constant_ms(path, start_gain), WithinAbs(AdaptiveAgc::kDefaultReleaseMs, kFrameMs));
    }
}

TEST_CASE("Once off and settled, audio passes through untouched", "[AdaptiveAgc]") {
    auto agc = make_agc();
    auto warm_up = load_clip("agc_ten_quiet_loud.wav");
    process_in_frames(*agc, warm_up);

    agc->set_level(0);
    auto settling = load_clip("speech_clean.wav");
    process_in_frames(*agc, settling);

    const auto input = load_clip("agc_ten_quiet_loud.wav");
    auto output = input;
    process_in_frames(*agc, output);
    CHECK(output == input);
}

TEST_CASE("Very quiet speech is boosted by no more than Agc's gain limit", "[AdaptiveAgc]") {
    const auto clip = load_clip("speech_clean.wav");
    const auto input = scaled(clip, 0.1F);
    auto output = input;
    auto agc = make_agc();
    agc->set_level(AdaptiveAgc::kMaxLevel);
    process_in_frames(*agc, output);

    // the speech needs more than the limit to reach the loudest target, and gets exactly the limit
    const auto speech = speech_frames(input);
    REQUIRE(to_db(AdaptiveAgc::kMaxTargetRms) - speech_level_db(input, speech, 0, speech.size()) >
            to_db(Agc::kMaxGain));
    float largest_gain = 0.0F;
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] != 0.0F) {
            largest_gain = std::max(largest_gain, output[i] / input[i]);
        }
    }
    CHECK_THAT(largest_gain, WithinRel(Agc::kMaxGain, 1e-4F));
}

TEST_CASE("After a reset the AGC behaves like a new one with the same target", "[AdaptiveAgc]") {
    constexpr int kLevel = AdaptiveAgc::kMaxLevel * 3 / 4;
    // reset in the middle of a word and carry on in the middle of another, so every bit of state would show
    auto earlier = load_clip("speech_noisy.wav");
    const auto earlier_up_to_loudest = std::span(earlier).first((loudest_frame(earlier) + 1) * kFrameSize);
    const auto input = from_loudest_frame(load_clip("pitch_minus_five_quiet_loud.wav"));

    const auto owner = make_agc();
    AdaptiveAgc& agc = *owner;
    agc.set_level(kLevel);
    process_in_frames(agc, earlier_up_to_loudest);
    agc.reset();
    auto after_reset = input;
    process_in_frames(agc, after_reset);

    auto fresh = make_agc();
    fresh->set_level(kLevel);
    auto from_fresh = input;
    process_in_frames(*fresh, from_fresh);

    CHECK(after_reset == from_fresh);
}

TEST_CASE("Frames the VAD can't check don't adapt the gain", "[AdaptiveAgc]") {
    const auto input = load_clip("agc_ten_quiet_loud.wav");
    auto output = input;
    auto agc = make_agc();

    SECTION("frames one sample short") {
        process_in_frames(*agc, output, kFrameSize - 1);
        CHECK(output == input);
    }

    SECTION("empty frames leave nothing behind") {
        agc->process({});
        process_in_frames(*agc, output);

        auto from_fresh = input;
        process_in_frames(*make_agc(), from_fresh);
        CHECK(output == from_fresh);
    }
}

TEST_CASE("The controls can be used from another thread while audio is processed", "[AdaptiveAgc]") {
    // run under the TSan preset to check for data races. here it checks the audio stays valid throughout
    const auto input = load_clip("mixing_helicopter_quiet_loud.wav");
    const auto owner = make_agc();
    AdaptiveAgc& agc = *owner;

    std::vector<float> output;
    {
        // stopped and joined when it goes out of scope
        const std::jthread controller([&agc](const std::stop_token& stop) {
            for (int level = 0; !stop.stop_requested(); level = (level + 7) % (AdaptiveAgc::kMaxLevel + 1)) {
                agc.set_level(level);
                agc.set_attack_ms(static_cast<float>(level));
                agc.set_release_ms(static_cast<float>(level * 10));
                if (level % 3 == 0) {
                    agc.reset();
                }
            }
        });

        constexpr int kPasses = 4;
        for (int pass = 0; pass < kPasses; ++pass) {
            output = input;
            process_in_frames(agc, output);
        }
    }

    // the input never comes near kMaxPeak, so any target and any reset keep every sample finite and below it
    CHECK(std::ranges::all_of(output, [](float sample) {
        return std::isfinite(sample) && std::abs(sample) <= AdaptiveAgc::kMaxPeak * (1.0F + 1e-5F);
    }));
}
