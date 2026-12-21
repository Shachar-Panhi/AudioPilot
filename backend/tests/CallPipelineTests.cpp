#include "ThirdParty/RtpCpp/RtpPacket.hpp"
#include "WavLoader.hpp"
#include "api/CallPipeline.hpp"
#include "api/CommandParser.hpp"
#include "api/OpusTranscoder.hpp"
#include "api/PeerConnection.hpp"
#include "dsp/AudioMetrics.hpp"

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
#include <ranges>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

using CAM::API::CallPipeline;
using CAM::API::CommandParser;
using CAM::API::SetAgc;
using CAM::API::OpusTranscoder;
using CAM::API::PeerConnection;
using CAM::DSP::rms;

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

    std::unique_ptr<CallPipeline> make_pipeline() {
        auto pipeline = CallPipeline::create("test");
        REQUIRE(pipeline);
        return std::move(*pipeline);
    }

    // a call through one pipeline: the source's encoder before it, and the partner's decoder after it
    class TestCall {
    public:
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
        std::expected<void, std::string> apply(const CAM::API::EffectCommand& command) {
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
    TestCall call;
    call.send_tone(kSettleFrames);
    // the voice runs right up to the release, the worst case
    call.send_tone(kSettleFrames, true);

    const Frame silence{};
    for (size_t i = 0; i < kSettleFrames; ++i) {
        CHECK(rms(call.send(silence)) < kSilence);
    }
}

TEST_CASE("A call that starts during PTT doesn't leak any of the voice", "[CallPipeline]") {
    TestCall call;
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
    auto pipeline = CallPipeline::create("speaker");
    REQUIRE(pipeline.has_value());
    CHECK(pipeline.value()->session_id() == "speaker");
}

TEST_CASE("Commands are refused until their effect is in the pipeline", "[CallPipeline]") {
    using CAM::API::EffectCommand;
    const auto command = GENERATE(EffectCommand{CAM::API::SetPitch{.semitones_ = -6}},
                                  EffectCommand{CAM::API::SetMixing{.object_ = "rain"}},
                                  EffectCommand{CAM::API::ResetEffects{}});

    auto pipeline = make_pipeline();
    const auto applied = pipeline->apply_command(command);
    REQUIRE_FALSE(applied.has_value());
    CHECK_THAT(applied.error(), Catch::Matchers::EndsWith("isn't available yet"));
}

TEST_CASE("A new pipeline has every effect off", "[CallPipeline]") {
    CHECK(make_pipeline()->effects() == CAM::API::EffectState{});
}

TEST_CASE("A refused command leaves the effects as they were", "[CallPipeline]") {
    auto pipeline = make_pipeline();
    const auto before = pipeline->effects();
    REQUIRE_FALSE(pipeline->apply_command(CAM::API::SetMixing{.object_ = "rain"}).has_value());
    CHECK(pipeline->effects() == before);
}

namespace {
    // speech_clean.wav in whole frames, quiet enough that the AGC has plenty to raise
    std::vector<float> quiet_speech() {
        auto clip = CAM::Tests::load_wav(CAM::Tests::test_data_path("speech_clean.wav"));
        if (!clip) {
            FAIL(clip.error());
        }
        clip->resize(clip->size() - (clip->size() % kFrameSize));
        const float factor = 0.05F / CAM::DSP::peak(*clip);
        std::ranges::transform(*clip, clip->begin(), [factor](float sample) { return sample * factor; });
        return std::move(*clip);
    }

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
        CHECK(pipeline->effects().agc_ == level);
    }
    REQUIRE(pipeline->apply_command(SetAgc{.level_ = 0}).has_value());
    CHECK_FALSE(pipeline->effects().agc_.has_value());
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
