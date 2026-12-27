#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <whisper.h>
#include "audio/NoiseSuppressor.hpp"
#include "commands/CommandGrammar.hpp"
#include "commands/CommandParser.hpp"

namespace CAM::STT {

    // Turns one clip at a time into text: noise suppression, then Whisper with its VAD.
    // It has everything a transcription needs, so separate workers can run at the same time.
    // A single worker isn't thread-safe.
    class STTWorker {
    public:
        struct Transcript {
            std::string text; //NOLINT
            float confidence = 0.0F; //NOLINT  mean token probability of the first sentence
        };

        // the longest command is ~5 tokens. bounds latency if whisper starts repeating itself
        static constexpr int kMaxTokens = 16;

        // VAD settings, far more permissive than whisper's defaults, which dropped real commands
        static constexpr float kVadThreshold = 0.2F;   // counts quiet speech as speech (default 0.5)
        static constexpr int kVadMinSpeechMs = 100;    // keeps short words like "reset" (default 250)
        static constexpr int kVadMinSilenceMs = 500;   // doesn't split a command at pauses (default 100)
        static constexpr int kVadSpeechPadMs = 500;    // keeps the quiet start and end of words (default 30)

        // whisper encodes a 30s window by default. sizing it to the clip is several times faster. the margin and
        // minimum stop whisper from repeating itself, which it did with a tight fit
        static constexpr int kSamplesPerEncoderFrame = 320;
        static constexpr int kAudioCtxMargin = 256;
        static constexpr int kMinAudioCtx = 384;

        // how strongly the command grammar is enforced. 2 only nudges whisper: higher values forced ordinary speech
        // into commands ("Can you hear me now?" -> "AGC 10.")
        static constexpr float kGrammarPenalty = 2.0F;

        // an empty vad_model_path turns VAD off, and a null grammar turns the grammar off.
        // the grammar is only read, so workers can share it
        static std::expected<std::unique_ptr<STTWorker>, std::string>
        create(const std::filesystem::path& model_path,
               const std::filesystem::path& vad_model_path,
               bool use_gpu,
               bool enable_noise_suppression,
               std::shared_ptr<const Commands::CommandGrammar> grammar);

        ~STTWorker() = default;

        STTWorker(const STTWorker&) = delete;
        STTWorker& operator=(const STTWorker&) = delete;

        STTWorker(STTWorker&&) = delete;
        STTWorker& operator=(STTWorker&&) = delete;

        // noise_reference is the audio just before the clip. it's used to measure noise, not transcribed
        std::expected<Transcript, std::string>
        transcribe(std::vector<float> pcm_samples, std::span<const float> noise_reference = {});

    private:
        using ContextHandle = std::unique_ptr<whisper_context, decltype(&whisper_free)>;

        STTWorker(ContextHandle context, std::string vad_model_path,
                  std::optional<Audio::NoiseSuppressor> noise_suppressor,
                  std::shared_ptr<const Commands::CommandGrammar> grammar);

        whisper_full_params make_params(size_t num_samples) const;
        float first_sentence_confidence() const;

        ContextHandle context_;
        std::string vad_model_path_;
        std::string initial_prompt_ = Commands::CommandParser::whisper_prompt();
        std::optional<Audio::NoiseSuppressor> noise_suppressor_;
        std::shared_ptr<const Commands::CommandGrammar> grammar_; // null when disabled
        int n_threads_;
    };

}
