#include "ThirdParty/RtpCpp/RtpPacket.hpp"
#include "WavLoader.hpp"
#include "api/CallPipeline.hpp"
#include "api/OpusTranscoder.hpp"
#include "api/PeerConnection.hpp"
#include "dsp/AudioMetrics.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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
#include <utility>
#include <vector>

using CAM::API::CallPipeline;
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
    const auto command = GENERATE(EffectCommand{CAM::API::SetAgc{.level_ = 50}},
                                  EffectCommand{CAM::API::SetPitch{.semitones_ = -6}},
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
