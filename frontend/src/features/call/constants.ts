// keep recording briefly after release so the end of the last word reaches the server. with 250ms, recordings
// often ended right after the last word and came out garbled
export const PTT_RELEASE_TAIL_MS = 450;
// while muted, the mic goes off this much before the server is told to stop. without it, audio that was still on
// its way arrived after the stop, and the partner heard a short blip
export const MUTED_STOP_DELAY_MS = 100;

// the server ignores anything said after this. must match PTTHandler::kMaxPttDurationSec in the backend
export const PTT_MAX_SECONDS = 10;
// when the countdown shows up
export const PTT_WARNING_SECONDS = 5;

// how long an invite link works if nobody uses it. must match RoomManager::kRoomLifetime in the backend
export const INVITE_LIFETIME = '1 hour';

// the backend's Opus decoding and PTT depend on these, so change both sides together
export const SAMPLE_RATE = 16000;
export const CHANNEL_COUNT = 1;
export const FRAME_MS = 20;
export const MAX_BITRATE = 64000;

export const MIC_CONSTRAINTS: MediaTrackConstraints = {
  sampleRate: SAMPLE_RATE,
  channelCount: CHANNEL_COUNT,
  echoCancellation: true,
  noiseSuppression: true,
  // off: the server levels each listener's incoming voice, and two AGCs in a row fight
  autoGainControl: false,
};
