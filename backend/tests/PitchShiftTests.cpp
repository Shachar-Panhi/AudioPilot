#include "WavLoader.hpp"
#include "audio/AudioMetrics.hpp"
#include "audio/OpusTranscoder.hpp"
#include "effects/PitchShift.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using CAM::Audio::rms;
using CAM::Effects::PitchShift;

namespace {
    constexpr auto kFrameSize = static_cast<size_t>(CAM::Audio::OpusTranscoder::kFrameSize);
    constexpr auto kSampleRate = static_cast<float>(CAM::Audio::OpusTranscoder::kSampleRate);

    // a typical speaking pitch, low enough that its harmonics are close together, which is the harder case
    constexpr float kVoiceHz = 120.0F;

    // how close the measured pitch must be to the shift asked for. half a semitone is half the smallest step a command
    // can ask for, so a smaller error can't be mistaken for a different shift
    constexpr float kSemitoneTolerance = 0.5F;

    // how far the formants may move. a chipmunk voice moves them as far as the pitch, up to kMaxSemitones, while
    // women's formants sit only ~3 semitones above men's, so this is about half the gap between two speakers
    constexpr float kFormantTolerance = 1.5F;

    size_t to_samples(float seconds) {
        return static_cast<size_t>(seconds * kSampleRate);
    }

    std::unique_ptr<PitchShift> make_shift(int semitones = 0) {
        auto shift = PitchShift::create({.semitones_ = semitones});
        REQUIRE(shift);
        return std::move(*shift);
    }

    void process_in_frames(PitchShift& shift, std::span<float> samples, size_t frame_size = kFrameSize) {
        for (size_t start = 0; start < samples.size(); start += frame_size) {
            shift.process(samples.subspan(start, std::min(frame_size, samples.size() - start)));
        }
    }

    // processed, then moved back by the shift's latency so it lines up with the input. the end is padded with silence
    std::vector<float> shifted(std::span<const float> input, int semitones) {
        const auto shift = make_shift(semitones);
        std::vector<float> output(input.begin(), input.end());
        output.resize(input.size() + static_cast<size_t>(shift->latency_samples()), 0.0F);
        process_in_frames(*shift, output);
        output.erase(output.begin(), output.begin() + shift->latency_samples());
        return output;
    }

    // a steady tone with the harmonics of a voice, each one quieter than the last
    std::vector<float> harmonic_tone(float pitch_hz, size_t length) {
        std::vector<float> tone(length, 0.0F);
        for (int harmonic = 1; static_cast<float>(harmonic) * pitch_hz < kSampleRate / 2.0F; ++harmonic) {
            const float step = 2.0F * std::numbers::pi_v<float> * pitch_hz * static_cast<float>(harmonic) / kSampleRate;
            for (size_t i = 0; i < length; ++i) {
                tone[i] += 0.2F / static_cast<float>(harmonic) * std::sin(step * static_cast<float>(i));
            }
        }
        return tone;
    }

    // a vowel made the way a voice makes one: pulses at the pitch, shaped by resonances at the formants. the
    // formants are those of "ah"
    std::vector<float> vowel(float pitch_hz, size_t length) {
        constexpr std::array kFormantsHz = {700.0F, 1200.0F, 2600.0F};
        constexpr float kBandwidthHz = 100.0F;

        std::vector<float> voice(length, 0.0F);
        const auto period = static_cast<size_t>(kSampleRate / pitch_hz);
        for (size_t i = 0; i < length; i += period) {
            voice[i] = 1.0F;
        }
        for (const float formant : kFormantsHz) {
            const float radius = std::exp(-std::numbers::pi_v<float> * kBandwidthHz / kSampleRate);
            const float angle = 2.0F * std::numbers::pi_v<float> * formant / kSampleRate;
            float previous = 0.0F;
            float before_previous = 0.0F;
            for (float& sample : voice) {
                sample += (2.0F * radius * std::cos(angle) * previous) - (radius * radius * before_previous);
                before_previous = previous;
                previous = sample;
            }
        }
        const float loudest = CAM::Audio::peak(voice);
        std::ranges::transform(voice, voice.begin(), [loudest](float sample) { return 0.5F * sample / loudest; });
        return voice;
    }

