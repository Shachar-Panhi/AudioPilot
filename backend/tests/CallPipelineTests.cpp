#include "ThirdParty/RtpCpp/RtpPacket.hpp"
#include "WavLoader.hpp"
#include "audio/AudioMetrics.hpp"
#include "audio/OpusTranscoder.hpp"
#include "call/CallPipeline.hpp"
#include "commands/CommandParser.hpp"
#include "webrtc/PeerConnection.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

using CAM::Call::CallPipeline;
using CAM::Commands::CommandParser;
using CAM::Commands::SetAgc;
using CAM::Commands::SetMixing;
using CAM::Commands::SetPitch;
using CAM::Audio::OpusTranscoder;
using CAM::WebRTC::PeerConnection;
using CAM::Audio::rms;

namespace {
    using Frame = std::array<float, OpusTranscoder::kDecodedPacketSize>;

    constexpr auto kFrameSize = static_cast<size_t>(OpusTranscoder::kFrameSize);
    constexpr auto kPayloadSize = static_cast<size_t>(OpusTranscoder::kEncodedPacketSize);

    constexpr uint32_t kTimestampStep = 960; // 20ms at the 48kHz opus RTP clock
    constexpr size_t kFixedHeaderSize = 12;
    constexpr uint8_t kVersionBits = 0x80;
    constexpr uint8_t kPaddingBit = 0x20;
    constexpr uint8_t kExtensionBit = 0x10;

    // enough frames for the codec to settle after starting, or after the voice stops or comes back
    constexpr size_t kSettleFrames = 10;
    constexpr float kSilence = 1e-3F;

    constexpr float kToneFrequency = 440.0F;
    constexpr float kToneAmplitude = 0.5F;
    constexpr float kToneRms = kToneAmplitude / std::numbers::sqrt2_v<float>;

    // the parts of an RTP packet that come before and after the payload
    struct RtpParts {
        std::vector<uint8_t> header_;
        std::vector<uint8_t> padding_;
    };

    RtpParts make_parts(uint16_t sequence, uint8_t payload_type = PeerConnection::kOpusPayloadType) {
        const uint32_t timestamp = sequence * kTimestampStep;
        std::vector<uint8_t> header = {kVersionBits, payload_type, static_cast<uint8_t>(sequence >> 8U),
                                       static_cast<uint8_t>(sequence)};
        for (const uint32_t shift : {24U, 16U, 8U, 0U}) {
            header.push_back(static_cast<uint8_t>(timestamp >> shift));
        }
        header.insert(header.end(), {0x12, 0x34, 0x56, 0x78}); // ssrc
        return {.header_ = std::move(header), .padding_ = {}};
    }

    rtc::binary make_packet(const RtpParts& parts, std::span<const uint8_t> payload) {
        rtc::binary packet;
        for (const std::span<const uint8_t> part : {std::span(parts.header_), payload, std::span(parts.padding_)}) {
            std::ranges::copy(std::as_bytes(part), std::back_inserter(packet));
        }
        return packet;
    }

    Frame tone_frame(size_t index) {
        Frame frame{};
        for (auto [offset, sample] : std::views::enumerate(frame)) {
            const auto time = static_cast<float>((index * kFrameSize) + static_cast<size_t>(offset)) /
                              static_cast<float>(OpusTranscoder::kSampleRate);
            sample = kToneAmplitude * std::sin(2.0F * std::numbers::pi_v<float> * kToneFrequency * time);
        }
        return frame;
    }

    OpusTranscoder make_transcoder() {
        auto transcoder = OpusTranscoder::create();
        REQUIRE(transcoder);
        return std::move(*transcoder);
    }

    std::unique_ptr<CallPipeline>
    make_pipeline(std::shared_ptr<const CAM::Effects::MixingSamples> mixing_samples = nullptr) {
        auto pipeline = CallPipeline::create("test", std::move(mixing_samples));
        REQUIRE(pipeline);
        return std::move(*pipeline);
    }

    // a call through one pipeline: the source's encoder before it, and the partner's decoder after it
    class TestCall {
    public:
        TestCall() = default;
        explicit TestCall(std::shared_ptr<const CAM::Effects::MixingSamples> mixing_samples)
            : pipeline_(make_pipeline(std::move(mixing_samples))) {}

