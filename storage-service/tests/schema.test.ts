import { randomUUID } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { afterAll, describe, expect, test } from 'vitest';
import { createDb } from '../src/db/client.ts';
import { call, effectEvent, participant, voiceCommand } from '../src/db/schema.ts';
import { testEnv } from './testDb.ts';

const db = createDb(testEnv());
afterAll(() => db.$client.end());

const START = new Date('2026-01-01T12:00:00Z');
const BEFORE_START = new Date('2026-01-01T11:59:59Z');
const AFTER_START = new Date('2026-01-01T12:05:00Z');

// a value TypeScript wouldn't allow, to see that the database rejects it too
const UNKNOWN = 'unknown' as never;

// each one inserts a valid row, with some of its values replaced, and returns its ID
const insertCall = async (values: Partial<typeof call.$inferInsert> = {}) => {
  const call_id = randomUUID();
  await db.insert(call).values({ call_id, started_at: START, ...values });
  return call_id;
};

const insertParticipant = async (values: Partial<typeof participant.$inferInsert> = {}) => {
  const participant_id = randomUUID();
  const call_id = values.call_id ?? await insertCall();
  await db.insert(participant).values({ participant_id, joined_at: START, ...values, call_id });
  return participant_id;
};

const insertCommand = async (values: Partial<typeof voiceCommand.$inferInsert> = {}) => {
  const command_id = randomUUID();
  const participant_id = values.participant_id ?? await insertParticipant();
  await db.insert(voiceCommand).values({
    command_id, requested_at: START, audio_ms: 1500, ns_enabled: true, status: 'recognized', ...values, participant_id,
  });
  return command_id;
};

const insertEvent = async (values: Partial<typeof effectEvent.$inferInsert> = {}) => {
  const event_id = randomUUID();
  const participant_id = values.participant_id ?? await insertParticipant();
  await db.insert(effectEvent).values({
    event_id, effect_type: 'pitch_shift', action: 'enable', occurred_at: START, ...values, participant_id,
  });
  return event_id;
};

// Drizzle wraps the Postgres error, which names the rule that was broken
const expectRejected = (insert: Promise<unknown>, constraint: string) =>
  expect(insert).rejects.toMatchObject({ cause: { constraint } });

test('saves a call with a participant, a command and its effect', async () => {
  const call_id = await insertCall({ ended_at: AFTER_START });
  const participant_id = await insertParticipant({ call_id, left_at: AFTER_START, end_reason: 'partner_left' });
  const command_id = await insertCommand({ participant_id, stt_latency_ms: 300 });
  const event_id = await insertEvent({ participant_id, command_id, parameters: { semitones: -6 } });

  expect(await db.select().from(effectEvent).where(eq(effectEvent.event_id, event_id))).toEqual([{
    event_id, participant_id, command_id, effect_type: 'pitch_shift', action: 'enable',
    parameters: { semitones: -6 }, occurred_at: START,
  }]);
});

describe('call', () => {
  test('rejects an end before its start', () =>
    expectRejected(insertCall({ ended_at: BEFORE_START }), 'call_ended_at_check'));
});

describe('participant', () => {
  test('rejects leaving before joining', () =>
    expectRejected(insertParticipant({ left_at: BEFORE_START }), 'participant_left_at_check'));

  test('rejects an unknown end reason', () =>
    expectRejected(insertParticipant({ end_reason: UNKNOWN }), 'participant_end_reason_check'));

  test('rejects a call that does not exist', () =>
    expectRejected(insertParticipant({ call_id: randomUUID() }), 'participant_call_id_call_call_id_fk'));
});

describe('voice_command', () => {
  test('rejects an unknown status', () =>
    expectRejected(insertCommand({ status: UNKNOWN }), 'voice_command_status_check'));

  test('rejects a negative clip length', () =>
    expectRejected(insertCommand({ audio_ms: -1 }), 'voice_command_audio_ms_check'));

  test('rejects a negative latency', () =>
    expectRejected(insertCommand({ stt_latency_ms: -1 }), 'voice_command_stt_latency_ms_check'));
});

describe('effect_event', () => {
  test('needs no command, and has empty parameters by default', async () => {
    const event_id = await insertEvent();

    const [event] = await db.select().from(effectEvent).where(eq(effectEvent.event_id, event_id));
    expect(event).toMatchObject({ command_id: null, parameters: {} });
  });

  test('rejects an unknown effect', () =>
    expectRejected(insertEvent({ effect_type: UNKNOWN }), 'effect_event_effect_type_check'));

  test('rejects an unknown action', () =>
    expectRejected(insertEvent({ action: UNKNOWN }), 'effect_event_action_check'));

  test("rejects another participant's command", async () => {
    const command_id = await insertCommand();

    await expectRejected(insertEvent({ command_id }), 'effect_event_command_fk');
  });
});
