#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace CAM::Effects {

    // loads the WAV files the mixing effect plays into the call, as ready-to-use samples

    // a decoded WAV file: interleaved samples in [-1, 1], and the format they're in
    struct WavAudio {
        std::vector<float> samples_;
        std::uint32_t sample_rate_ = 0;
        std::uint16_t channels_ = 0;
    };

    // caps the memory one file can take. a minute leaves room above the longest recorded test clip
    inline constexpr std::uint32_t kMaxWavDurationSec = 60;

    // reads a PCM WAV at any sample rate, bit depth and channel count, using dr_wav. fails on codecs that can also be
    // stored as WAV (A-law, µ-law, ADPCM...), and on files longer than kMaxWavDurationSec.
    // these functions read a file and allocate, so keep them off the RTP thread
    [[nodiscard]] std::expected<WavAudio, std::string> read_wav(const std::filesystem::path& path);

    // read_wav for a file that's already in the call's format, mono at OpusTranscoder::kSampleRate. fails otherwise
    [[nodiscard]] std::expected<std::vector<float>, std::string> read_call_wav(const std::filesystem::path& path);

    // the sound for "mixing <name>": <sounds_dir>/<name>.wav in the call's format. a stereo file is mixed down with
    // stereo_to_mono and another rate is converted with resample. fails like read_wav, on more than 2 channels, and
    // when a conversion fails. only names in CommandParser::kMixingObjects are looked up, so a name can't reach a
    // file outside sounds_dir
    [[nodiscard]] std::expected<std::vector<float>, std::string>
    load_mixing_sample(const std::filesystem::path& sounds_dir, std::string_view name);

    // every mixing sound, loaded once at startup and only read after that. shared, so mixers don't copy them
    struct MixingSamples {
        // keyed by the names in CommandParser::kMixingObjects
        std::unordered_map<std::string_view, std::shared_ptr<const std::vector<float>>> sounds_;
        std::vector<std::string> errors_; // why each missing sound didn't load
    };

    // load_mixing_sample for every name in CommandParser::kMixingObjects. a sound that fails is left out, with its
    // error kept, and the rest still load
    [[nodiscard]] MixingSamples load_mixing_samples(const std::filesystem::path& sounds_dir);

} // namespace CAM::Effects