        // sends the payload as the next packet, checks that only the payload changed, and returns what the partner hears
        Frame send_payload(const RtpParts& parts, std::span<const uint8_t> payload, bool mute_voice) {
            // a dropped packet becomes an empty one, which fails the size check
            const auto output = pipeline_->process(make_packet(parts, payload), mute_voice).value_or(rtc::binary{});

            const size_t header_size = parts.header_.size();
            REQUIRE(output.size() == header_size + kPayloadSize + parts.padding_.size());
            const auto bytes = std::span(output);
            CHECK(std::ranges::equal(bytes.first(header_size), std::as_bytes(std::span(parts.header_))));
            CHECK(std::ranges::equal(bytes.last(parts.padding_.size()), std::as_bytes(std::span(parts.padding_))));

            std::array<uint8_t, kPayloadSize> encoded{};
            std::ranges::copy(bytes.subspan(header_size, kPayloadSize), std::as_writable_bytes(std::span(encoded)).begin());
            const auto heard = partner_.decode(encoded);
            REQUIRE(heard);
            return *heard;
        }

        Frame send(std::span<const float> frame, bool mute_voice = false) {
            const auto encoded = source_.encode(frame);
            REQUIRE(encoded);
            return send_payload(make_parts(sequence_++), *encoded, mute_voice);
        }

        // sends a continuous tone, and returns the last frame the partner hears
        Frame send_tone(size_t frames, bool mute_voice = false) {
            Frame heard{};
            for (size_t i = 0; i < frames; ++i) {
                heard = send(tone_frame(tone_index_++), mute_voice);
            }
            return heard;
        }

        uint16_t next_sequence() { return sequence_++; }

        // like a voice command from the listener, who hears this call
        std::expected<void, std::string> apply(const CAM::Commands::EffectCommand& command) {
            return pipeline_->apply_command(command);
        }

    private:
        OpusTranscoder source_ = make_transcoder();
        OpusTranscoder partner_ = make_transcoder();
        std::unique_ptr<CallPipeline> pipeline_ = make_pipeline();
        uint16_t sequence_ = 1000;
        size_t tone_index_ = 0;
    };

    void check_tone(std::span<const float> heard) {
        // lossy, so compare loudness rather than samples
        CHECK(rms(heard) > kToneRms * 0.8F);
        CHECK(rms(heard) < kToneRms * 1.25F);
    }
}

TEST_CASE("The voice passes through and the header stays the same", "[CallPipeline]") {
    TestCall call;
    check_tone(call.send_tone(kSettleFrames));
}

TEST_CASE("Recorded speech keeps its loudness through the pipeline", "[CallPipeline]") {
    const auto clip = CAM::Tests::load_wav(CAM::Tests::test_data_path("speech_clean.wav"));
    if (!clip) {
        FAIL(clip.error());
    }

    TestCall call;
    const size_t frames = clip->size() / kFrameSize;
    const auto input = std::span(*clip).first(frames * kFrameSize);
    std::vector<float> output;
    for (size_t index = 0; index < frames; ++index) {
        const Frame heard = call.send(input.subspan(index * kFrameSize, kFrameSize));
        output.insert(output.end(), heard.begin(), heard.end());
    }

    CHECK(rms(output) > rms(input) * 0.8F);
    CHECK(rms(output) < rms(input) * 1.25F);
}

TEST_CASE("The partner hears silence during PTT, and the voice again after it", "[CallPipeline]") {
    TestCall call;
    check_tone(call.send_tone(kSettleFrames));

    call.send_tone(kSettleFrames, true);
    for (size_t i = 0; i < kSettleFrames; ++i) {
        CHECK(rms(call.send_tone(1, true)) < kSilence);
    }

    check_tone(call.send_tone(kSettleFrames));
}

TEST_CASE("Nothing said during PTT reaches the partner after release", "[CallPipeline]") {
    // the pitch shift holds on to audio, so it's checked on too
    const int semitones = GENERATE(0, CommandParser::kMaxPitch, -CommandParser::kMaxPitch);
    CAPTURE(semitones);
    TestCall call;
    REQUIRE(call.apply(SetPitch{.semitones_ = semitones}).has_value());
    call.send_tone(kSettleFrames);
    // the voice runs right up to the release, the worst case
    call.send_tone(kSettleFrames, true);

    const Frame silence{};
    for (size_t i = 0; i < kSettleFrames; ++i) {
        CHECK(rms(call.send(silence)) < kSilence);
    }
}

TEST_CASE("A call that starts during PTT doesn't leak any of the voice", "[CallPipeline]") {
    const int semitones = GENERATE(0, CommandParser::kMaxPitch, -CommandParser::kMaxPitch);
    CAPTURE(semitones);
    TestCall call;
    REQUIRE(call.apply(SetPitch{.semitones_ = semitones}).has_value());
    for (size_t i = 0; i < kSettleFrames; ++i) {
        CHECK(rms(call.send_tone(1, true)) < kSilence);
    }
}

