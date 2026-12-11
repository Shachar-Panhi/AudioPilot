# Backend

C++ (standard set by `CMAKE_CXX_STANDARD`), clang/clang++ only. All dependencies come from `FetchContent` in `CMakeLists.txt` (Boost asio/beast/uuid, libdatachannel, spdlog, glaze, opus, whisper.cpp, kissfft, libfvad). OpenSSL must be installed on the system.

## Build and run

Run from `backend/`:

```sh
cmake --preset clang++-debug              # first configure fetches all deps and is slow
cmake --build out/build/clang++-debug
./out/build/clang++-debug/backend         # address and port: src/api/Listener.cpp
```

- Other presets: `clang++-debug-UB-A-L` (ASan/UBSan/LSan), `clang++-debug-T` (TSan), `clang++-debug-M` (MSan), `clang++-cpu` / `clang++-vulkan` / `clang++-cuda` (force a Whisper backend), `clang++-release`.
- `WHISPER_BACKEND=AUTO` picks Metal, then CUDA, then Vulkan, then CPU. whisper/ggml/opus/kissfft/libfvad are built optimised even in Debug, so don't remove that block.
- Whisper models are gitignored and must be put in `backend/models/` by hand. The file names the build expects are in `WHISPER_MODEL_PATH` and `WHISPER_VAD_MODEL_PATH` in `CMakeLists.txt`.
- **New `.cpp` files must be added by hand** in `CMakeLists.txt`, since there's no glob. Source files go in `add_library(audiopilot_core ...)`, and test files go in `add_executable(backend_tests ...)`. `backend` is only `main.cpp` linked against `audiopilot_core`.

## Lint and format

- `clang-tidy -p out/build/clang++-debug src/api/<File>.cpp`. Fix warnings in code you touch. Don't add `NOLINT` without asking.
- `clang-format -i <files>`. The style is in `.clang-format`.
- Don't edit the clang config files (`.clang-tidy`, `.clang-format`, `tests/.clang-tidy`) without permission.

## Testing

```sh
cmake --build out/build/clang++-debug --target backend_tests
ctest --preset clang++-debug                       # or ./out/build/clang++-debug/backend_tests
ctest --preset clang++-debug-UB-A-L                # same tests under ASan/UBSan
```

- Write Catch2 unit tests for every new feature, in the same change.
- Tests go in `tests/`, one `<Class>Tests.cpp` per class, with the class name as the tag (`[CommandParser]`).
- Test the public behaviour: the normal case, edge cases, and error paths (the `std::unexpected` results).
- Unit tests must not need Whisper models, a GPU, or the network. Split pure logic out so it can be tested on its own. `CommandParser` is the model to follow.
- Build test inputs from the class's constants (`CommandParser::kMaxAgc`, `OpusTranscoder::kSampleRate`), not copied numbers, so retuning doesn't break tests.
- Generated test signals use fixed seeds so runs are repeatable.
- Recorded clips live in `tests/data/`. Load them with `load_wav(test_data_path("<name>.wav"))` from `tests/WavLoader.hpp`. `TEST_DATA_DIR` is set in `CMakeLists.txt`, so tests run from any directory.
- New clips must be exported the way `load_wav` expects (see its comment): 16-bit PCM mono at `OpusTranscoder::kSampleRate`, with no metadata.
- Tests don't hard-code timings inside clips, so a clip can be re-recorded as long as it keeps its shape: `speech_noisy.wav` starts with fan only, long enough for the noise reference `NoiseSuppressorTests.cpp` takes, and was recorded with the same fan setup as `noise_fan.wav`. Each `*_quiet_loud.wav` has one command said quietly, then loudly, with the longest pause of the clip between the two (`AdaptiveAgcTests.cpp` splits the clip there).
- `tests/.clang-tidy` turns off checks that Catch2's macros trip. Ask before adding to it, and don't use `NOLINT` instead.

## Naming (enforced by `.clang-tidy`)

| Kind | Style | Example |
|---|---|---|
| Classes, structs, enums, namespaces, type aliases | `CamelCase` | `PTTHandler`, `CAM::API` |
| Functions, variables, parameters | `lower_case` | `process_packet`, `session_id` |
| Members | `lower_case_` | `stt_handler_` |
| Constants, constexpr, enum values | `k` + CamelCase | `kMaxTokens` |

