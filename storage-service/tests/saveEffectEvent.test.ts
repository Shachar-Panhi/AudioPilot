import { randomUUID } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { afterAll, beforeAll, expect, test } from 'vitest';
import { effectEvent } from '../src/db/schema.ts';
import { testEnv } from './testDb.ts';
import { startServer } from './testServer.ts';

const OCCURRED_AT = '2026-01-01T12:01:00.123Z';

let server: Awaited<ReturnType<typeof startServer>>;
const participant_id = randomUUID();
const partner_id = randomUUID();
const command_id = randomUUID();
beforeAll(async () => {
  server = await startServer(testEnv());
  await server.post('/api/save_call_start', {
    call_id: randomUUID(), started_at: '2026-01-01T12:00:00Z', participant_ids: [participant_id, partner_id],
  });
  await server.post('/api/save_voice_command', {
    command_id, participant_id, requested_at: '2026-01-01T12:00:59Z', audio_ms: 1500, ns_enabled: true,
    stt_latency_ms: 420, status: 'recognized',
  });
});
afterAll(() => server.close());

const event = () => ({
  event_id: randomUUID(),
  participant_id,
  command_id: command_id as string | null,
  effect_type: 'pitch_shift',
  action: 'enable',
  parameters: { semitones: -6 } as Record<string, unknown>,
  occurred_at: OCCURRED_AT,
});

const save = async (body: unknown) => {
  const response = await server.post('/api/save_effect_event', body);
  return { code: response.status, body: await response.json() };
};

const saved = (event_id: string) =>
  server.db.select().from(effectEvent).where(eq(effectEvent.event_id, event_id));

test('saves an effect change with its command', async () => {
  const packet = event();

  expect(await save(packet)).toEqual({ code: 200, body: { status: 'success' } });

  expect(await saved(packet.event_id)).toEqual([{ ...packet, occurred_at: new Date(OCCURRED_AT) }]);
});

test.each([
  ['agc', 'update', { level: 50 }],
  ['mixing', 'enable', { object: 'rain' }],
  ['pitch_shift', 'disable', {}],
])('saves the parameters of %s %s', async (effect_type, action, parameters) => {
  const packet = { ...event(), effect_type, action, parameters };

  expect(await save(packet)).toMatchObject({ code: 200 });

  const [row] = await saved(packet.event_id);
  expect(row).toMatchObject({ effect_type, action });
  expect(row.parameters).toEqual(parameters);
});

test('saves a change without a command', async () => {
  const packet = { ...event(), command_id: null };

  expect(await save(packet)).toMatchObject({ code: 200 });

  expect(await saved(packet.event_id)).toMatchObject([{ command_id: null }]);
});

test.each([
  ["another participant's command", { participant_id: partner_id }],
  ['a command that was never saved', { command_id: randomUUID() }],
])('refuses %s', async (_name, values) => {
  const packet = { ...event(), ...values };

  expect(await save(packet)).toEqual({ code: 409, body: { status: 'rejected' } });

  expect(await saved(packet.event_id)).toEqual([]);
});

test.each([
  ['an unknown effect', { effect_type: 'pitch' }],
  ['an unknown action', { action: 'reset' }],
  ['missing parameters', { parameters: undefined }],
  ['a parameter that is null', { parameters: { semitones: null } }],
  ['a missing command', { command_id: undefined }],
])('refuses %s', async (_name, values) => {
  expect(await save({ ...event(), ...values })).toEqual({ code: 400, body: { status: 'invalid_body' } });
});