TEST_CASE("The payload is found in packets with more than the fixed header", "[CallPipeline]") {
    TestCall call;
    call.send_tone(kSettleFrames);

    RtpParts parts = make_parts(call.next_sequence());

    SECTION("a header extension") {
        parts.header_[0] |= kExtensionBit;
        // the one-byte form browsers use (0xBEDE), one 4-byte word long
        parts.header_.insert(parts.header_.end(), {0xBE, 0xDE, 0x00, 0x01, 0x10, 0x55, 0x00, 0x00});
    }
    SECTION("a contributing source") {
        parts.header_[0] |= 1U;
        parts.header_.insert(parts.header_.end(), {0xAA, 0xBB, 0xCC, 0xDD});
    }
    SECTION("padding") {
        parts.header_[0] |= kPaddingBit;
        parts.padding_ = {0, 0, 0, 4};
    }
    SECTION("a header extension and padding") {
        parts.header_[0] |= kExtensionBit;
        parts.header_[0] |= kPaddingBit;
        parts.header_.insert(parts.header_.end(), {0xBE, 0xDE, 0x00, 0x01, 0x10, 0x55, 0x00, 0x00});
        parts.padding_ = {0, 0, 0, 4};
    }

    auto transcoder = make_transcoder();
    for (size_t i = 0; i < kSettleFrames; ++i) {
        const auto encoded = transcoder.encode(tone_frame(i));
        REQUIRE(encoded);
        const Frame heard = call.send_payload(parts, *encoded, false);
        if (i == kSettleFrames - 1) {
            check_tone(heard);
        }
    }
}

TEST_CASE("A payload that can't be decoded becomes silence", "[CallPipeline]") {
    TestCall call;
    call.send_tone(kSettleFrames);

    std::vector<uint8_t> payload;
    SECTION("malformed Opus") {
        // code 3 packet (multiple frames) that declares zero frames, which the Opus spec forbids
        payload = {0x03, 0x00};
    }
    SECTION("an empty payload isn't filled in by loss concealment") {}

    // the first frame still has the end of the voice in it, because the codec overlaps frames
    call.send_payload(make_parts(call.next_sequence()), payload, false);
    for (size_t i = 0; i < kSettleFrames; ++i) {
        const Frame heard = call.send_payload(make_parts(call.next_sequence()), payload, false);
        if (i == kSettleFrames - 1) {
            CHECK(rms(heard) < kSilence);
        }
    }

    check_tone(call.send_tone(kSettleFrames));
}

TEST_CASE("Packets that can't be processed are dropped", "[CallPipeline]") {
    auto pipeline = make_pipeline();
    auto transcoder = make_transcoder();
    const auto encoded = transcoder.encode(tone_frame(0));
    REQUIRE(encoded);

    RtpParts parts = make_parts(0);
    rtc::binary packet = make_packet(parts, *encoded);

    SECTION("empty") {
        packet.clear();
    }
    SECTION("shorter than the fixed header") {
        packet.resize(kFixedHeaderSize - 1);
    }
    SECTION("bigger than an RTP packet can be") {
        packet.resize(RtpCpp::kMaxRtpPacketSize + 1);
    }
    SECTION("wrong RTP version") {
        packet[0] = std::byte{0x40};
    }
    SECTION("not Opus") {
        packet = make_packet(make_parts(0, PeerConnection::kOpusPayloadType + 1), *encoded);
    }
    SECTION("a header extension longer than the packet") {
        parts.header_[0] |= kExtensionBit;
        parts.header_.insert(parts.header_.end(), {0xBE, 0xDE, 0x01, 0x00});
        packet = make_packet(parts, *encoded);
    }
    SECTION("no room left for the encoded audio") {
        // a payload smaller than the encoded one grows, which would take this packet past kMaxRtpPacketSize
        const std::array<uint8_t, 1> small_payload = {0x00};
        const size_t words = (RtpCpp::kMaxRtpPacketSize - kFixedHeaderSize - 4 - small_payload.size()) / 4;
        parts.header_[0] |= kExtensionBit;
        parts.header_.insert(parts.header_.end(),
                             {0xBE, 0xDE, static_cast<uint8_t>(words >> 8U), static_cast<uint8_t>(words)});
        parts.header_.resize(parts.header_.size() + (words * 4));
        packet = make_packet(parts, small_payload);
        REQUIRE(packet.size() <= RtpCpp::kMaxRtpPacketSize);
    }
    SECTION("more padding than the packet") {
        packet[0] |= std::byte{kPaddingBit};
        packet.back() = std::byte{0xFF};
    }

    CHECK_FALSE(pipeline->process(packet, false));
    CHECK_FALSE(pipeline->process(packet, true));
}

