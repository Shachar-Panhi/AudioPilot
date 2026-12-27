#include "AudioConversion.hpp"

#include <cmath>
#include <cstddef>
#include <format>

#include <samplerate.h>

namespace CAM::Audio {

    namespace {
        constexpr size_t kStereoChannels = 2;
    } // namespace

    std::expected<std::vector<float>, std::string> stereo_to_mono(std::span<const float> interleaved) {
        if (interleaved.empty()) {
            return std::unexpected("stereo_to_mono: there are no samples");
        }
        if (interleaved.size() % kStereoChannels != 0) {
            return std::unexpected(
                std::format("stereo_to_mono: {} samples aren't whole left/right pairs", interleaved.size()));
        }

        std::vector<float> mono(interleaved.size() / kStereoChannels);
        // doubles, since a minute of float squares added one by one loses precision
        double mono_energy = 0.0;
        double channel_energy = 0.0;
        for (size_t i = 0; i < mono.size(); ++i) {
            const float left = interleaved[kStereoChannels * i];
            const float right = interleaved[(kStereoChannels * i) + 1];
            mono[i] = (left + right) / static_cast<float>(kStereoChannels);
            mono_energy += static_cast<double>(mono[i]) * mono[i];
            channel_energy += ((static_cast<double>(left) * left) + (static_cast<double>(right) * right)) /
                              static_cast<double>(kStereoChannels);
        }

        // silent channels have nothing to lose
        const double max_loss = std::pow(10.0, kMaxDownmixLossDb / 10.0);
        if (channel_energy > 0.0 && mono_energy * max_loss < channel_energy) {
            return std::unexpected(std::format(
                "stereo_to_mono: the channels cancel out, so the mono sound is more than {}dB quieter than the stereo",
                kMaxDownmixLossDb));
        }
        return mono;
    }

    std::expected<std::vector<float>, std::string> resample(std::span<const float> mono, std::uint32_t from_rate,
                                                            std::uint32_t to_rate) {
        if (mono.empty()) {
            return std::unexpected("resample: there are no samples");
        }
        if (from_rate == 0 || to_rate == 0) {
            return std::unexpected(std::format("resample: can't convert {}Hz to {}Hz", from_rate, to_rate));
        }
        if (from_rate == to_rate) {
            return std::vector<float>(mono.begin(), mono.end());
        }

        const double ratio = static_cast<double>(to_rate) / from_rate;
        if (src_is_valid_ratio(ratio) == 0) {
            return std::unexpected(
                std::format("resample: libsamplerate can't convert {}Hz to {}Hz", from_rate, to_rate));
        }

        // room for every frame the ratio gives, plus one for rounding. the unused end is cut off below
        std::vector<float> resampled(static_cast<size_t>(std::ceil(static_cast<double>(mono.size()) * ratio)) + 1);
        SRC_DATA data{};
        data.data_in = mono.data();
        data.data_out = resampled.data();
        data.input_frames = static_cast<long>(mono.size());
        data.output_frames = static_cast<long>(resampled.size());
        data.src_ratio = ratio;

        // src_simple converts the whole buffer in one go, as the last of the input
        if (const int error = src_simple(&data, SRC_SINC_BEST_QUALITY, 1); error != 0) {
            return std::unexpected(std::format("resample: {}", src_strerror(error)));
        }
        resampled.resize(static_cast<size_t>(data.output_frames_gen));
        return resampled;
    }

} // namespace CAM::Audio
