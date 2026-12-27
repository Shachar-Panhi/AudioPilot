# Frontend

A single-page test console for AudioPilot. Connect to the backend, call another session by ID, and hold Ctrl+Space to send a voice command. Everything shows up in a scrolling log.

Stack: React, TypeScript, Vite, Tailwind, axios (HTTP), zod (packet validation). There's no router, state library or test framework.

## Commands

Run from `frontend/`:

```sh
npm install
npm run dev      # Vite dev server. The backend must already be running
npm run build    # tsc -b && vite build. This is the type-check
npm run lint     # oxlint (react, typescript, oxc plugins)
```

Before finishing, `npm run lint` and `npm run build` must both pass.

To try a change by hand, open two tabs, press **Connect to Server** in both, paste one tab's session ID into the other, and press **Call**.

## Layout

| File | Role |
|---|---|
| `src/App.tsx` | UI and layout. Passes the hardcoded backend URLs into `useCallSession`. |
| `src/features/call/useCallSession.ts` | The only hook components use. Connects the files below, and keeps the log, session, call and effects state. |
| `src/features/call/hooks/useSignaling.ts` | The WebSocket: opens and closes it, parses packets, sends packets. |
| `src/features/call/hooks/useMicrophone.ts` | Asks for the mic and releases it. |
| `src/features/call/hooks/useControlChannel.ts` | The control channel: handles its messages and sends packets. |
| `src/features/call/hooks/usePushToTalk.ts` | The PTT keys, release tail and state. |
| `src/features/call/webrtc/peerConnection.ts` | One `RTCPeerConnection` per call: offer and answer, ICE, tracks. |
| `src/features/call/webrtc/opusSdp.ts` | Pins the Opus settings in the SDP answer. |
| `src/features/call/api/callApi.ts` | The HTTP calls. |
| `src/features/call/constants.ts` | Audio and PTT settings. |
| `src/components/MessageList.tsx` | The log view. Colours each entry by its `MessageType`. |
| `src/types/index.ts` | zod schemas for every packet, plus the `LogMessage` types. |
| `src/main.tsx`, `src/index.css` | Entry point. `index.css` only has `@import "tailwindcss"`. |

The files under `features/call/` don't import each other. `useCallSession` passes each one what it needs. The shared `constants.ts` is fine to import, and `peerConnection.ts` uses `opusSdp.ts`.

Leftovers from the Vite template, safe to ignore: `src/App.css` (empty, not imported), `src/assets/*`, `README.md`.

## Talking to the backend

The protocol is defined in `src/types/index.ts`, which must match `backend/src/api/types.hpp` field for field. Change both together.

| Direction | Transport | Payload |
|---|---|---|
| server → client | WebSocket | `{session_id}` on connect, SDP offer, ICE candidates, `api_response` (`action`: `match` / `disconnect`) |
| server → client | control channel | `stt_result`, `effects_update` |
| client → server | WebSocket | SDP answer, ICE candidates (both include `session_id`) |
| client → server | control channel | `ptt` (`active`: pressed or released) |
| client → server | HTTP POST | `/api/call` `{session_id, target_session_id}`, `/api/end_call` `{session_id}` |

HTTP replies hold a `status` field, and `'success'` means it worked.

### Matching incoming packets

`handlePacket` in `useSignaling.ts` tries each zod schema in turn and stops at the first match. **The order matters**: zod drops unknown keys, so `ConnectionPacketSchema` (`{session_id}`) would also match an SDP or ICE packet. It has to stay last. Control channel messages go through `handleControlMessage` in `useControlChannel.ts` instead.

When adding a packet type:
- give it a `type: z.literal('...')` field, like `stt_result`
- send it over the control channel if it belongs to a call. On the WebSocket, check it before the SDP, ICE and connection checks
- add the matching struct on the backend
- use `.nullable()` for a field that can be empty: the backend writes an empty `std::optional` as `null`, never leaves it out