TEST_CASE("The pipeline knows whose voice it carries", "[CallPipeline]") {
    auto pipeline = CallPipeline::create("speaker", nullptr);
    REQUIRE(pipeline.has_value());
    CHECK(pipeline.value()->session_id() == "speaker");
}

TEST_CASE("A new pipeline has every effect off", "[CallPipeline]") {
    CHECK(make_pipeline()->effect_state() == CAM::Call::EffectState{});
}

TEST_CASE("A refused command leaves the effects as they were", "[CallPipeline]") {
    auto pipeline = make_pipeline();
    const auto before = pipeline->effect_state();
    REQUIRE_FALSE(pipeline->apply_command(CAM::Commands::SetMixing{.object_ = "rain"}).has_value());
    CHECK(pipeline->effect_state() == before);
}

namespace {
    // speech_clean.wav in whole frames, scaled to that peak
    std::vector<float> speech(float peak) {
        auto clip = CAM::Tests::load_wav(CAM::Tests::test_data_path("speech_clean.wav"));
        if (!clip) {
            FAIL(clip.error());
        }
        clip->resize(clip->size() - (clip->size() % kFrameSize));
        const float factor = peak / CAM::Audio::peak(*clip);
        std::ranges::transform(*clip, clip->begin(), [factor](float sample) { return sample * factor; });
        return std::move(*clip);
    }

    // quiet enough that the AGC has plenty to raise
    std::vector<float> quiet_speech() { return speech(0.05F); }

    // what the listener hears of the partner saying `input`
    std::vector<float> heard(TestCall& call, std::span<const float> input, bool mute_voice = false) {
        std::vector<float> output;
        for (size_t start = 0; start < input.size(); start += kFrameSize) {
            const Frame frame = call.send(input.subspan(start, kFrameSize), mute_voice);
            output.insert(output.end(), frame.begin(), frame.end());
        }
        return output;
    }

    // the same, the second time it's said, once the AGC has settled on the first
    std::vector<float> heard_settled(TestCall& call, std::span<const float> input) {
        heard(call, input);
        return heard(call, input);
    }
}

TEST_CASE("agc N turns the AGC on at that level, and agc 0 turns it off", "[CallPipeline]") {
    auto pipeline = make_pipeline();
    for (int level = 1; level <= CommandParser::kMaxAgc; ++level) {
        CAPTURE(level);
        REQUIRE(pipeline->apply_command(SetAgc{.level_ = level}).has_value());
        CHECK(pipeline->effect_state().agc_ == level);
    }
    REQUIRE(pipeline->apply_command(SetAgc{.level_ = 0}).has_value());
    CHECK_FALSE(pipeline->effect_state().agc_.has_value());
}

TEST_CASE("With the AGC off quiet speech stays quiet, and each higher agc level raises it more", "[CallPipeline]") {
    const auto input = quiet_speech();

    TestCall off_call;
    const float off = rms(heard_settled(off_call, input));
    CHECK(off > rms(input) * 0.8F);
    CHECK(off < rms(input) * 1.25F);

    float previous = off;
    for (const int level : {CommandParser::kMaxAgc / 10, CommandParser::kMaxAgc / 2, CommandParser::kMaxAgc}) {
        CAPTURE(level);
        TestCall call;
        REQUIRE(call.apply(SetAgc{.level_ = level}).has_value());
        const float raised = rms(heard_settled(call, input));
        CHECK(raised > previous * 1.1F);
        previous = raised;
    }
}

TEST_CASE("agc 0 brings the partner's voice back to its own level", "[CallPipeline]") {
    const auto input = quiet_speech();
    TestCall off_call;
    const float off = rms(heard_settled(off_call, input));

    TestCall call;
    REQUIRE(call.apply(SetAgc{.level_ = CommandParser::kMaxAgc}).has_value());
    CHECK(rms(heard_settled(call, input)) > off * 2.0F);
    REQUIRE(call.apply(SetAgc{.level_ = 0}).has_value());
    CHECK_THAT(rms(heard_settled(call, input)), Catch::Matchers::WithinRel(off, 0.05F));
}

