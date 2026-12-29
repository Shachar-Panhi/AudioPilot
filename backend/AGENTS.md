# Backend

C++ (standard set by `CMAKE_CXX_STANDARD`), clang/clang++ only. All dependencies come from `FetchContent` in `CMakeLists.txt` (Boost asio/beast/uuid, libdatachannel, spdlog, glaze, opus, whisper.cpp, kissfft, libfvad, dr_wav from dr_libs, libsamplerate, Signalsmith Stretch and the Signalsmith Linear it uses). OpenSSL must be installed on the system.

## Build and run

Run from `backend/`:

```sh
cmake --preset clang++-debug              # first configure fetches all deps and is slow
cmake --build out/build/clang++-debug
./out/build/clang++-debug/backend         # address and port: src/api/Listener.cpp
```

- Other presets: `clang++-debug-UB-A-L` (ASan/UBSan/LSan), `clang++-debug-T` (TSan), `clang++-debug-M` (MSan), `clang++-cpu` / `clang++-vulkan` / `clang++-cuda` (force a Whisper backend), `clang++-release`.
- `WHISPER_BACKEND=AUTO` picks Metal, then CUDA, then Vulkan, then CPU. whisper/ggml/opus/kissfft/libfvad/libsamplerate are built optimised even in Debug, so don't remove that block. Signalsmith Stretch is header-only, so it's compiled in `src/effects/PitchShift.cpp`, the one file that includes it, and that file gets the same flag.
- `BUILD_TESTING` is forced off because libsamplerate would otherwise add its own tests to `ctest`. Our tests are controlled by `AUDIOPILOT_BUILD_TESTS`.
- Whisper models are gitignored and must be put in `backend/models/` by hand. The file names the build expects are in `WHISPER_MODEL_PATH` and `WHISPER_VAD_MODEL_PATH` in `CMakeLists.txt`.
- **New `.cpp` files must be added by hand** in `CMakeLists.txt`, since there's no glob. Source files go in `add_library(audiopilot_core ...)`, and test files go in `add_executable(backend_tests ...)`. `backend` is only `main.cpp` linked against `audiopilot_core`.

## Lint and format

- `clang-tidy -p out/build/clang++-debug src/<folder>/<File>.cpp`. Fix warnings in code you touch. Don't add `NOLINT` without asking.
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
- Recorded clips live in `tests/data/`. Load them with `load_wav(test_data_path("<name>.wav"))` from `tests/WavLoader.hpp`, which reads them with the backend's own `read_call_wav`. `TEST_DATA_DIR` is set in `CMakeLists.txt`, so tests run from any directory.
- New clips must be PCM in the call's format (mono at `OpusTranscoder::kSampleRate`). `MixingSampleLoaderTests.cpp` loads every clip in `tests/data/`, so one in the wrong format fails there.
- Tests that need files of their own write them under `TEST_OUTPUT_DIR` (in the build folder), in a subfolder per test case, since ctest runs test cases in parallel.
- Tests don't hard-code timings inside clips, so a clip can be re-recorded as long as it keeps its shape: `speech_noisy.wav` starts with fan only, long enough for the noise reference `NoiseSuppressorTests.cpp` takes, and was recorded with the same fan setup as `noise_fan.wav`. Each `*_quiet_loud.wav` has one command said quietly, then loudly, with the longest pause of the clip between the two (`AdaptiveAgcTests.cpp` splits the clip there).
- `tests/.clang-tidy` turns off checks that Catch2's macros trip. Ask before adding to it, and don't use `NOLINT` instead.

## Naming (enforced by `.clang-tidy`)

| Kind | Style | Example |
|---|---|---|
| Classes, structs, enums, namespaces, type aliases | `CamelCase` | `PTTHandler`, `CAM::API` |
| Functions, variables, parameters | `lower_case` | `process_packet`, `session_id` |
| Members | `lower_case_` | `stt_handler_` |
| Constants, constexpr, enum values | `k` + CamelCase | `kMaxTokens` |

The exceptions are `src/api/types.hpp` and `src/storage/types.hpp`: their field names are the JSON wire format, so those files are wrapped in `NOLINTBEGIN/END`. `serialize_json` (`src/utils/JsonUtils.hpp`) writes an empty `std::optional` as `null`, so every packet always has all its fields.