`effects_update` is the user's full effect state (`null` means off), sent when the control channel opens and after each of their commands. `useCallSession` keeps it in `effects` for the UI. Its `error`, if any, is logged like other errors.

## WebRTC details

- **The backend sends the offer and the browser answers.** The browser never creates an offer.
- The backend creates the control channel too, and the browser gets it through `ondatachannel`. It opens a moment after the call starts, and `sendControlPacket` returns `false` until then, so `isInCall` isn't enough.
- `initCall()` creates the call's peer connection on `match`. When the offer arrives it's called again, and only waits for the mic, so the mic's track is added before answering.
- ICE candidates that arrive before `setRemoteDescription` are queued in `peerConnection.ts` and added after it. Keep that order.
- **A call can end during any `await`, and the next one may have started by then.** After waiting, check that `peerRef.current` is still the peer you started with, and drop the work if it isn't. `useMicrophone` does the same with a request number.
- **The SDP answer is rewritten on purpose** by `applyOpusSettings()` to pin the Opus settings: frame size, bitrate, channels, sample rate, CBR and DTX. Compare whole parameter names there, since `ptime` is also the end of `minptime`. The sender's `maxBitrate` is capped as well. The backend's Opus decoding (`OpusTranscoder`) and PTT packet handling depend on these settings, so change both sides together.
- `MIC_CONSTRAINTS` matches those Opus settings. `autoGainControl` is off, because the backend levels each listener's incoming voice with its own AGC, and two AGCs in a row fight. Turn it back on if users who don't use `agc` sound too quiet, or Whisper misses quiet commands.

## PTT

- Hold **Ctrl+Space** to start. Releasing either key stops it, and so does the window losing focus, because the key release then goes to another window. `e.repeat` is ignored.
- On release, the stop message is delayed by `PTT_RELEASE_TAIL_MS` so the end of the last word reaches the server. Pressing again inside that window cancels the stop and keeps the same recording going.
- PTT messages go over the control channel, and the backend doesn't confirm them. If the channel isn't open on start, PTT is turned back off in the UI.

## Code conventions

- **Long-lived state lives in `useCallSession`**, except `isConnected` (`useSignaling`) and `isPttActive` (`usePushToTalk`), which it passes on. Components get state and actions from it and keep only local UI state (input text, the "Copied" flag).
- **Every value an async handler reads must also be kept in a ref** (`sessionIdRef`, `isInCallRef`, `pttActiveRef`, …), because WebSocket, control channel and timer callbacks would otherwise see stale state. When adding such state, update the ref and the `useState` together.
- Wrap functions the hooks return or use in `useCallback` with complete dependency lists. React Compiler isn't enabled, so nothing memoises for you. If `cleanupCall` or `closeSignaling` changed between renders, the unmount cleanup would run and drop the connection.
- Guard `setState` after `await` with `isMountedRef`. Before closing the WebSocket, set its `on*` handlers to `null`, as `closeSignaling` does.
- Show results to the user with `appendLog(text, type)`. Use `'sent'` for the user's actions, `'received'` for what the partner or server produced (like a recognised command), and `'system'` for status and errors. Errors are logged, never thrown, and never shown with `alert`.
- Turn HTTP errors into text with `describeHttpError(err)` from `callApi.ts`.
- Parse every incoming packet with its zod schema. Don't use `as` casts or `any`.

## TypeScript and tooling

- `verbatimModuleSyntax` is on, so type-only imports must use `import type` / `{ type X }`.
- `erasableSyntaxOnly` is on, so `enum`, `namespace` and constructor parameter properties aren't allowed. Use string-literal unions instead, like `MessageType`.
- `noUnusedLocals` and `noUnusedParameters` turn unused code into build errors.
- No Prettier is configured, so match the formatting of the surrounding code.
- **Tailwind is configured in CSS** (`@import "tailwindcss"` in `index.css`, through `@tailwindcss/postcss`) and finds classes on its own. `tailwind.config.js` is a leftover that isn't loaded, so editing it does nothing. Style with utility classes in JSX, and don't add CSS files.