TEST_CASE("The AGC holds its gain while the partner holds PTT", "[CallPipeline]") {
    const auto input = quiet_speech();
    const auto first_second = std::span(input).first(static_cast<size_t>(OpusTranscoder::kSampleRate));
    const auto two_seconds = std::vector<float>(2 * static_cast<size_t>(OpusTranscoder::kSampleRate));

    // settled, then two seconds of PTT, then speech again
    TestCall call;
    REQUIRE(call.apply(SetAgc{.level_ = CommandParser::kMaxAgc}).has_value());
    const auto settled = heard_settled(call, input);
    heard(call, two_seconds, true);
    const float after_ptt = rms(heard(call, first_second));

    // a new AGC needs about a second of speech to settle, so that's what a reset would sound like
    TestCall fresh_call;
    REQUIRE(fresh_call.apply(SetAgc{.level_ = CommandParser::kMaxAgc}).has_value());
    const float fresh = rms(heard(fresh_call, first_second));

    CHECK(after_ptt > fresh * 1.5F);
    CHECK_THAT(after_ptt, Catch::Matchers::WithinRel(rms(std::span(settled).first(first_second.size())), 0.25F));
}

TEST_CASE("The AGC level can change from another thread while packets are processed", "[CallPipeline]") {
    // run under the TSan preset to check for data races. here it checks every frame still comes out valid
    const auto input = quiet_speech();
    TestCall call;
    std::vector<float> output;
    int refused = 0; // read only after the controller is joined
    {
        // commands arrive on the io thread while process() runs on the RTP thread
        const std::jthread controller([&call, &refused](const std::stop_token& stop) {
            for (int level = 0; !stop.stop_requested(); level = (level + 7) % (CommandParser::kMaxAgc + 1)) {
                refused += call.apply(SetAgc{.level_ = level}).has_value() ? 0 : 1;
            }
        });
        output = heard_settled(call, input);
    }
    CHECK(refused == 0);
    CHECK(std::ranges::all_of(output, [](float sample) { return std::isfinite(sample) && std::abs(sample) <= 1.0F; }));
}

namespace {
    // how strongly a frequency is in the audio: its power at that one frequency
    float power_at(std::span<const float> samples, float frequency) {
        float real = 0.0F;
        float imaginary = 0.0F;
        for (auto [index, sample] : std::views::enumerate(samples)) {
            const float phase = 2.0F * std::numbers::pi_v<float> * frequency * static_cast<float>(index) /
                                static_cast<float>(OpusTranscoder::kSampleRate);
            real += sample * std::cos(phase);
            imaginary += sample * std::sin(phase);
        }
        return (real * real) + (imaginary * imaginary);
    }

    // the tone's frequency moved by that many semitones, 12 to an octave
    float shifted_tone(int semitones) {
        return kToneFrequency * std::pow(2.0F, static_cast<float>(semitones) / 12.0F);
    }

    // the tone came through moved by `semitones`, one of the shifts below: far stronger there than at the others
    bool heard_shifted(std::span<const float> heard, int semitones) {
        constexpr float kClearlyStronger = 10.0F;
        float strongest_other = 0.0F;
        for (const int other : {-CommandParser::kMaxPitch, 0, CommandParser::kMaxPitch}) {
            if (other != semitones) {
                strongest_other = std::max(strongest_other, power_at(heard, shifted_tone(other)));
            }
        }
        return power_at(heard, shifted_tone(semitones)) > strongest_other * kClearlyStronger;
    }
}

TEST_CASE("pitch N turns the pitch shift on at that shift, and pitch 0 turns it off", "[CallPipeline]") {
    auto pipeline = make_pipeline();
    for (int semitones = -CommandParser::kMaxPitch; semitones <= CommandParser::kMaxPitch; ++semitones) {
        CAPTURE(semitones);
        REQUIRE(pipeline->apply_command(SetPitch{.semitones_ = semitones}).has_value());
        if (semitones == 0) {
            CHECK_FALSE(pipeline->effect_state().pitch_.has_value());
        } else {
            CHECK(pipeline->effect_state().pitch_ == semitones);
        }
    }
}

TEST_CASE("The partner's voice is heard at the pitch asked for, and at its own again after pitch 0", "[CallPipeline]") {
    TestCall call;
    CHECK(heard_shifted(call.send_tone(kSettleFrames), 0));

    REQUIRE(call.apply(SetPitch{.semitones_ = CommandParser::kMaxPitch}).has_value());
    CHECK(heard_shifted(call.send_tone(kSettleFrames), CommandParser::kMaxPitch));

    REQUIRE(call.apply(SetPitch{.semitones_ = -CommandParser::kMaxPitch}).has_value());
    CHECK(heard_shifted(call.send_tone(kSettleFrames), -CommandParser::kMaxPitch));

    REQUIRE(call.apply(SetPitch{.semitones_ = 0}).has_value());
    CHECK(heard_shifted(call.send_tone(kSettleFrames), 0));
}

