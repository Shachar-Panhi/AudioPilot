# Frontend

A single-page client for AudioPilot. Connect to the backend, call another session by ID, and hold the round button or Ctrl+Space to give a voice command. Results and errors pop up as toasts, and the activity log has everything.

Stack: React, TypeScript, Vite, Tailwind, axios (HTTP), zod (packet validation), react-toastify (toasts). There's no router, state library or test framework.

## Commands

Run from `frontend/`:

```sh
npm install
npm run dev      # Vite dev server. The backend must already be running
npm run build    # tsc -b && vite build. This is the type-check
npm run lint     # oxlint (react, typescript, oxc plugins)
```

Before finishing, `npm run lint` and `npm run build` must both pass.

To try a change by hand, open two tabs, press **Connect** in both, paste one tab's ID into the other, and press **Call**.

## Layout

| File | Role |
|---|---|
| `src/App.tsx` | The page: header and call card (one view per state). Passes the hardcoded backend URLs into `useCallSession`. |
| `src/features/call/useCallSession.ts` | The only hook components use. Connects the files below, and keeps the log, session, call and effects state. |
| `src/features/call/hooks/useSignaling.ts` | The WebSocket: opens and closes it, parses packets, sends packets. |
| `src/features/call/hooks/useMicrophone.ts` | Asks for the mic, mutes it, measures how loud it is and releases it. |
| `src/features/call/hooks/useControlChannel.ts` | The control channel: handles its messages and sends packets. |
| `src/features/call/hooks/usePushToTalk.ts` | The PTT keys, release tail and state. |
| `src/features/call/webrtc/peerConnection.ts` | One `RTCPeerConnection` per call: offer and answer, ICE, tracks. |
| `src/features/call/webrtc/opusSdp.ts` | Pins the Opus settings in the SDP answer. |
| `src/features/call/api/callApi.ts` | The HTTP calls, and the texts for their errors. |
| `src/features/call/toasts.tsx` | Shows, updates and clears the toasts, and picks each one's icon. |
| `src/features/call/constants.ts` | Audio and PTT settings. |
| `src/components/CallControls.tsx` | Mute, the hold button with its countdown, and End. |
| `src/components/VoiceBars.tsx` | The bars that follow the user's voice while they hold the button. |
| `src/components/EffectTiles.tsx` | One tile per effect, from `effects`. |
| `src/components/VoiceCommands.tsx` | The panel that lists the voice commands. |
| `src/components/Toasts.tsx` | Where the toasts appear: position, timing and look. |
| `src/components/MessageList.tsx` | The activity log, closed at first. Colours each entry by its `MessageType`. |
| `src/components/CallTimer.tsx`, `SessionId.tsx`, `icons.tsx` | The call's length, the user's ID with its Copy button, and the SVG icons. |
| `src/types/index.ts` | zod schemas for every packet, plus the `LogMessage` types. |
| `src/main.tsx`, `src/index.css` | Entry point. `index.css` loads Tailwind and the toast styles, and adds our own animations to Tailwind's theme. |

The files under `features/call/` don't import each other. `useCallSession` passes each one what it needs. The shared `constants.ts` is fine to import, and `peerConnection.ts` uses `opusSdp.ts`.

Leftovers from the Vite template, safe to ignore: `src/App.css` (empty, not imported), `src/assets/*`, `public/icons.svg`, `README.md`.

## Talking to the backend

The protocol is defined in `src/types/index.ts`, which must match `backend/src/api/types.hpp` field for field. Change both together.

| Direction | Transport | Payload |
|---|---|---|
| server → client | WebSocket | `{session_id}` on connect, SDP offer, ICE candidates, `api_response` (`action`: `match` / `disconnect`) |
| server → client | control channel | `stt_result`, `effects_update` |
| client → server | WebSocket | SDP answer, ICE candidates (both include `session_id`) |
| client → server | control channel | `ptt` (`active`: pressed or released) |
| client → server | HTTP POST | `/api/call` `{session_id, target_session_id}`, `/api/end_call` `{session_id}` |

HTTP replies hold a `status` field, and `'success'` means it worked. `STATUS_TEXTS` in `callApi.ts` has a plain text for each status a user can run into. One without a text is shown as it is.

These copies of backend values must match too:
- `PTT_MAX_SECONDS` in `constants.ts`: `PTTHandler::kMaxPttDurationSec`
- the sounds, limits and commands in `VoiceCommands.tsx`: `CommandParser.hpp`

### Matching incoming packets

`handlePacket` in `useSignaling.ts` tries each zod schema in turn and stops at the first match. **The order matters**: zod drops unknown keys, so `ConnectionPacketSchema` (`{session_id}`) would also match an SDP or ICE packet. It has to stay last. Control channel messages go through `handleControlMessage` in `useControlChannel.ts` instead.

When adding a packet type:
- give it a `type: z.literal('...')` field, like `stt_result`
- send it over the control channel if it belongs to a call. On the WebSocket, check it before the SDP, ICE and connection checks
- add the matching struct on the backend
- use `.nullable()` for a field that can be empty: the backend writes an empty `std::optional` as `null`, never leaves it out

`effects_update` is the user's full effect state (`null` means off), sent when the control channel opens and after each of their commands. `useCallSession` keeps it in `effects` for the UI. Its `error`, if any, is shown like other errors.

## WebRTC details

