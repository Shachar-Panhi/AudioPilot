# AudioPilot

Voice-controlled audio calls. Two browsers join a WebRTC call through a C++ backend. While a user holds push-to-talk (PTT), their audio is transcribed with Whisper and parsed into a voice command (e.g. `pitch -6`, `mixing rain`) instead of being sent to their partner.

- `backend/`: C++ server (Boost.Beast, libdatachannel, whisper.cpp). See [backend/AGENTS.md](backend/AGENTS.md).
- `frontend/`: React + TypeScript + Vite client. See [frontend/AGENTS.md](frontend/AGENTS.md).
- `storage-service/`: Node + TypeScript service that saves call data in Postgres. The backend sends it the data. See [storage-service/AGENTS.md](storage-service/AGENTS.md).

## How the pieces connect

1. The frontend opens a WebSocket to the backend and gets a `session_id`. SDP and ICE signaling runs over that socket. The address is set in `backend/src/api/Listener.cpp` and `frontend/src/App.tsx`.
2. Calls start in two-person rooms. One user creates a room and sends its invite link, and the call starts when a second user joins. This goes over HTTP on the same address: `POST /api/create_room`, `/api/join_room`, `/api/end_call`. PTT press and release go over a WebRTC DataChannel, the control channel, which each user has with the backend during a call.
3. The backend bridges two peers. It decodes each one's Opus audio, encodes it again and sends it to the other, so effects can change it in between. While a user holds PTT, their partner gets silence.
4. While PTT is active, audio goes to `PTTHandler` → `STTHandler` (a queue per user, then noise suppression + Whisper) → `CommandParser`. The result goes back over the control channel as an `stt_result` packet, and a recognised command changes how the speaker hears their partner. The speaker then gets an `effects_update` with all their effects.
5. The backend sends each call's start and end, its voice commands and its effect changes to the storage service over HTTP (`CallLog` → `StorageClient`). Calls work the same without the storage service, but aren't saved.

## Cross-cutting rules

- **Docs never copy values that can change.** That means tunables, timings, ports, versions and limits. Point to the constant or file that holds them, and follow this rule when editing any AGENTS.md.
- **Wire format lives in two places.** The structs in `backend/src/api/types.hpp` and the zod schemas in `frontend/src/types/index.ts` must match field for field. Change both together. The same goes for what the backend sends to the storage service: `backend/src/storage/types.hpp` and `storage-service/src/packets.ts`.
- **Comments are short, simple and to the point.** One line where possible. Say *why*, not what the code already says. Don't comment obvious code. Only update an existing comment when it has become outdated.
- **Every new backend feature gets Catch2 unit tests**, written in the same change. They go in `backend/tests/`. See [backend/AGENTS.md](backend/AGENTS.md#testing). The frontend has no tests, so check frontend changes by linting, building and running the app.

## Git

- Branches: `<issue-number>-<short-kebab-description>`, e.g. `25-implement-logic-for-transcribed-commands`. PRs target `main`.
- Commit messages: `<Type> - <Capitalised description>`, where Type is `Feat`, `Fix` or `Refactor`.
  e.g. `Fix - Merged the 3 PTT vectors into 1 vector with reference sizes`
