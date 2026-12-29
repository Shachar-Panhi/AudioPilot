import { z } from 'zod';

export const ConnectionPacketSchema = z.object({
  session_id: z.string(),
});

export const SdpPacketSchema = z.object({
  session_id: z.string(),
  sdp: z.string(),
});

export type SdpPacket = z.infer<typeof SdpPacketSchema>;

export const IcePacketSchema = z.object({
  session_id: z.string(),
  candidate: z.string(),
  sdpMid: z.string().nullable().optional(),
});

export type IcePacket = z.infer<typeof IcePacketSchema>;

export const ApiRequestPacketSchema = z.object({
  action: z.string(),
});

// sent over the control channel when the user presses or releases PTT
export const PttPacketSchema = z.object({
  type: z.literal('ptt'),
  active: z.boolean(),
});

export type PttPacket = z.infer<typeof PttPacketSchema>;

export const SttResultPacketSchema = z.object({
  type: z.literal('stt_result'),
  status: z.enum(['success', 'error']),
  text: z.string(),
  // canonical command ("pitch -6"), empty when the transcript isn't a recognised command
  command: z.string(),
});

// the user's full effect state, sent only to them. null means off
export const EffectsUpdatePacketSchema = z.object({
  type: z.literal('effects_update'),
  agc: z.number().int().nullable(),
  pitch: z.number().int().nullable(),
  mixing: z.string().nullable(),
  // why their last command wasn't applied
  error: z.string().nullable(),
});

export type EffectState = Omit<z.infer<typeof EffectsUpdatePacketSchema>, 'type' | 'error'>;

export const ApiResponsePacketSchema = z.object({
  type: z.string(),
  action: z.string(),
  status: z.string(),
});

// the reply to /api/create_room
export const CreateRoomResponseSchema = z.object({
  status: z.string(),
  room_id: z.string(),
});

export type MessageType = 'sent' | 'received' | 'system' | 'error';

export interface LogMessage {
  id: number;
  text: string;
  type: MessageType;
}

export type AppendLog = (text: string, type: MessageType) => void;

export interface MicMeter {
  // RMS of the last moment, 0 to 1
  readLevel: () => number;
  close: () => void;
}