## Code layout and patterns

| Folder in `src/` | What goes in it |
|---|---|
| `api/` | The server: HTTP, WebSockets, `Coordinator`, and the wire format (`types.hpp`) |
| `call/` | Rooms (`RoomManager`) and a running call: `Bridge`, `CallPipeline`, `PTTHandler` |
| `webrtc/` | The peer connections |
| `stt/` | Turning a PTT clip into a transcript |
| `commands/` | Turning a transcript into a command |
| `effects/` | Real-time audio effects, how they're built, and the mixing sounds |
| `audio/` | Audio helpers that know nothing about calls: the Opus codec, noise suppression, conversion, analysis |
| `storage/` | Sending call data to the storage service |
| `utils/` | Small general helpers |

- Folders depend on each other in one direction: `api` → `call` → `webrtc`, `stt`, `effects` → `commands`, `audio`. `storage` uses only `utils`, and only `api` may use it. Keep it that way. The one exception is `PeerConnection`, which uses `api/types.hpp`.
- Include files from other folders by their path in `src/` (`"audio/OpusTranscoder.hpp"`).
- Each class gets a `.hpp` + `.cpp` pair. Each folder has its own namespace: `CAM::API`, `CAM::Call`, `CAM::WebRTC`, `CAM::STT`, `CAM::Commands`, `CAM::Effects`, `CAM::Audio`, `CAM::Storage` and `CAM::Utils`.
- Effects derive from `Effect` (`src/effects/Effect.hpp`), which explains the rules for each frame. Helpers that only analyse audio, like `VoiceActivityDetector`, don't derive from it, but follow the same per-frame rules.
- `Agc` (`src/effects/Agc.hpp`) is the baseline effect. It scales each frame toward a target RMS level on its own, with no smoothing, so the gain can jump between frames. Its limits are the `static constexpr` members in that header.
- `AdaptiveAgc` (`src/effects/AdaptiveAgc.hpp`) is the AGC for live calls. It keeps `Agc`'s gain limits and silence level, but adapts only once its own `VoiceActivityDetector` has heard speech for a few frames in a row (so clicks don't count), and holds the gain through pauses. It smooths the gain with attack/release, ramps it sample by sample, and caps boosted peaks for that frame only. Its header explains each tuned constant.
  - `set_level()` is for `agc <level>`: how much of the correction toward the target is applied, as level / `kMaxLevel` of it in dB (`strength()`). `kMaxLevel` brings speech all the way to the target, `kMaxLevel / 2` halfway, which is the standard amount, and 0 turns it off. The target itself stays at `Agc`'s default unless `set_target_rms()` changes it. A new `AdaptiveAgc` starts at full strength.
  - Its setters (target, level, attack, release) and `reset()` can be called from any thread while `process()` runs, so `create()` returns a `unique_ptr` (it can't move).
- Build effects with `make_effect` (`src/effects/EffectFactory.hpp`), not their constructors or `create()`. Pass an `EffectType` for the default settings, or an `EffectSettings` variant, whose alternative picks the effect. It returns a `unique_ptr<Effect>` or the error. Controls outside `Effect`, like `AdaptiveAgc::set_level()`, need the concrete type: get it from `make_effect_as<T>(settings)`, which builds through `make_effect` and hands the effect back as itself.
  - A new effect gets a `Settings` struct, an `EffectType` value, an alternative in `EffectSettings`, a `build()` overload and a `switch` case in `EffectFactory.cpp`, and tests in `EffectFactoryTests.cpp`.
- `Mixer` (`src/effects/Mixer.hpp`) is the effect for `mixing <object>`. It adds a looping sound to every frame at a gain, carrying on where the last frame stopped, and soft clips the sum.
  - Its `Settings` hold every sound it can play, so it never reads files. They're a `shared_ptr` to the `MixingSamples` from `load_mixing_samples()`, so building a mixer doesn't copy them. It plays none until `set_sound()` picks one. `make_effect(EffectType::kMixer)` builds one with no sounds, which refuses every `set_sound()`.
  - `soft_clip()` leaves samples up to `kSoftClipKnee` alone and bends louder ones toward ±1 with tanh, so normal speech isn't touched. The knee and the default gain are constants in that header.
  - Like `PitchShift` and `AdaptiveAgc`, it's built once and changed while it runs: `set_sound()`, `stop()` and `reset()` can be called from any thread and are picked up at the next frame, so `create()` returns a `unique_ptr`. `set_sound()` starts the sound over, even if it's the one playing.
  - The sound to play and its start go through one atomic, so a frame never takes a new sound without its start, which could carry on past the end of a shorter sound. Keep them together if you change it.
  - `set_sound()` checks the sound it picks (not empty, every sample finite) instead of `create()` checking them all, so one bad sound doesn't stop the others from playing.
  - `set_paused()` is only for the thread that runs `process()`. While paused, the frame is left alone and the sound waits where it was.
- `PitchShift` (`src/effects/PitchShift.hpp`) is the effect for `pitch <offset>`, built on Signalsmith Stretch. It shifts by whole semitones up to `kMaxSemitones` (`CommandParser::kMaxPitch`) and keeps the speed and the formants, so the voice doesn't turn into a chipmunk.
  - The shifted voice comes out `latency_samples()` late, which `kBlockMs` sets. Shorter windows turn low voices rough, so check a deep voice shifted down before shortening it. At 0 semitones the audio passes through untouched and on time, and turning the shift on or off crossfades over `kCrossfadeMs`.
  - Like `AdaptiveAgc`, it's built once and changed while it runs: `set_semitones()` and `reset()` can be called from any thread and are picked up at the next frame, so `create()` returns a `unique_ptr`. The library doesn't allocate on a pitch change, so `process()` applies it itself, without a lock. `reset()` is immediate, with no crossfade.
  - It's fed even while off, so turning it on carries on from the voice so far.
  - The library's header stays in `PitchShift.cpp`, behind `PitchShift::Stretcher`, so it isn't compiled into every file that includes the factory.
  - `CallPipeline` runs it on the partner's voice for `pitch <offset>`, as described below.
- `src/audio/AudioConversion.hpp` converts loaded audio toward the call's format. It runs at load time, off the RTP thread.
  - `stereo_to_mono()` averages each left/right pair, so it can't clip, but it can be up to ~3dB quieter than the channels. It fails when the channels cancel out (one roughly the other upside down), judged by `kMaxDownmixLossDb`. Only stereo is supported.
  - `resample()` converts mono samples between sample rates with libsamplerate's best filter, which removes what's too high for the new rate instead of letting it fold back as noise. The same rate in and out returns a copy. The best filter is the slowest, and on long files the wait is noticeable, which matters if a sound is converted when its command arrives rather than in advance.
- `src/effects/MixingSampleLoader.hpp` loads WAV files with dr_wav into samples for the mixing effect. It's the only WAV reader, so don't parse WAV headers elsewhere.
  - `read_wav()` reads PCM at any rate, bit depth and channel count, and rejects codecs stored as WAV (A-law, µ-law, ADPCM) as well as float WAVs. Files longer than `kMaxWavDurationSec` are rejected before they're read.
  - `read_call_wav()` also requires the call's format.
  - `load_mixing_sample()` loads the sound for `mixing <object>`, `<object>.wav` from the folder it's given. It only looks up names in `CommandParser::kMixingObjects`, so a name can't reach a file outside that folder. The backend's folder is `MIXING_SOUNDS_DIR`, set in `CMakeLists.txt`.
  - `load_mixing_sample()` converts a file that isn't in the call's format: stereo is mixed down with `stereo_to_mono()` first, then another rate goes through `resample()`. Each step only runs when the file needs it. More than 2 channels are rejected. `read_call_wav()` stays strict on purpose, so a test clip in the wrong format fails instead of being converted.
  - `load_mixing_samples()` runs `load_mixing_sample()` for every mixing object. A sound that fails is left out with its error kept, and the rest still load. `main.cpp` calls it once at startup and logs the errors, so a command never reads a file or resamples during a call.
  - They read files and allocate, so keep them off the RTP thread.
- `src/effects/sounds/` holds one `<object>.wav` per mixing object. The mixer loops them under the call, so a new sound must be:
  - PCM, no longer than `kMaxWavDurationSec`, and best converted to the call's format (mono at `OpusTranscoder::kSampleRate`) with ffmpeg. The loader converts channels and rate itself, but resampling slows startup and a stereo mix-down can leave the sound quieter than the others.
  - As loud as the others. Compare integrated loudness (LUFS) with ffmpeg's `ebur128` filter, not RMS, since RMS overrates low rumble.
  - Free of clicks where it wraps from its end back to its start. Crossfade the end into the start if it isn't.
  - dr_wav's implementation is compiled once, in the `dr_wav` target that `CMakeLists.txt` generates, so `src/` only includes `dr_wav.h`.
- Shared audio metrics such as `rms()`, `peak()` and `to_db()` live in `src/audio/AudioMetrics.hpp`. Use them instead of writing local copies, in tests too.
- `CallPipeline` (`src/call/CallPipeline.hpp`) carries one direction of a call: decode, encode, and back into the same RTP packet. `Bridge` owns two, one per direction. Call effects go between the decode and the encode.
  - Each effect is built once with `make_effect_as`, starts off, and is never replaced. The pipeline owns each as its own type (`pitch_`, `agc_`, `mixer_`), since commands change them through their own setters while `process()` runs. `effects_` points at the same effects, in the order `process()` runs them on each frame. It's set in the constructor and never changes, so `process()` runs it without a lock. `CallPipelineTests.cpp` checks the order:
    1. `PitchShift` shifts the partner's voice for the listener (`pitch <offset>`). It's first, so the AGC levels the voice as it's heard, which makes up for upward shifts coming out quieter when the AGC is on. While off it passes the audio through untouched.
    2. `AdaptiveAgc` levels the partner's voice (`agc <level>`). It's before the mixer, so it levels only the voice. It also gets PTT's silence, which holds its gain, so it isn't reset after PTT.
    3. `Mixer` plays the listener's `mixing <object>` sound, from the sounds it was given at startup. It's last, so the sound is neither shifted nor levelled, and its soft clip is the last step. A sound that didn't load is refused as not available.
  - PTT mutes the voice in the decode, before the effects, so nothing said during PTT gets into the audio they buffer.
  - The sound only plays under the partner's audio: a frame quieter than `kSilenceRms` (PTT, or a muted mic) pauses the mixer, so it gets no sound and the sound waits where it was. Silence is judged on the decoded frame, before the effects, because it comes from the partner, and a boost the AGC holds through a pause could lift digital silence over the threshold. So while pitch is on, the sound starts and stops up to `latency_samples()` before the shifted voice does.
  - One packet in gives one packet out with the same header, so sequence numbers and timestamps are never rewritten. PTT mutes the voice instead of dropping packets to keep it that way.
  - A payload that can't be decoded becomes silence. Invalid RTP is dropped. Never fall back to sending the original packet, because it could leak what was said during PTT.
  - It has its own `OpusTranscoder`, separate from `PTTHandler`'s, because Opus carries state between packets and `PTTHandler` skips late ones.
  - `apply_command()` is where an effect takes its voice command. It has a branch for every `EffectCommand`, and a new command doesn't compile until it gets one. It runs on the io thread while `process()` runs on the RTP thread.
  - `reset` puts every effect back the way it is at the start of a call: the AGC is turned off and reset, so its gain goes straight back to unity and it forgets the speech it heard, and the mixer is stopped. The pitch shift is only turned off, not reset: turning it off already brings the voice back on time within a frame, and dropping what it buffered would only add a click.
  - A new effect in the pipeline gets a member of its own type and a place in `effects_` in the constructor, and must be turned off in `reset_effects()` too.
- `RoomManager` (`src/call/RoomManager.hpp`) keeps track of who is in which two-person room. It only deals with IDs, so its tests need no WebRTC. `HttpRouter::start_call()` starts the call when the second user joins.
  - A room is for one call. When either user ends the call or disconnects, `Coordinator::disconnect_session()` closes it for both and its link is dead. It also closes the room of a creator who's still waiting.
  - A room nobody joins within `kRoomLifetime` expires. `Coordinator` starts a timer for each room and tells the creator with a `disconnect` whose status is `kExpired`. The timer isn't cancelled when the room closes, because `expire()` ignores closed and full rooms.
  - Its errors are also the statuses the frontend gets. A new one needs an HTTP code in `HttpRouter::make_room_error()` and a text in the frontend's `STATUS_TEXTS`.
  - A peer connection can report that it closed seconds after its call ended. So `on_peer_leave` only disconnects a user who's in a call. Otherwise it would close the room they've created since.
- Room IDs go in JSON bodies, never in the URL path. **Never send a user's session ID to anyone else.** The backend trusts the `session_id` in a request, so whoever has one can act as that user.
- `PeerConnection` opens the control channel (`kControlChannelLabel`) for each call: a reliable, ordered DataChannel that carries PTT, `stt_result` and `effects_update`. New messages that belong to a call go there too.
  - Automatic negotiation is off, because creating the channel would otherwise send the offer before everything is set up. `initialize_webrtc()` sends it last.
  - `PeerConnection` objects are reused for the user's next call, but the channel isn't. It gets its own copies of the callbacks, so a late event can't reach the next call.
  - `send_control_message()` must run on the io executor. It drops the message if the channel isn't open.
- `STTHandler` (`src/stt/STTHandler.hpp`) turns PTT clips into transcripts, for several users at the same time. It loads the grammar once, builds `kNumWorkers` workers at startup and runs them through one `STTQueue`. `transcribe_async()` is the only way in, so no clip skips the queue.
  - `STTWorker` (`src/stt/STTWorker.hpp`) transcribes one clip at a time: noise suppression, then Whisper with its VAD. It isn't thread-safe. Each worker has its own Whisper context, so each one adds a full copy of the model to memory. Workers share only the grammar, which is only read.
  - Keep `flash_attn` off in `STTWorker::create()`. With it on, leftovers from the previous clip can change a transcript, so one user's audio could make another user's command fail.
  - `STTQueue` (`src/stt/STTQueue.hpp`) shares the workers between sessions, with one thread per worker. Each session has its own queue, and the sessions wait in one line. After each clip, a session with more waiting goes to the back of the line, so nobody holds up the others.
  - Only one clip per session is transcribed at a time, and the next one waits until the previous callback returns. That keeps a user's commands in order, so callbacks must hand their work over quickly, like `Coordinator` does by posting to the io executor.
  - Don't replace the queue with a `boost::asio::strand` per session. A strand keeps the order, but runs its whole backlog before giving the thread back.
  - A session can have up to `kMaxWaitingClips` waiting. A clip over that is refused right away with `kTooManyWaiting`, which the user gets as an error `stt_result`. The waiting clips are never dropped, since skipping a command would change the user's final effects.
  - `STTQueue` gets the transcribing as functions, so `STTQueueTests.cpp` uses fakes and needs no model. The tests wait on semaphores, not sleeps. Run them under the TSan preset too after changing the queue.
- `StorageClient` (`src/storage/StorageClient.hpp`) sends call data as JSON to the storage service, one request at a time and in order, since a participant must be saved before their commands.
  - Calls must never depend on it. A request that fails, or comes when `kMaxWaiting` are waiting, is logged and dropped, never sent again.
  - Use it on the io executor only. `send()` returns right away.
  - It gets the sending as a function, so `StorageClientTests.cpp` uses a fake and needs no network. The real one is `send_http()`, which no test covers, so try it against the running service after changing it.
  - `kPort` and `kTimeout` depend on values in `storage-service/`. Their comments say which.
- `CallLog` (`src/storage/CallLog.hpp`) decides what is saved about a call, and sends it with `StorageClient`. It only deals with IDs, so its tests need no WebRTC.
  - Each call and participant gets a new ID, kept by session ID until `end_call()`. **Never send a session ID to the storage service.**
  - `HttpRouter::start_call()` starts a call in it, and `Coordinator::disconnect_session()` ends it, next to where the bridge is created and removed.
  - `disconnect_session()` gets an `EndReason` for the user who left: they pressed End (`handle_end_call`), their WebSocket or peer connection closed, or their peer connection failed. The other user is always saved as `partner_left`. Closing the peer connections reports a disconnect again, but by then the call is gone, so its end is saved once.
  - A voice command is saved for every `stt_result`, right after it's sent. `PTTHandler` measures the clip (`PTTHandler::Clip`), since it knows when PTT was released. The transcript isn't saved. One that's dropped because its call ended isn't saved either, so it can't end up in the user's next call.
  - `effect_events()` (`src/api/EffectEvents.hpp`) works out what a command changed, from the speaker's effects before and after it. `Coordinator::apply_command()` saves the result, after the command itself, since each event points to its command.
- `main.cpp` builds `STTHandler`, loads the mixing sounds, builds the managers, `StorageClient` and `Coordinator`, then runs one `io_context`.
- `Coordinator` owns the managers and `HttpRouter` and creates all the callbacks. Wire new components in there, not in `main` or the sessions. New HTTP endpoints go in `HttpRouter::route`. If a user can run into a new error status, give it a text in `STATUS_TEXTS` in `frontend/src/features/call/api/callApi.ts`.
- Errors are returned as `std::expected<T, std::string>`, not thrown. Classes that can fail to build use a private constructor plus a `static create(...)` that returns `std::expected`. Use `spdlog` for logging.
- Resource-owning classes delete copy and move.
- **Threading:** libdatachannel callbacks and the STT workers run on their own threads. `boost::asio::post` to the io executor before touching `WebsocketManager`, `PeerConnectionManager`, `BridgeManager` or `RoomManager`. They have no locks. HTTP requests are handled there one at a time, which is why two users can't take the last place in a room.
- Tunable numbers are `static constexpr` members with a comment saying why the value was chosen.

## Voice commands

- `CommandParser` turns a Whisper transcript into a canonical command such as `reset`, `agc <level>`, `mixing <object>` or `pitch <offset>`. The exact forms and ranges are documented in `CommandParser.hpp`.
- `CommandRouter` turns a canonical command into an `EffectCommand` (`SetAgc`, `SetPitch`, `SetMixing` or `ResetEffects`). It accepts only the exact forms `CommandParser` returns, and `CommandRouterTests.cpp` builds its inputs from the parser's output, so the two can't drift apart unnoticed.
- `Coordinator` sends `stt_result`, then applies the command through `BridgeManager` → `Bridge` → the speaker's incoming pipeline, all on the io thread. Every command changes only how the speaker hears their partner, so it goes to the pipeline carrying the partner's voice (`Bridge::incoming_pipeline()`). A transcript that's ready after its call ended is dropped, even if the user is already in a new call (`PTTHandler::call_alive_`).
- The speaker's effects live in their incoming pipeline (`CallPipeline::effect_state()`). After each command that reaches it, `Coordinator` sends only the speaker an `effects_update` with their full state and the pipeline's refusal, if any, which is meant for them. Each user also gets one when their control channel opens. A command that never reaches a pipeline (the call ended, or it has no pipeline) is a backend problem, so it stays in the logs.
- `grammars/commands.gbnf` (strict) and `commands-flexible.gbnf` limit what Whisper can output. `main.cpp` picks which one is used.
- **When the vocabulary changes, keep these in sync:**
  - New mixing object: add it to `CommandParser::kMixingObjects`, both `.gbnf` files and `SOUNDS` in `frontend/src/components/VoiceCommands.tsx`, and add its sound as `src/effects/sounds/<object>.wav`. The Whisper prompt picks it up from `kMixingObjects` automatically. `MixingSampleLoaderTests.cpp` fails if an object has no sound that loads.
  - New command or changed limit: update the parser, `CommandRouter`, `CallPipeline::apply_command()` (and `reset_effects()` for a new effect), both `.gbnf` files, the hardcoded example lines in `CommandParser::whisper_prompt()`, and `COMMANDS` in the frontend's `VoiceCommands.tsx`. A new effect also needs a field in `effects_update`, a tile in `EffectTiles.tsx`, and to be saved: `Storage::EffectType`, `effect_events()`, and `EFFECT_TYPES` in `storage-service/src/db/schema.ts` with a migration. `CommandRouter` takes new mixing objects from `kMixingObjects` on its own.

## Do not edit

- `src/ThirdParty/RtpCpp/`: vendored code.
