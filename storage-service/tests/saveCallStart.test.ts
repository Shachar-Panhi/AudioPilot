import { randomUUID } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { call, participant } from '../src/db/schema.ts';
import { testEnv } from './testDb.ts';
import { startServer } from './testServer.ts';

const STARTED_AT = '2026-01-01T12:00:00.123Z';

let server: Awaited<ReturnType<typeof startServer>>;
beforeAll(async () => { server = await startServer(testEnv()); });
afterAll(() => server.close());

const callStart = () => ({
  call_id: randomUUID(),
  started_at: STARTED_AT,
  participant_ids: [randomUUID(), randomUUID()],
});

const save = async (body: unknown) => {
  const response = await server.post('/api/save_call_start', body);
  return { code: response.status, body: await response.json() };
};

const savedCalls = (call_id: string) => server.db.select().from(call).where(eq(call.call_id, call_id));

test('saves the call and both participants', async () => {
  const packet = callStart();

  expect(await save(packet)).toEqual({ code: 200, body: { status: 'success' } });

  const started = new Date(STARTED_AT);
  expect(await savedCalls(packet.call_id))
    .toEqual([{ call_id: packet.call_id, started_at: started, ended_at: null }]);
  const participants = await server.db.select().from(participant).where(eq(participant.call_id, packet.call_id));
  expect(participants).toHaveLength(2);
  expect(participants).toEqual(expect.arrayContaining(packet.participant_ids.map((participant_id) => ({
    participant_id, call_id: packet.call_id, joined_at: started, left_at: null, end_reason: null,
  }))));
});

test.each([
  ['no body', ''],
  ['not JSON', 'not json'],
  ['a missing field', { ...callStart(), started_at: undefined }],
  ['an ID that is not a UUID', { ...callStart(), call_id: '1' }],
  ['a time without a time zone', { ...callStart(), started_at: '2026-01-01T12:00:00' }],
  ['one participant', { ...callStart(), participant_ids: [randomUUID()] }],
  ['three participants', { ...callStart(), participant_ids: [randomUUID(), randomUUID(), randomUUID()] }],
  ['an unknown field', { ...callStart(), session_id: randomUUID() }],
])('refuses %s', async (_name, body) => {
  expect(await save(body)).toEqual({ code: 400, body: { status: 'invalid_body' } });
});

test('saves nothing if a participant is rejected', async () => {
  const packet = callStart();
  const [id] = packet.participant_ids;

  expect(await save({ ...packet, participant_ids: [id, id] })).toEqual({ code: 409, body: { status: 'rejected' } });

  expect(await savedCalls(packet.call_id)).toEqual([]);
});

test('fails when the database is down', async () => {
  const broken = await startServer({ ...testEnv(), POSTGRES_PORT: 1 });
  const response = await broken.post('/api/save_call_start', callStart());
  await broken.close();

  expect(response.status).toBe(500);
});
