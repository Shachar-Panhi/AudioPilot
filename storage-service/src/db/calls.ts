import type { CallStart } from '../packets.ts';
import type { Db } from './client.ts';
import { call, participant } from './schema.ts';

// in one transaction, so there's never a call without its participants
export const saveCallStart = (db: Db, { call_id, started_at, participant_ids }: CallStart) =>
  db.transaction(async (tx) => {
    await tx.insert(call).values({ call_id, started_at });
    // both join when the call starts. a creator who waits in the room isn't in a call yet
    await tx.insert(participant).values(
      participant_ids.map((participant_id) => ({ participant_id, call_id, joined_at: started_at })),
    );
  });