    // the pitch every 10ms with YIN, 0 where there's no clear pitch or the audio is quieter than gate_rms
    std::vector<float> pitch_track(std::span<const float> samples, float gate_rms = 0.0F) {
        constexpr size_t kHop = 160;
        constexpr size_t kWindow = 640;
        constexpr size_t kMinLag = 16;  // 1000Hz
        constexpr size_t kMaxLag = 400; // 40Hz
        constexpr double kThreshold = 0.15;

        std::vector<float> track;
        std::vector<double> difference(kMaxLag + 1, 0.0);
        for (size_t start = 0; start + kWindow + kMaxLag <= samples.size(); start += kHop) {
            const auto window = samples.subspan(start, kWindow + kMaxLag);
            if (rms(window.first(kWindow)) <= gate_rms) {
                track.push_back(0.0F);
                continue;
            }
            double sum = 0.0;
            for (size_t lag = 1; lag <= kMaxLag; ++lag) {
                double squares = 0.0;
                for (size_t i = 0; i < kWindow; ++i) {
                    const double diff = window[i] - window[i + lag];
                    squares += diff * diff;
                }
                sum += squares;
                difference[lag] = squares * static_cast<double>(lag) / (sum + 1e-12);
            }
            size_t lag = kMinLag;
            while (lag < kMaxLag && difference[lag] >= kThreshold) {
                ++lag;
            }
            while (lag < kMaxLag && difference[lag + 1] < difference[lag]) {
                ++lag;
            }
            track.push_back(lag < kMaxLag ? kSampleRate / static_cast<float>(lag) : 0.0F);
        }
        return track;
    }

