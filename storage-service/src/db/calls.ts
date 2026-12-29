import { and, eq } from 'drizzle-orm';
import { NotFoundError } from '../errors.ts';
import type { CallEnd, CallStart, EffectEvent, VoiceCommand } from '../packets.ts';
import type { Db } from './client.ts';
import { call, effectEvent, participant, voiceCommand } from './schema.ts';

// in one transaction, so there's never a call without its participants
export const saveCallStart = (db: Db, { call_id, started_at, participant_ids }: CallStart) =>
  db.transaction(async (tx) => {
    await tx.insert(call).values({ call_id, started_at });
    // both join when the call starts. a creator who waits in the room isn't in a call yet
    await tx.insert(participant).values(
      participant_ids.map((participant_id) => ({ participant_id, call_id, joined_at: started_at })),
    );
  });

// in one transaction too. fails if the start of the call was never saved
export const saveCallEnd = (db: Db, { call_id, ended_at, participants }: CallEnd) =>
  db.transaction(async (tx) => {
    const calls = await tx.update(call).set({ ended_at }).where(eq(call.call_id, call_id));
    if (calls.rowCount === 0) throw new NotFoundError(`no call ${call_id}`);

    for (const { participant_id, end_reason } of participants) {
      const saved = await tx.update(participant).set({ left_at: ended_at, end_reason })
        .where(and(eq(participant.participant_id, participant_id), eq(participant.call_id, call_id)));
      if (saved.rowCount === 0) throw new NotFoundError(`no participant ${participant_id} in call ${call_id}`);
    }
  });

export const saveVoiceCommand = (db: Db, command: VoiceCommand) => db.insert(voiceCommand).values(command);

export const saveEffectEvent = (db: Db, event: EffectEvent) => db.insert(effectEvent).values(event);
