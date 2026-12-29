import { z } from 'zod';
import { COMMAND_STATUSES, END_REASONS } from './db/schema.ts';

// what the backend sends. must match backend/src/storage/types.hpp field for field.
// strict, so a field the other side doesn't know fails instead of getting lost

const TimeSchema = z.iso.datetime().transform((time) => new Date(time));

export const CallStartSchema = z.strictObject({
  call_id: z.uuid(),
  started_at: TimeSchema,
  participant_ids: z.tuple([z.uuid(), z.uuid()]),
});

export type CallStart = z.infer<typeof CallStartSchema>;

const ParticipantEndSchema = z.strictObject({
  participant_id: z.uuid(),
  end_reason: z.enum(END_REASONS),
});

export const CallEndSchema = z.strictObject({
  call_id: z.uuid(),
  ended_at: TimeSchema,
  participants: z.tuple([ParticipantEndSchema, ParticipantEndSchema]),
});

export type CallEnd = z.infer<typeof CallEndSchema>;

export const VoiceCommandSchema = z.strictObject({
  command_id: z.uuid(),
  participant_id: z.uuid(),
  requested_at: TimeSchema,
  audio_ms: z.int().nonnegative(),
  ns_enabled: z.boolean(),
  stt_latency_ms: z.int().nonnegative().nullable(),
  status: z.enum(COMMAND_STATUSES),
});

export type VoiceCommand = z.infer<typeof VoiceCommandSchema>;