    float median(std::vector<float> values) {
        REQUIRE_FALSE(values.empty());
        std::ranges::nth_element(values, values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2));
        return values[values.size() / 2];
    }

    // the median shift in semitones between frames that have a pitch in both
    float pitch_shift(std::span<const float> input, std::span<const float> output, float gate_rms = 0.0F) {
        const auto before = pitch_track(input, gate_rms);
        const auto after = pitch_track(output, gate_rms);
        std::vector<float> shifts;
        for (size_t i = 0; i < std::min(before.size(), after.size()); ++i) {
            if (before[i] > 0.0F && after[i] > 0.0F) {
                shifts.push_back(12.0F * std::log2(after[i] / before[i]));
            }
        }
        return median(std::move(shifts));
    }

    // the all-pole (LPC) fit of a frame, which follows its formants and not its harmonics: the filter's coefficients,
    // and the error left, which sets its level. empty for silence
    constexpr size_t kLpcOrder = 18;
    std::pair<std::vector<double>, double> lpc_fit(std::span<const float> frame) {
        // pre-emphasis lifts the highs, which speech rolls off, so the fit doesn't spend itself on the lows
        constexpr double kPreEmphasis = 0.97;
        std::vector<double> windowed(frame.size());
        for (size_t i = 0; i < frame.size(); ++i) {
            const double emphasised = frame[i] - (i > 0 ? kPreEmphasis * frame[i - 1] : 0.0);
            const double hann = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) /
                                                      static_cast<double>(frame.size() - 1)));
            windowed[i] = emphasised * hann;
        }
        std::vector<double> correlation(kLpcOrder + 1, 0.0);
        for (size_t lag = 0; lag <= kLpcOrder; ++lag) {
            for (size_t i = lag; i < windowed.size(); ++i) {
                correlation[lag] += windowed[i] * windowed[i - lag];
            }
        }
        if (correlation[0] <= 1e-12) {
            return {};
        }

        // Levinson-Durbin
        std::vector<double> lpc(kLpcOrder + 1, 0.0);
        lpc[0] = 1.0;
        double error = correlation[0];
        for (size_t i = 1; i <= kLpcOrder; ++i) {
            double reflection = -correlation[i];
            for (size_t j = 1; j < i; ++j) {
                reflection -= lpc[j] * correlation[i - j];
            }
            reflection /= error;
            const auto previous = lpc;
            for (size_t j = 1; j < i; ++j) {
                lpc[j] = previous[j] + (reflection * previous[i - j]);
            }
            lpc[i] = reflection;
            error *= 1.0 - (reflection * reflection);
        }
        return {std::move(lpc), error};
    }

    // the spectral envelope in dB at kEnvelopePoints frequencies from 0 to Nyquist, averaged over the frames louder
    // than gate_rms
    constexpr size_t kEnvelopePoints = 128;
    std::vector<double> spectral_envelope(std::span<const float> samples, float gate_rms) {
        constexpr size_t kWindow = 512;
        constexpr size_t kHop = 160;

        std::vector<double> average(kEnvelopePoints, 0.0);
        int frames = 0;
        for (size_t start = 0; start + kWindow <= samples.size(); start += kHop) {
            const auto frame = samples.subspan(start, kWindow);
            if (rms(frame) <= gate_rms) {
                continue;
            }
            const auto [lpc, error] = lpc_fit(frame);
            if (lpc.empty()) {
                continue;
            }
            for (size_t point = 0; point < kEnvelopePoints; ++point) {
                const double omega = std::numbers::pi * static_cast<double>(point) / (kEnvelopePoints - 1);
                double real = 0.0;
                double imaginary = 0.0;
                for (size_t j = 0; j < lpc.size(); ++j) {
                    real += lpc[j] * std::cos(omega * static_cast<double>(j));
                    imaginary -= lpc[j] * std::sin(omega * static_cast<double>(j));
                }
                average[point] += 10.0 * std::log10(error / ((real * real) + (imaginary * imaginary) + 1e-30));
            }
            ++frames;
        }
        REQUIRE(frames > 0);
        std::ranges::transform(average, average.begin(), [frames](double value) { return value / frames; });
        return average;
    }

    // how many semitones the formants moved: the stretch of the frequency axis that best lines the output's envelope
    // up with the input's. 0 means they stayed where they were, and moving with the pitch is a chipmunk voice
    float formant_shift(std::span<const float> input, std::span<const float> output, float gate_rms = 0.0F) {
        const auto before = spectral_envelope(input, gate_rms);
        const auto after = spectral_envelope(output, gate_rms);
        const auto envelope_at = [](const std::vector<double>& envelope, double frequency_hz) {
            const double position = frequency_hz / (kSampleRate / 2.0) * (kEnvelopePoints - 1);
            const auto index = std::min(static_cast<size_t>(position), kEnvelopePoints - 2);
            const double fraction = position - static_cast<double>(index);
            return (envelope[index] * (1.0 - fraction)) + (envelope[index + 1] * fraction);
        };

        // compared over the band that holds the formants of speech, in steps of kStepHz
        constexpr double kLowHz = 250.0;
        constexpr int kSteps = 130;
        constexpr double kStepHz = 25.0;
        // shifts tried, in quarter semitones, a little past the largest a command can ask for
        constexpr int kQuartersPerSemitone = 4;
        constexpr int kSearchQuarters = (PitchShift::kMaxSemitones + 3) * kQuartersPerSemitone;
        double best_shift = 0.0;
        double best_distance = std::numeric_limits<double>::max();
        for (int quarters = -kSearchQuarters; quarters <= kSearchQuarters; ++quarters) {
            const double shift = static_cast<double>(quarters) / kQuartersPerSemitone;
            const double stretch = std::pow(2.0, shift / 12.0);
            std::vector<double> differences;
            double sum = 0.0;
            for (int step = 0; step <= kSteps; ++step) {
                const double frequency_hz = kLowHz + (kStepHz * step);
                differences.push_back(envelope_at(after, frequency_hz * stretch) - envelope_at(before, frequency_hz));
                sum += differences.back();
            }
            // level doesn't count, only shape
            const double mean = sum / static_cast<double>(differences.size());
            double distance = 0.0;
            for (const double difference : differences) {
                distance += (difference - mean) * (difference - mean);
            }
            if (distance < best_distance) {
                best_distance = distance;
                best_shift = shift;
            }
        }
        return static_cast<float>(best_shift);
    }

    // where the energy of samples[start, end) sits, in samples
    double energy_centre(std::span<const float> samples, size_t start, size_t end) {
        double weighted = 0.0;
        double total = 0.0;
        for (size_t i = start; i < end; ++i) {
            const double energy = static_cast<double>(samples[i]) * samples[i];
            weighted += energy * static_cast<double>(i);
            total += energy;
        }
        return weighted / total;
    }

    // the largest change from one sample to the next, which is where a click would show
    float largest_step(std::span<const float> samples) {
        float largest = 0.0F;
        for (size_t i = 1; i < samples.size(); ++i) {
            largest = std::max(largest, std::abs(samples[i] - samples[i - 1]));
        }
        return largest;
    }
} // namespace

