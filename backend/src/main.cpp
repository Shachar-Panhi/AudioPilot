#include "api/Listener.hpp"
#include "api/coordinator.hpp"
#include "webrtc/PeerConnectionManager.hpp"
#include "stt/STTHandler.hpp"
#include "storage/StorageClient.hpp"
#include "commands/CommandParser.hpp"
#include "effects/MixingSampleLoader.hpp"

#include <memory>
#include <spdlog/spdlog.h>

int main() {
    constexpr auto kWhisperModelPath = WHISPER_MODEL_PATH;
    constexpr auto kWhisperVadModelPath = WHISPER_VAD_MODEL_PATH;
    constexpr bool kUseGpu = true;

    // voice activity detection: skips whisper on clips with no speech
    constexpr bool kUseVad = true;

    // noise suppression on every PTT clip before Whisper
    constexpr bool kEnableServerNoiseSuppression = true;

    // GBNF grammar steering Whisper towards the command formats (backend/grammars). "" turns it off
    constexpr auto kCommandGrammarPath = COMMAND_GRAMMAR_DIR "/commands.gbnf";

    auto stt_result = CAM::STT::STTHandler::create(kWhisperModelPath, kUseVad ? kWhisperVadModelPath : "",
                                                   kUseGpu, kEnableServerNoiseSuppression, kCommandGrammarPath);
    if (!stt_result) {
        spdlog::error("Startup failed: {}", stt_result.error());
        return 1;
    }

    // every mixing sound, loaded once so a command never reads a file or resamples during a call
    auto mixing_samples =
        std::make_shared<const CAM::Effects::MixingSamples>(CAM::Effects::load_mixing_samples(MIXING_SOUNDS_DIR));
    for (const auto& error : mixing_samples->errors_) {
        spdlog::warn("Mixing sound not available: {}", error);
    }
    spdlog::info("Loaded {} of {} mixing sounds", mixing_samples->sounds_.size(),
                 CAM::Commands::CommandParser::kMixingObjects.size());

    boost::asio::io_context io_context;

    auto ws_manager = std::make_shared<CAM::API::WebsocketManager>();
    auto pc_manager = std::make_shared<CAM::WebRTC::PeerConnectionManager>();

    auto storage_client = std::make_shared<CAM::Storage::StorageClient>(io_context.get_executor(),
                                                                        &CAM::Storage::StorageClient::send_http);

    CAM::API::Coordinator coordinator(io_context.get_executor(), ws_manager, pc_manager, std::move(*stt_result),
                                      std::move(mixing_samples), std::move(storage_client));
    auto ws_callback = coordinator.process_ws_callback();
    auto api_callback = coordinator.process_http_callback();

    auto listener = std::make_shared<CAM::API::Listener>(
        io_context.get_executor(),
        std::move(ws_callback),
        std::move(api_callback));

    boost::asio::co_spawn(io_context, listener->listen(), boost::asio::detached);

    io_context.run();
    return 0;
}