TEST_CASE("The AGC levels the shifted voice, so it isn't heard quieter than the unshifted one", "[CallPipeline]") {
    // loud enough that the AGC can raise even the shifted voice without reaching Agc::kMaxGain
    const auto input = speech(0.2F);
    const auto heard_with = [&input](std::initializer_list<CAM::Commands::EffectCommand> commands) {
        TestCall call;
        for (const auto& command : commands) {
            REQUIRE(call.apply(command).has_value());
        }
        return rms(heard_settled(call, input));
    };
    const SetAgc levelled{.level_ = CommandParser::kMaxAgc};
    const SetPitch shifted{.semitones_ = CommandParser::kMaxPitch};

    // an upward shift on its own comes out quieter, which the AGC after it makes up for
    REQUIRE(heard_with({shifted}) < heard_with({}) * 0.8F);
    CHECK(heard_with({shifted, levelled}) > heard_with({levelled}) * 0.85F);
}

namespace {
    // the test sounds: "rain" is loud for its first half and quiet for its second, so what the listener hears shows
    // where in the sound it's playing. "wind" is in between, so switching to it is heard
    constexpr size_t kHalfSoundFrames = 25;
    constexpr float kLoudRain = 0.2F;
    constexpr float kQuietRain = 0.02F;
    constexpr float kWind = 0.08F;
    constexpr float kSoundFrequency = 300.0F;

    // the partner's quiet, steady audio, like a voice or background noise: far above CallPipeline::kSilenceRms,
    // and far below the sounds
    constexpr float kPartnerAmplitude = 0.01F;

    float sine(size_t sample, float frequency) {
        return std::sin(2.0F * std::numbers::pi_v<float> * frequency * static_cast<float>(sample) /
                        static_cast<float>(OpusTranscoder::kSampleRate));
    }

    // a tone, one half of the sound at each amplitude
    std::shared_ptr<const std::vector<float>> tone_sound(std::initializer_list<float> amplitudes) {
        std::vector<float> sound;
        for (const float amplitude : amplitudes) {
            for (size_t i = 0; i < kHalfSoundFrames * kFrameSize; ++i) {
                sound.push_back(amplitude * sine(sound.size(), kSoundFrequency));
            }
        }
        return std::make_shared<const std::vector<float>>(std::move(sound));
    }

    std::shared_ptr<const CAM::Effects::MixingSamples> test_sounds() {
        auto samples = std::make_shared<CAM::Effects::MixingSamples>();
        samples->sounds_.emplace("rain", tone_sound({kLoudRain, kQuietRain}));
        samples->sounds_.emplace("wind", tone_sound({kWind}));
        return samples;
    }

    bool sounds_like_loud_rain(float heard) { return heard > kLoudRain / 2.0F; }
    bool sounds_like_quiet_rain(float heard) { return heard > kQuietRain / 2.0F && heard < kQuietRain * 1.5F; }
    bool sounds_like_wind(float heard) { return heard > kWind / 2.0F && heard < kWind; }
    bool sounds_silent(float heard) { return heard < 1e-3F; }

    // a call with the test sounds, where the partner sends steady audio or digital silence
    class MixingCall {
    public:
        std::expected<void, std::string> apply(const CAM::Commands::EffectCommand& command) {
            return call_.apply(command);
        }

        // what the listener hears over `frames` frames of the partner's audio, leaving out the first two, which the
        // codec blurs with what came before
        std::vector<float> heard_partner(size_t frames, bool mute_voice = false) {
            return hear(frames, mute_voice, [this] {
                Frame frame{};
                for (float& sample : frame) {
                    sample = kPartnerAmplitude * sine(partner_sample_++, 440.0F);
                }
                return frame;
            });
        }

        // the RMS of that
        float hear_partner(size_t frames, bool mute_voice = false) { return rms(heard_partner(frames, mute_voice)); }

        // the same, while the partner's mic sends silence (unlike PTT, nothing in the call knows)
        float hear_silence(size_t frames) {
            return rms(hear(frames, false, [] { return Frame{}; }));
        }

    private:
        template <typename NextFrame>
        std::vector<float> hear(size_t frames, bool mute_voice, NextFrame next_frame) {
            std::vector<float> heard;
            for (size_t i = 0; i < frames; ++i) {
                const Frame frame = call_.send(next_frame(), mute_voice);
                if (i >= 2) {
                    heard.insert(heard.end(), frame.begin(), frame.end());
                }
            }
            return heard;
        }

