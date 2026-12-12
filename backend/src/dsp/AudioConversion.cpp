#include "AudioConversion.hpp"

#include <cmath>
#include <cstddef>
#include <format>

namespace CAM::DSP {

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

} // namespace CAM::DSP
