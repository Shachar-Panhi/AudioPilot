import { z } from 'zod';

// what the backend sends. must match backend/src/storage/types.hpp field for field.
// strict, so a field the other side doesn't know fails instead of getting lost

const TimeSchema = z.iso.datetime().transform((time) => new Date(time));

export const CallStartSchema = z.strictObject({
  call_id: z.uuid(),
  started_at: TimeSchema,
  participant_ids: z.tuple([z.uuid(), z.uuid()]),
});

export type CallStart = z.infer<typeof CallStartSchema>;