TEST_CASE("Shifts within the command's range are accepted, and beyond it rejected", "[PitchShift]") {
    for (const int semitones : {-PitchShift::kMaxSemitones, 0, PitchShift::kMaxSemitones}) {
        const auto shift = PitchShift::create({.semitones_ = semitones});
        REQUIRE(shift);
        CHECK((*shift)->semitones() == semitones);
    }
    for (const int semitones : {-PitchShift::kMaxSemitones - 1, PitchShift::kMaxSemitones + 1}) {
        const auto shift = PitchShift::create({.semitones_ = semitones});
        REQUIRE_FALSE(shift);
        CHECK_FALSE(shift.error().empty());
    }
}

TEST_CASE("Shifts set while running are kept within the command's range", "[PitchShift]") {
    auto shift = make_shift();
    shift->set_semitones(PitchShift::kMaxSemitones + 1);
    CHECK(shift->semitones() == PitchShift::kMaxSemitones);
    shift->set_semitones(-PitchShift::kMaxSemitones - 1);
    CHECK(shift->semitones() == -PitchShift::kMaxSemitones);
    shift->set_semitones(0);
    CHECK(shift->semitones() == 0);
}

TEST_CASE("At 0 semitones the audio passes through untouched and on time", "[PitchShift]") {
    std::mt19937 generator(7);
    std::uniform_real_distribution<float> noise(-0.5F, 0.5F);
    std::vector<float> input(to_samples(1.0F));
    std::ranges::generate(input, [&] { return noise(generator); });

    auto output = input;
    process_in_frames(*make_shift(0), output);
    CHECK(output == input);
}

TEST_CASE("The pitch moves by the semitones asked for", "[PitchShift]") {
    const auto input = harmonic_tone(kVoiceHz, to_samples(1.0F));
    for (const int semitones : {-PitchShift::kMaxSemitones, -5, -1, 1, 5, PitchShift::kMaxSemitones}) {
        CAPTURE(semitones);
        const auto output = shifted(input, semitones);
        CHECK_THAT(pitch_shift(input, output), WithinAbs(semitones, kSemitoneTolerance));
    }
}

TEST_CASE("The formants stay where they were, so the voice doesn't turn into a chipmunk", "[PitchShift]") {
    const auto input = vowel(kVoiceHz, to_samples(1.0F));
    for (const int semitones : {-PitchShift::kMaxSemitones, -5, 5, PitchShift::kMaxSemitones}) {
        CAPTURE(semitones);
        const auto output = shifted(input, semitones);
        // the pitch did move, so this isn't passing for an unshifted voice
        CHECK_THAT(pitch_shift(input, output), WithinAbs(semitones, kSemitoneTolerance));
        // a chipmunk voice would move them as far as the pitch
        CHECK_THAT(formant_shift(input, output), WithinAbs(0.0, kFormantTolerance));
    }
}