        TestCall call_{test_sounds()};
        size_t partner_sample_ = 0;
    };
}

TEST_CASE("mixing X is recorded, and a sound that didn't load is refused", "[CallPipeline]") {
    SECTION("with the sounds") {
        auto pipeline = make_pipeline(test_sounds());
        REQUIRE(pipeline->apply_command(SetMixing{.object_ = "rain"}).has_value());
        CHECK(pipeline->effect_state().mixing_ == "rain");

        // a mixing object whose sound didn't load
        const auto refused = pipeline->apply_command(SetMixing{.object_ = "birds"});
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error() == "The birds sound isn't available");
        CHECK(pipeline->effect_state().mixing_ == "rain");
    }

    SECTION("with no sounds at all") {
        auto pipeline = make_pipeline(nullptr);
        CHECK_FALSE(pipeline->apply_command(SetMixing{.object_ = "rain"}).has_value());
        CHECK_FALSE(pipeline->effect_state().mixing_.has_value());
    }
}

TEST_CASE("The sound plays behind the partner's audio, however quiet", "[CallPipeline]") {
    MixingCall call;
    const float before = call.hear_partner(10);
    CHECK(before < kPartnerAmplitude);

    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());
    CHECK(sounds_like_loud_rain(call.hear_partner(10)));
}

TEST_CASE("With a sound on, the listener hears nothing while the partner is silent", "[CallPipeline]") {
    // with the shift on, the sound stops as soon as the partner goes silent, while the voice it delays plays out a
    // little longer
    const int semitones = GENERATE(0, -CommandParser::kMaxPitch);
    CAPTURE(semitones);
    MixingCall call;
    REQUIRE(call.apply(SetPitch{.semitones_ = semitones}).has_value());
    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());
    REQUIRE(sounds_like_loud_rain(call.hear_partner(10)));

    // the codec takes a few frames to fade to silence, and the sound stops with it
    SECTION("the partner holds PTT") {
        call.hear_partner(5, true);
        CHECK(sounds_silent(call.hear_partner(15, true)));
    }

    SECTION("the partner's mic sends silence") {
        call.hear_silence(5);
        CHECK(sounds_silent(call.hear_silence(15)));
    }
}

TEST_CASE("The sound isn't shifted with the partner's voice", "[CallPipeline]") {
    MixingCall call;
    REQUIRE(call.apply(SetPitch{.semitones_ = CommandParser::kMaxPitch}).has_value());
    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());

    // within the sound's loud half
    const auto heard = call.heard_partner(kSettleFrames);
    const float shifted_sound = kSoundFrequency * std::pow(2.0F, static_cast<float>(CommandParser::kMaxPitch) / 12.0F);
    CHECK(power_at(heard, kSoundFrequency) > power_at(heard, shifted_sound) * 10.0F);
}

TEST_CASE("The sound pauses on silence and carries on from the same spot", "[CallPipeline]") {
    MixingCall call;
    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());
    REQUIRE(sounds_like_loud_rain(call.hear_partner(10)));

    // longer than what's left of the loud half, but not long enough to loop back to it, so if the sound kept going
    // it would be in the quiet half by now. the first frames are the partner's audio fading out of the codec, which
    // still gets the sound
    call.hear_silence(5);
    CHECK(sounds_silent(call.hear_silence(kHalfSoundFrames - 5)));
    CHECK(sounds_like_loud_rain(call.hear_partner(8)));
}

TEST_CASE("Saying the same sound again starts it over", "[CallPipeline]") {
    MixingCall call;
    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());
    call.hear_partner(kHalfSoundFrames + 2);
    REQUIRE(sounds_like_quiet_rain(call.hear_partner(8)));

    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());
    CHECK(sounds_like_loud_rain(call.hear_partner(8)));
}

TEST_CASE("A new sound replaces the current one", "[CallPipeline]") {
    MixingCall call;
    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());
    REQUIRE(sounds_like_loud_rain(call.hear_partner(5)));

    REQUIRE(call.apply(SetMixing{.object_ = "wind"}).has_value());
    CHECK(sounds_like_wind(call.hear_partner(10)));
}

