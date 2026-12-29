import { randomUUID } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { COMMAND_STATUSES, voiceCommand } from '../src/db/schema.ts';
import { testEnv } from './testDb.ts';
import { startServer } from './testServer.ts';

const REQUESTED_AT = '2026-01-01T12:01:00.123Z';

let server: Awaited<ReturnType<typeof startServer>>;
let participant_id: string;
beforeAll(async () => {
  server = await startServer(testEnv());
  participant_id = randomUUID();
  await server.post('/api/save_call_start', {
    call_id: randomUUID(), started_at: '2026-01-01T12:00:00Z', participant_ids: [participant_id, randomUUID()],
  });
});
afterAll(() => server.close());

const command = () => ({
  command_id: randomUUID(),
  participant_id,
  requested_at: REQUESTED_AT,
  audio_ms: 2150,
  ns_enabled: true,
  stt_latency_ms: 420 as number | null,
  status: 'recognized',
});

const save = async (body: unknown) => {
  const response = await server.post('/api/save_voice_command', body);
  return { code: response.status, body: await response.json() };
};

const saved = (command_id: string) =>
  server.db.select().from(voiceCommand).where(eq(voiceCommand.command_id, command_id));

test('saves a voice command', async () => {
  const packet = command();

  expect(await save(packet)).toEqual({ code: 200, body: { status: 'success' } });

  expect(await saved(packet.command_id)).toEqual([{ ...packet, requested_at: new Date(REQUESTED_AT) }]);
});

test.each(COMMAND_STATUSES)('accepts the status %s', async (status) => {
  const packet = { ...command(), status };

  expect(await save(packet)).toMatchObject({ code: 200 });

  expect(await saved(packet.command_id)).toMatchObject([{ status }]);
});

test('accepts an empty clip that was never transcribed', async () => {
  const packet = { ...command(), audio_ms: 0, stt_latency_ms: null, status: 'unrecognized' };

  expect(await save(packet)).toMatchObject({ code: 200 });

  expect(await saved(packet.command_id)).toMatchObject([{ audio_ms: 0, stt_latency_ms: null }]);
});

test('refuses a participant that was never saved', async () => {
  expect(await save({ ...command(), participant_id: randomUUID() }))
    .toEqual({ code: 409, body: { status: 'rejected' } });
});

test.each([
  ['an unknown status', { status: 'ignored' }],
  ['a negative clip length', { audio_ms: -1 }],
  ['a clip length with a fraction', { audio_ms: 1.5 }],
  ['a missing latency', { stt_latency_ms: undefined }],
  ['the transcript text', { text: 'pitch minus six' }],
])('refuses %s', async (_name, values) => {
  const packet = { ...command(), ...values };

  expect(await save(packet)).toEqual({ code: 400, body: { status: 'invalid_body' } });
});