TEST_CASE("Recorded speech is shifted with its formants kept", "[PitchShift]") {
    auto input = CAM::Tests::load_wav(CAM::Tests::test_data_path("pitch_minus_five_quiet_loud.wav"));
    REQUIRE(input);
    constexpr int kSemitones = -5;
    const auto output = shifted(*input, kSemitones);

    // only frames well above the pauses, so the quiet room doesn't count as a voice
    const float gate = rms(*input) / 4.0F;
    CHECK_THAT(pitch_shift(*input, output, gate), WithinAbs(kSemitones, kSemitoneTolerance));
    CHECK_THAT(formant_shift(*input, output, gate), WithinAbs(0.0, kFormantTolerance));
}

TEST_CASE("The speed stays the same: sounds come out as far apart as they went in, latency_samples() late", "[PitchShift]") {
    // two bursts with silence around them
    const size_t burst = to_samples(0.1F);
    const std::array<size_t, 2> starts = {to_samples(0.2F), to_samples(0.6F)};
    const auto tone = harmonic_tone(kVoiceHz, burst);
    std::vector<float> input(to_samples(1.0F), 0.0F);
    for (const size_t start : starts) {
        std::ranges::copy(tone, input.begin() + static_cast<std::ptrdiff_t>(start));
    }

    for (const int semitones : {-PitchShift::kMaxSemitones, PitchShift::kMaxSemitones}) {
        CAPTURE(semitones);
        const auto shift = make_shift(semitones);
        auto output = input;
        process_in_frames(*shift, output);

        const auto latency = static_cast<size_t>(shift->latency_samples());
        // a few ms either way: the shift smears each edge over a window
        const auto tolerance = static_cast<double>(to_samples(0.005F));
        // half the silence between the bursts, so each burst's window holds all of it and none of the other one
        const size_t margin = to_samples(0.1F);
        for (const size_t start : starts) {
            const double in_centre = energy_centre(input, start, start + burst);
            const double out_centre = energy_centre(output, start - margin, start + burst + latency + margin);
            CHECK_THAT(out_centre - in_centre, WithinAbs(static_cast<double>(latency), tolerance));
        }
    }
}

TEST_CASE("The output doesn't depend on how the audio is split into frames", "[PitchShift]") {
    const auto input = vowel(kVoiceHz, to_samples(0.5F));
    auto in_frames = input;
    process_in_frames(*make_shift(5), in_frames);

    SECTION("half frames") {
        auto in_halves = input;
        process_in_frames(*make_shift(5), in_halves, kFrameSize / 2);
        CHECK(in_halves == in_frames);
    }
    SECTION("frames longer than a call's") {
        auto in_long = input;
        process_in_frames(*make_shift(5), in_long, (kFrameSize * 3) + 7);
        CHECK(in_long == in_frames);
    }
    SECTION("empty frames in between") {
        auto with_empty = input;
        const auto shift = make_shift(5);
        for (size_t start = 0; start < with_empty.size(); start += kFrameSize) {
            shift->process({});
            shift->process(std::span(with_empty).subspan(start, std::min(kFrameSize, with_empty.size() - start)));
        }
        CHECK(with_empty == in_frames);
    }
}

TEST_CASE("Each pitch shift keeps its own state", "[PitchShift]") {
    const auto first_input = vowel(kVoiceHz, to_samples(0.5F));
    const auto second_input = harmonic_tone(kVoiceHz * 2.0F, to_samples(0.5F));

    auto first_alone = first_input;
    process_in_frames(*make_shift(5), first_alone);
    auto second_alone = second_input;
    process_in_frames(*make_shift(-5), second_alone);

    // one frame each in turn, like two users' audio on the same thread
    auto first = first_input;
    auto second = second_input;
    const auto first_shift = make_shift(5);
    const auto second_shift = make_shift(-5);
    for (size_t start = 0; start < first.size(); start += kFrameSize) {
        first_shift->process(std::span(first).subspan(start, kFrameSize));
        second_shift->process(std::span(second).subspan(start, kFrameSize));
    }
    CHECK(first == first_alone);
    CHECK(second == second_alone);
}

