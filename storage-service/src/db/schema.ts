import { sql, type SQL } from 'drizzle-orm';
import { boolean, check, foreignKey, index, integer, jsonb, pgTable, text, timestamp, unique, uuid, type AnyPgColumn } from 'drizzle-orm/pg-core';

export const END_REASONS = ['hangup', 'disconnect', 'error', 'partner_left'] as const;
export const COMMAND_STATUSES = ['recognized', 'unrecognized', 'error'] as const;
export const EFFECT_TYPES = ['agc', 'pitch_shift', 'mixing'] as const;
export const EFFECT_ACTIONS = ['enable', 'disable', 'update'] as const;

const timestamptz = () => timestamp({ withTimezone: true });

// raw, because a check can't hold query parameters. only for the fixed lists above
const oneOf = (column: AnyPgColumn, values: readonly string[]): SQL =>
  sql`${column} in (${sql.raw(values.map((value) => `'${value}'`).join(', '))})`;

export const call = pgTable('call', {
  call_id: uuid().primaryKey(),
  started_at: timestamptz().notNull(),
  // null while the call runs, or if the engine stopped during it
  ended_at: timestamptz(),
}, (table) => [
  check('call_ended_at_check', sql`${table.ended_at} >= ${table.started_at}`),
]);

export const participant = pgTable('participant', {
  // new for each call. never the user's session ID, which works like a password
  participant_id: uuid().primaryKey(),
  call_id: uuid().notNull().references(() => call.call_id),
  joined_at: timestamptz().notNull(),
  left_at: timestamptz(),
  end_reason: text({ enum: END_REASONS }),
}, (table) => [
  check('participant_left_at_check', sql`${table.left_at} >= ${table.joined_at}`),
  check('participant_end_reason_check', oneOf(table.end_reason, END_REASONS)),
  index().on(table.call_id),
]);

export const voiceCommand = pgTable('voice_command', {
  command_id: uuid().primaryKey(),
  participant_id: uuid().notNull().references(() => participant.participant_id),
  // when PTT was released
  requested_at: timestamptz().notNull(),
  audio_ms: integer().notNull(),
  ns_enabled: boolean().notNull(),
  // from the PTT release to the transcript. null if the clip was never transcribed
  stt_latency_ms: integer(),
  status: text({ enum: COMMAND_STATUSES }).notNull(),
}, (table) => [
  check('voice_command_audio_ms_check', sql`${table.audio_ms} >= 0`),
  check('voice_command_stt_latency_ms_check', sql`${table.stt_latency_ms} >= 0`),
  check('voice_command_status_check', oneOf(table.status, COMMAND_STATUSES)),
  // for effect_event's foreign key
  unique().on(table.command_id, table.participant_id),
  index().on(table.participant_id),
]);

export const effectEvent = pgTable('effect_event', {
  event_id: uuid().primaryKey(),
  participant_id: uuid().notNull().references(() => participant.participant_id),
  // null if it was changed from the control panel
  command_id: uuid(),
  effect_type: text({ enum: EFFECT_TYPES }).notNull(),
  action: text({ enum: EFFECT_ACTIONS }).notNull(),
  parameters: jsonb().notNull().default({}),
  occurred_at: timestamptz().notNull(),
}, (table) => [
  check('effect_event_effect_type_check', oneOf(table.effect_type, EFFECT_TYPES)),
  check('effect_event_action_check', oneOf(table.action, EFFECT_ACTIONS)),
  // both columns, so an event can't point to another participant's command
  foreignKey({
    // the generated name is longer than Postgres allows
    name: 'effect_event_command_fk',
    columns: [table.command_id, table.participant_id],
    foreignColumns: [voiceCommand.command_id, voiceCommand.participant_id],
  }),
  index().on(table.participant_id, table.occurred_at),
  index().on(table.command_id),
]);
