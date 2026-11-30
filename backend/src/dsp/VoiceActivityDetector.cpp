#include "VoiceActivityDetector.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace CAM::DSP {

    namespace {
        constexpr auto kInt16Max = static_cast<float>(std::numeric_limits<std::int16_t>::max());

        bool configure(Fvad* vad, VoiceActivityDetector::Mode mode) {
            return fvad_set_mode(vad, static_cast<int>(mode)) == 0 &&
                   fvad_set_sample_rate(vad, API::OpusTranscoder::kSampleRate) == 0;
        }
    } // namespace

    VoiceActivityDetector::VoiceActivityDetector(Handle handle, Mode mode) noexcept
        : handle_(std::move(handle)),
          mode_(mode) {}

    std::expected<VoiceActivityDetector, std::string> VoiceActivityDetector::create(Mode mode) {
        Handle handle(fvad_new(), fvad_free);
        if (!handle) {
            return std::unexpected("VoiceActivityDetector: failed to allocate libfvad instance");
        }

        // returning here still frees the instance, since handle owns it
        if (!configure(handle.get(), mode)) {
            return std::unexpected("VoiceActivityDetector: invalid mode or sample rate");
        }

        return VoiceActivityDetector(std::move(handle), mode);
    }

    bool VoiceActivityDetector::is_speech(std::span<const float, kFrameSize> frame) {
        std::ranges::transform(frame, pcm_.begin(), [](float sample) {
            return static_cast<std::int16_t>(std::clamp(sample, -1.0F, 1.0F) * kInt16Max);
        });

        // -1 only means a bad frame length, which the span's size already rules out
        return fvad_process(handle_.get(), pcm_.data(), pcm_.size()) == 1;
    }

    void VoiceActivityDetector::reset() {
        // fvad_reset also reverts the mode and sample rate to libfvad's defaults, so they're set again.
        // they were accepted in create(), so this can't fail
        fvad_reset(handle_.get());
        configure(handle_.get(), mode_);
    }

} // namespace CAM::DSP