TEST_CASE("After a reset it behaves like a new one with the same shift", "[PitchShift]") {
    auto earlier = harmonic_tone(kVoiceHz * 1.5F, to_samples(0.3F));
    const auto input = vowel(kVoiceHz, to_samples(0.5F));

    const auto owner = make_shift(-5);
    PitchShift& shift = *owner;
    process_in_frames(shift, earlier);
    shift.reset();
    auto after_reset = input;
    process_in_frames(shift, after_reset);

    auto from_new = input;
    process_in_frames(*make_shift(-5), from_new);
    CHECK(after_reset == from_new);
}

TEST_CASE("Silence stays silent", "[PitchShift]") {
    for (const int semitones : {-PitchShift::kMaxSemitones, 0, PitchShift::kMaxSemitones}) {
        CAPTURE(semitones);
        std::vector<float> silence(to_samples(0.5F), 0.0F);
        process_in_frames(*make_shift(semitones), silence);
        CHECK(std::ranges::all_of(silence, [](float sample) { return sample == 0.0F; }));
    }
}

TEST_CASE("Turning the shift on or off crossfades instead of clicking", "[PitchShift]") {
    // a pure tone shows a click clearly, and the shifted tone is latency_samples() behind, so it's out of step
    std::vector<float> input(to_samples(1.0F));
    for (size_t i = 0; i < input.size(); ++i) {
        input[i] = 0.5F * std::sin(2.0F * std::numbers::pi_v<float> * kVoiceHz * static_cast<float>(i) / kSampleRate);
    }
    const auto switch_at = to_samples(0.5F);
    const auto crossfade = to_samples(PitchShift::kCrossfadeMs / 1000.0F);

    SECTION("on") {
        const auto shift = make_shift(0);
        auto output = input;
        process_in_frames(*shift, std::span(output).first(switch_at));
        shift->set_semitones(PitchShift::kMaxSemitones);
        process_in_frames(*shift, std::span(output).subspan(switch_at));

        // before the switch it was the input itself
        CHECK(std::equal(output.begin(), output.begin() + static_cast<std::ptrdiff_t>(switch_at), input.begin()));
        // the shifted tone is an octave up, so it steps twice as far between samples. a hard switch would jump by up
        // to the whole height of the wave
        CHECK(largest_step(output) <= 2.5F * largest_step(input));
    }

    SECTION("off") {
        const auto shift = make_shift(PitchShift::kMaxSemitones);
        auto output = input;
        process_in_frames(*shift, std::span(output).first(switch_at));
        shift->set_semitones(0);
        process_in_frames(*shift, std::span(output).subspan(switch_at));

        const auto settled = std::span(output).subspan(switch_at + static_cast<size_t>(shift->latency_samples()));
        CHECK(largest_step(settled) <= 2.5F * largest_step(input));
        // once the crossfade is over it's the input again, on time
        const auto after_crossfade = switch_at + crossfade;
        CHECK(std::equal(output.begin() + static_cast<std::ptrdiff_t>(after_crossfade), output.end(),
                         input.begin() + static_cast<std::ptrdiff_t>(after_crossfade)));
    }
}

TEST_CASE("The controls can be used from another thread while audio is processed", "[PitchShift]") {
    // run under the TSan preset to check for data races. here it checks the audio stays valid throughout
    const auto input = vowel(kVoiceHz, to_samples(1.0F));
    const auto owner = make_shift();
    PitchShift& shift = *owner;

    std::vector<float> output;
    {
        // stopped and joined when it goes out of scope
        const std::jthread controller([&shift](const std::stop_token& stop) {
            for (int step = 0; !stop.stop_requested(); ++step) {
                shift.set_semitones((step % ((2 * PitchShift::kMaxSemitones) + 1)) - PitchShift::kMaxSemitones);
                if (step % 5 == 0) {
                    shift.reset();
                }
            }
        });

        constexpr int kPasses = 4;
        for (int pass = 0; pass < kPasses; ++pass) {
            output = input;
            process_in_frames(shift, output);
        }
    }
    CHECK(std::ranges::all_of(output, [](float sample) { return std::isfinite(sample) && std::abs(sample) <= 1.0F; }));
}