- **The backend sends the offer and the browser answers.** The browser never creates an offer.
- The backend creates the control channel too, and the browser gets it through `ondatachannel`. It opens a moment after the call starts, and `sendControlPacket` returns `false` until then, so `isInCall` isn't enough.
- `initCall()` creates the call's peer connection on `match`. When the offer arrives it's called again, and only waits for the mic, so the mic's track is added before answering.
- ICE candidates that arrive before `setRemoteDescription` are queued in `peerConnection.ts` and added after it. Keep that order.
- **A call can end during any `await`, and the next one may have started by then.** After waiting, check that `peerRef.current` is still the peer you started with, and drop the work if it isn't. `useMicrophone` does the same with a request number.
- **The SDP answer is rewritten on purpose** by `applyOpusSettings()` to pin the Opus settings: frame size, bitrate, channels, sample rate, CBR and DTX. Compare whole parameter names there, since `ptime` is also the end of `minptime`. The sender's `maxBitrate` is capped as well. The backend's Opus decoding (`OpusTranscoder`) and PTT packet handling depend on these settings, so change both sides together.
- `MIC_CONSTRAINTS` matches those Opus settings. `autoGainControl` is off, because the backend levels each listener's incoming voice with its own AGC, and two AGCs in a row fight. Turn it back on if users who don't use `agc` sound too quiet, or Whisper misses quiet commands.

## PTT

- Hold the round button or **Ctrl+Space** to start. Both go through `setPtt` in `usePushToTalk`.
- Keys: releasing either one stops it, and so does the window losing focus, because the key release then goes to another window. Repeats don't start it again, but they still need `preventDefault`, or releasing Space clicks the focused button, like End.
- Button: it captures the pointer, so letting go anywhere stops it. Plain Space works while it's focused.
- While PTT is on, `VoiceBars` covers Mute and End and shows the real mic level, so flat bars mean the mic isn't picking the user up. Don't animate them on their own.
- On release, the stop message is delayed by `PTT_RELEASE_TAIL_MS` so the end of the last word reaches the server. Pressing again inside that window cancels the stop and keeps the same recording going.
- PTT messages go over the control channel, and the backend doesn't confirm them. If the channel isn't open on start, PTT is turned back off in the UI.
- After `PTT_MAX_SECONDS` the backend ignores the audio, but PTT stays on until the stop message. The UI counts down the last `PTT_WARNING_SECONDS`, then asks the user to release.

## Mute

- Muting turns the mic's track off without releasing the mic. Every call starts unmuted.
- **Voice commands work while muted.** The track comes on for PTT only, which is safe because the partner gets silence from the backend during PTT. So it goes on after the start message, and off `MUTED_STOP_DELAY_MS` before the stop message. In any other order, the partner hears a muted user.

## UI

- Every voice command changes how the user hears their partner, never the other way around. Texts should make that clear.
- **Every `'received'` and `'error'` message is also a toast**, so write those in plain words. Technical details go in a `'system'` message, which only the log shows. `appendLog` takes a `ToastKind` for a toast that needs another icon.
- Call `clearToasts()` when a call starts or ends, or a new action makes the old toasts outdated.
- Releasing PTT shows "Working on it…", which stays until the next `showToast()` turns it into the result. So the backend has to answer every PTT stop.
- Import from `react-toastify/unstyled`. The normal import adds its styles outside our CSS layers, where they win over Tailwind classes.
- The call card has a minimum height, so the page doesn't jump when the state changes. If a view gets taller than that, raise it.
- The page is always dark. Its base colours are classes on `<html>` in `index.html`.
- Check changes in a narrow window too: the commands panel moves below the call card there.

## Code conventions

- **Long-lived state lives in `useCallSession`**, except `isConnected` (`useSignaling`), `isPttActive` (`usePushToTalk`) and `isMuted` (`useMicrophone`), which it passes on. Components get state and actions from it and keep only local UI state (input text, the "Copied" flag, the call timer, the PTT countdown).
- **Every value an async handler reads must also be kept in a ref** (`sessionIdRef`, `isInCallRef`, `pttActiveRef`, …), because WebSocket, control channel and timer callbacks would otherwise see stale state. When adding such state, update the ref and the `useState` together.
- Wrap functions the hooks return or use in `useCallback` with complete dependency lists. React Compiler isn't enabled, so nothing memoises for you. If `cleanupCall` or `closeSignaling` changed between renders, the unmount cleanup would run and drop the connection.
- Guard `setState` after `await` with `isMountedRef`. Before closing the WebSocket, set its `on*` handlers to `null`, as `closeSignaling` does.
- Show results to the user with `appendLog(text, type)`. Use `'sent'` for the user's actions, `'received'` for what the partner or server produced (like a recognised command), `'error'` for anything that went wrong, and `'system'` for details only the log needs. Errors are never thrown, and never shown with `alert`.
- Turn HTTP errors into text with `describeHttpError(err)` from `callApi.ts`.
- Parse every incoming packet with its zod schema. Don't use `as` casts or `any`.

## TypeScript and tooling

- `verbatimModuleSyntax` is on, so type-only imports must use `import type` / `{ type X }`.
- `erasableSyntaxOnly` is on, so `enum`, `namespace` and constructor parameter properties aren't allowed. Use string-literal unions instead, like `MessageType`.
- `noUnusedLocals` and `noUnusedParameters` turn unused code into build errors.
- No Prettier is configured, so match the formatting of the surrounding code.
- **Tailwind is configured in CSS** (`@import "tailwindcss"` in `index.css`, through `@tailwindcss/postcss`) and finds classes on its own. `tailwind.config.js` is a leftover that isn't loaded, so editing it does nothing. Style with utility classes in JSX, and don't add CSS files. Only what classes can't do, like `@keyframes`, goes in the `@theme` block of `index.css`.
