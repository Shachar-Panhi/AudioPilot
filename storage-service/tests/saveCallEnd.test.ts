import { randomUUID } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { call, END_REASONS, participant } from '../src/db/schema.ts';
import { testEnv } from './testDb.ts';
import { startServer } from './testServer.ts';

const STARTED_AT = '2026-01-01T12:00:00.000Z';
const ENDED_AT = '2026-01-01T12:05:00.123Z';

let server: Awaited<ReturnType<typeof startServer>>;
beforeAll(async () => { server = await startServer(testEnv()); });
afterAll(() => server.close());

const startCall = async () => {
  const call_id = randomUUID();
  const participant_ids = [randomUUID(), randomUUID()] as const;
  await server.post('/api/save_call_start', { call_id, started_at: STARTED_AT, participant_ids });
  return { call_id, participant_ids };
};

const callEnd = ({ call_id, participant_ids: [leaver, partner] }: Awaited<ReturnType<typeof startCall>>) => ({
  call_id,
  ended_at: ENDED_AT,
  participants: [
    { participant_id: leaver, end_reason: 'hangup' },
    { participant_id: partner, end_reason: 'partner_left' },
  ],
});

const save = async (body: unknown) => {
  const response = await server.post('/api/save_call_end', body);
  return { code: response.status, body: await response.json() };
};

const savedCall = async (call_id: string) =>
  (await server.db.select().from(call).where(eq(call.call_id, call_id)))[0];

const savedParticipant = async (participant_id: string) =>
  (await server.db.select().from(participant).where(eq(participant.participant_id, participant_id)))[0];

test('saves when the call ended, and why for each participant', async () => {
  const started = await startCall();
  const [leaver, partner] = started.participant_ids;

  expect(await save(callEnd(started))).toEqual({ code: 200, body: { status: 'success' } });

  const ended = new Date(ENDED_AT);
  expect(await savedCall(started.call_id)).toMatchObject({ ended_at: ended });
  expect(await savedParticipant(leaver)).toMatchObject({ left_at: ended, end_reason: 'hangup' });
  expect(await savedParticipant(partner)).toMatchObject({ left_at: ended, end_reason: 'partner_left' });
});

test.each(END_REASONS)('accepts the reason %s', async (end_reason) => {
  const started = await startCall();
  const packet = callEnd(started);
  packet.participants[0].end_reason = end_reason;

  expect(await save(packet)).toMatchObject({ code: 200 });

  expect(await savedParticipant(started.participant_ids[0])).toMatchObject({ end_reason });
});

test('changes no other call', async () => {
  const other = await startCall();

  await save(callEnd(await startCall()));

  expect(await savedCall(other.call_id)).toMatchObject({ ended_at: null });
  expect(await savedParticipant(other.participant_ids[0])).toMatchObject({ left_at: null, end_reason: null });
});

test('refuses a call that was never saved', async () => {
  const unknown = { call_id: randomUUID(), participant_ids: [randomUUID(), randomUUID()] as const };

  expect(await save(callEnd(unknown))).toEqual({ code: 404, body: { status: 'not_found' } });
});

test("saves nothing if a participant is from another call", async () => {
  const started = await startCall();
  const other = await startCall();
  const packet = callEnd({ ...started, participant_ids: [started.participant_ids[0], other.participant_ids[0]] });

  expect(await save(packet)).toEqual({ code: 404, body: { status: 'not_found' } });

  expect(await savedCall(started.call_id)).toMatchObject({ ended_at: null });
  expect(await savedParticipant(started.participant_ids[0])).toMatchObject({ left_at: null });
  expect(await savedParticipant(other.participant_ids[0])).toMatchObject({ left_at: null });
});

test('refuses an end before the start', async () => {
  const packet = { ...callEnd(await startCall()), ended_at: '2026-01-01T11:59:59Z' };

  expect(await save(packet)).toEqual({ code: 409, body: { status: 'rejected' } });
});

test('refuses an unknown reason', async () => {
  const packet = callEnd(await startCall());
  packet.participants[0].end_reason = 'bored';

  expect(await save(packet)).toEqual({ code: 400, body: { status: 'invalid_body' } });
});
