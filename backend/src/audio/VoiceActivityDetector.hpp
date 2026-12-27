#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>

#include <fvad.h>

#include "audio/OpusTranscoder.hpp"

namespace CAM::DSP {

    // tells whether a live call frame contains speech, using libfvad.
    // the VAD isn't an Effect, since it only classifies audio. effects like Agc own one to implement their adaptation.
    // is_speech() runs on the RTP thread, so it doesn't allocate, block or throw.
    class VoiceActivityDetector {
    public:
        // higher modes are stricter about calling a frame speech
        enum class Mode : std::uint8_t {
            kQuality = 0,
            kLowBitrate = 1,
            kAggressive = 2,
            kVeryAggressive = 3,
        };

        // for gating AGC, boosting noise mistaken for speech is worse than missing some quiet speech
        static constexpr Mode kDefaultMode = Mode::kAggressive;

        static constexpr size_t kFrameSize = API::OpusTranscoder::kFrameSize;

        static std::expected<VoiceActivityDetector, std::string> create(Mode mode = kDefaultMode);

        ~VoiceActivityDetector() = default;

        // a copy would free the same libfvad instance twice
        VoiceActivityDetector(const VoiceActivityDetector&) = delete;
        VoiceActivityDetector& operator=(const VoiceActivityDetector&) = delete;

        VoiceActivityDetector(VoiceActivityDetector&&) noexcept = default;
        VoiceActivityDetector& operator=(VoiceActivityDetector&&) noexcept = default;

        // the fixed-size span makes a wrong frame length a compile error, so this has no error path
        bool is_speech(std::span<const float, kFrameSize> frame);

        // clears the adaptive noise model, e.g. after a gap in the stream
        void reset();

    private:
        using Handle = std::unique_ptr<Fvad, decltype(&fvad_free)>;

        VoiceActivityDetector(Handle handle, Mode mode) noexcept;

        Handle handle_;
        Mode mode_;
        std::array<std::int16_t, kFrameSize> pcm_{}; // libfvad takes int16. reused so no per-frame allocation
    };

} // namespace CAM::DSP
