#include "MixingSampleLoader.hpp"

#include <algorithm>
#include <format>
#include <memory>
#include <system_error>
#include <utility>

#include <dr_wav.h>

#include "audio/AudioConversion.hpp"
#include "audio/OpusTranscoder.hpp"
#include "commands/CommandParser.hpp"

namespace CAM::Effects {

    namespace {
        constexpr std::uint16_t kStereoChannels = 2;

        // a file's audio in the call's format. each step only runs when the file needs it, and stereo is mixed down
        // first, since resample only takes mono
        std::expected<std::vector<float>, std::string> to_call_format(WavAudio audio,
                                                                      const std::filesystem::path& path) {
            if (audio.channels_ > kStereoChannels) {
                return std::unexpected(std::format("load_mixing_sample: {} has {} channels, but only mono and stereo "
                                                   "can be converted",
                                                   path.string(), audio.channels_));
            }

            std::vector<float> mono = std::move(audio.samples_);
            if (audio.channels_ == kStereoChannels) {
                auto mixed = Audio::stereo_to_mono(mono);
                if (!mixed) {
                    return std::unexpected(std::format("load_mixing_sample: {}: {}", path.string(), mixed.error()));
                }
                mono = std::move(*mixed);
            }

            if (std::cmp_not_equal(audio.sample_rate_, Audio::OpusTranscoder::kSampleRate)) {
                auto resampled = Audio::resample(mono, audio.sample_rate_, Audio::OpusTranscoder::kSampleRate);
                if (!resampled) {
                    return std::unexpected(
                        std::format("load_mixing_sample: {}: {}", path.string(), resampled.error()));
                }
                mono = std::move(*resampled);
            }
            return mono;
        }
    } // namespace

    std::expected<WavAudio, std::string> read_wav(const std::filesystem::path& path) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) {
            return std::unexpected(std::format("read_wav: {} doesn't exist", path.string()));
        }

        drwav wav{};
        if (drwav_init_file(&wav, path.c_str(), nullptr) == DRWAV_FALSE) {
            return std::unexpected(std::format("read_wav: {} isn't a WAV file", path.string()));
        }
        // closes the file on every return below
        const std::unique_ptr<drwav, decltype(&drwav_uninit)> close(&wav, &drwav_uninit);

        // translatedFormatTag looks through WAVE_FORMAT_EXTENSIBLE to the format inside it
        if (wav.translatedFormatTag != DR_WAVE_FORMAT_PCM) {
            return std::unexpected(
                std::format("read_wav: {} isn't PCM (format tag {:#x})", path.string(), wav.translatedFormatTag));
        }
        if (wav.channels == 0 || wav.sampleRate == 0 || wav.totalPCMFrameCount == 0) {
            return std::unexpected(std::format("read_wav: {} has no audio", path.string()));
        }
        // checked before allocating, so a huge file is rejected without reading it
        if (wav.totalPCMFrameCount > static_cast<drwav_uint64>(wav.sampleRate) * kMaxWavDurationSec) {
            return std::unexpected(std::format("read_wav: {} is longer than {}s", path.string(), kMaxWavDurationSec));
        }

        WavAudio audio{.samples_ = std::vector<float>(wav.totalPCMFrameCount * wav.channels),
                       .sample_rate_ = wav.sampleRate,
                       .channels_ = wav.channels};
        // dr_wav converts every PCM bit depth to floats in [-1, 1]. a file cut short still reads in full: dr_wav already
        // shrank totalPCMFrameCount to what the file holds, so a shortfall here means reading failed
        const drwav_uint64 frames_read = drwav_read_pcm_frames_f32(&wav, wav.totalPCMFrameCount, audio.samples_.data());
        if (frames_read != wav.totalPCMFrameCount) {
            return std::unexpected(std::format("read_wav: read only {} of the {} frames in {}", frames_read,
                                               wav.totalPCMFrameCount, path.string()));
        }
        return audio;
    }

    std::expected<std::vector<float>, std::string> read_call_wav(const std::filesystem::path& path) {
        auto audio = read_wav(path);
        if (!audio) {
            return std::unexpected(std::move(audio.error()));
        }
        if (std::cmp_not_equal(audio->channels_, Audio::OpusTranscoder::kChannels) ||
            std::cmp_not_equal(audio->sample_rate_, Audio::OpusTranscoder::kSampleRate)) {
            return std::unexpected(std::format("read_call_wav: {} has {} channel(s) at {}Hz, but calls are {} at {}Hz",
                                               path.string(), audio->channels_, audio->sample_rate_,
                                               Audio::OpusTranscoder::kChannels, Audio::OpusTranscoder::kSampleRate));
        }
        return std::move(audio->samples_);
    }

    std::expected<std::vector<float>, std::string> load_mixing_sample(const std::filesystem::path& sounds_dir,
                                                                      std::string_view name) {
        if (std::ranges::find(Commands::CommandParser::kMixingObjects, name) ==
            Commands::CommandParser::kMixingObjects.end()) {
            return std::unexpected(std::format("load_mixing_sample: there's no mixing sound named \"{}\"", name));
        }
        const auto path = sounds_dir / std::format("{}.wav", name);
        auto audio = read_wav(path);
        if (!audio) {
            return std::unexpected(std::move(audio.error()));
        }
        return to_call_format(std::move(*audio), path);
    }

    MixingSamples load_mixing_samples(const std::filesystem::path& sounds_dir) {
        MixingSamples samples;
        for (const auto name : Commands::CommandParser::kMixingObjects) {
            auto sound = load_mixing_sample(sounds_dir, name);
            if (sound) {
                samples.sounds_.emplace(name, std::make_shared<const std::vector<float>>(std::move(*sound)));
            } else {
                samples.errors_.push_back(std::move(sound.error()));
            }
        }
        return samples;
    }

} // namespace CAM::Effects