The exception is `src/api/types.hpp`: its field names are the JSON wire format, so that file is wrapped in `NOLINTBEGIN/END`.

## Code layout and patterns

- All code is in `namespace CAM::API` (`CAM::Utils` for `src/utils/`, `CAM::DSP` for `src/dsp/`). Each class gets a `.hpp` + `.cpp` pair in `src/api/`.
- `src/dsp/` holds real-time audio effects. They derive from `Effect` (`src/dsp/Effect.hpp`), which explains the rules for each frame.
- Helpers that only analyse audio, like `VoiceActivityDetector`, also live in `src/dsp/` but don't derive from `Effect`. They follow the same per-frame rules.
- `Agc` (`src/dsp/Agc.hpp`) is the baseline effect. It scales each frame toward a target RMS level on its own, with no smoothing, so the gain can jump between frames. Its limits are the `static constexpr` members in that header.
- `AdaptiveAgc` (`src/dsp/AdaptiveAgc.hpp`) is the AGC for live calls. It keeps `Agc`'s gain limits and silence level, but adapts only once its own `VoiceActivityDetector` has heard speech for a few frames in a row (so clicks don't count), and holds the gain through pauses. It smooths the gain with attack/release, ramps it sample by sample, and caps boosted peaks for that frame only. Its header explains each tuned constant.
  - `set_level()` maps `agc <level>` onto its target range, and level 0 turns it off. Its setters (target, level, attack, release) and `reset()` can be called from any thread while `process()` runs, so `create()` returns a `unique_ptr` (it can't move).
  - It isn't wired into the call yet. The bridge still forwards RTP packets without decoding them.
- Build effects with `make_effect` (`src/dsp/EffectFactory.hpp`), not their constructors or `create()`. Pass an `EffectType` for the default settings, or an `EffectSettings` variant, whose alternative picks the effect. It returns a `unique_ptr<Effect>` or the error. Controls outside `Effect`, like `AdaptiveAgc::set_level()`, still need the concrete type.
  - A new effect gets a `Settings` struct, an `EffectType` value, an alternative in `EffectSettings`, a `build()` overload and a `switch` case in `EffectFactory.cpp`, and tests in `EffectFactoryTests.cpp`.
- Shared audio metrics such as `rms()`, `peak()` and `to_db()` live in `src/dsp/AudioMetrics.hpp`. Use them instead of writing local copies, in tests too.
- `main.cpp` builds `STTHandler`, the managers and `Coordinator`, then runs one `io_context`.
- `Coordinator` owns the managers and `HttpRouter` and creates all the callbacks. Wire new components in there, not in `main` or the sessions. New HTTP endpoints go in `HttpRouter::route`.
- Errors are returned as `std::expected<T, std::string>`, not thrown. Classes that can fail to build use a private constructor plus a `static create(...)` that returns `std::expected`. Use `spdlog` for logging.
- Resource-owning classes delete copy and move.
- **Threading:** libdatachannel callbacks and the STT worker run on their own threads. `boost::asio::post` to the io executor before touching `WebsocketManager`, `PeerConnectionManager` or `BridgeManager`.
- Tunable numbers are `static constexpr` members with a comment saying why the value was chosen.

## Voice commands

- `CommandParser` turns a Whisper transcript into a canonical command such as `reset`, `agc <level>`, `mixing <object>` or `pitch <offset>`. The exact forms and ranges are documented in `CommandParser.hpp`.
- `grammars/commands.gbnf` (strict) and `commands-flexible.gbnf` limit what Whisper can output. `main.cpp` picks which one is used.
- **When the vocabulary changes, keep these in sync:**
  - New mixing object: add it to `CommandParser::kMixingObjects` and both `.gbnf` files. The Whisper prompt picks it up from `kMixingObjects` automatically.
  - New command or changed limit: update the parser, both `.gbnf` files, and the hardcoded example lines in `CommandParser::whisper_prompt()`.

## Do not edit

- `src/ThirdParty/RtpCpp/`: vendored code.