TEST_CASE("Mixing, pitch and reset commands can arrive from another thread while packets are processed", "[CallPipeline]") {
    // run under the TSan preset to check for data races. here it checks every command was taken and the audio is valid
    MixingCall call;
    int refused = 0; // read only after the controller is joined
    float heard = 0.0F;
    {
        const std::jthread controller([&call, &refused](const std::stop_token& stop) {
            const std::array<CAM::Commands::EffectCommand, 5> commands = {
                SetMixing{.object_ = "rain"}, SetPitch{.semitones_ = CommandParser::kMaxPitch}, SetMixing{.object_ = "wind"},
                SetPitch{.semitones_ = -CommandParser::kMaxPitch}, CAM::Commands::ResetEffects{}};
            for (size_t step = 0; !stop.stop_requested(); step = (step + 1) % commands.size()) {
                refused += call.apply(commands.at(step)).has_value() ? 0 : 1;
            }
        });
        heard = call.hear_partner(4 * kHalfSoundFrames);
    }
    CHECK(refused == 0);
    CHECK(std::isfinite(heard));
    CHECK(heard > 0.0F);
}

TEST_CASE("reset turns every effect off", "[CallPipeline]") {
    auto pipeline = make_pipeline(test_sounds());
    REQUIRE(pipeline->apply_command(SetAgc{.level_ = CommandParser::kMaxAgc / 2}).has_value());
    REQUIRE(pipeline->apply_command(SetMixing{.object_ = "rain"}).has_value());
    REQUIRE(pipeline->apply_command(SetPitch{.semitones_ = -CommandParser::kMaxPitch}).has_value());
    REQUIRE(pipeline->effect_state().agc_.has_value());
    REQUIRE(pipeline->effect_state().mixing_.has_value());
    REQUIRE(pipeline->effect_state().pitch_.has_value());

    REQUIRE(pipeline->apply_command(CAM::Commands::ResetEffects{}).has_value());
    CHECK(pipeline->effect_state() == CAM::Call::EffectState{});
}

TEST_CASE("reset with nothing on changes nothing", "[CallPipeline]") {
    auto pipeline = make_pipeline(test_sounds());
    REQUIRE(pipeline->apply_command(CAM::Commands::ResetEffects{}).has_value());
    CHECK(pipeline->effect_state() == CAM::Call::EffectState{});
}

TEST_CASE("After reset the sound stops", "[CallPipeline]") {
    MixingCall call;
    REQUIRE(call.apply(SetMixing{.object_ = "rain"}).has_value());
    REQUIRE(sounds_like_loud_rain(call.hear_partner(5)));

    REQUIRE(call.apply(CAM::Commands::ResetEffects{}).has_value());
    // only the partner's own audio is left
    CHECK(call.hear_partner(10) < kPartnerAmplitude);
}

TEST_CASE("After reset the partner's voice is at its own pitch again", "[CallPipeline]") {
    TestCall call;
    REQUIRE(call.apply(SetPitch{.semitones_ = CommandParser::kMaxPitch}).has_value());
    REQUIRE(heard_shifted(call.send_tone(kSettleFrames), CommandParser::kMaxPitch));

    REQUIRE(call.apply(CAM::Commands::ResetEffects{}).has_value());
    CHECK(heard_shifted(call.send_tone(kSettleFrames), 0));
}

TEST_CASE("After reset the AGC is back to unity at once, where agc 0 fades there", "[CallPipeline]") {
    const auto input = quiet_speech();
    // the speech's loudest moment, where a boost the AGC still applies would show most
    size_t loudest = 0;
    for (size_t start = 0; start + kFrameSize <= input.size(); start += kFrameSize) {
        if (rms(std::span(input).subspan(start, kFrameSize)) > rms(std::span(input).subspan(loudest, kFrameSize))) {
            loudest = start;
        }
    }
    const auto moment = std::span(input).subspan(loudest, 4 * kFrameSize);

    // what the listener hears of that moment right after the command, once the AGC has settled on a full boost.
    // the first frame is left out, since the codec blurs it with what came before
    const auto heard_right_after = [&](std::optional<CAM::Commands::EffectCommand> command) {
        TestCall call;
        if (command) {
            REQUIRE(call.apply(SetAgc{.level_ = CommandParser::kMaxAgc}).has_value());
        }
        heard_settled(call, input);
        if (command) {
            REQUIRE(call.apply(*command).has_value());
        }
        const auto heard_moment = heard(call, moment);
        return rms(std::span(heard_moment).subspan(kFrameSize));
    };

    const float never_on = heard_right_after(std::nullopt);
    const float after_reset = heard_right_after(CAM::Commands::ResetEffects{});
    const float after_agc_0 = heard_right_after(SetAgc{.level_ = 0});
    CHECK_THAT(after_reset, Catch::Matchers::WithinRel(never_on, 0.15F));
    CHECK(after_agc_0 > never_on * 1.3F);
}
