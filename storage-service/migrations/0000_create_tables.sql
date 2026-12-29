CREATE TABLE "call" (
	"call_id" uuid PRIMARY KEY NOT NULL,
	"started_at" timestamp with time zone NOT NULL,
	"ended_at" timestamp with time zone,
	CONSTRAINT "call_ended_at_check" CHECK ("call"."ended_at" >= "call"."started_at")
);
--> statement-breakpoint
CREATE TABLE "effect_event" (
	"event_id" uuid PRIMARY KEY NOT NULL,
	"participant_id" uuid NOT NULL,
	"command_id" uuid,
	"effect_type" text NOT NULL,
	"action" text NOT NULL,
	"parameters" jsonb DEFAULT '{}'::jsonb NOT NULL,
	"occurred_at" timestamp with time zone NOT NULL,
	CONSTRAINT "effect_event_effect_type_check" CHECK ("effect_event"."effect_type" in ('agc', 'pitch_shift', 'mixing')),
	CONSTRAINT "effect_event_action_check" CHECK ("effect_event"."action" in ('enable', 'disable', 'update'))
);
--> statement-breakpoint
CREATE TABLE "participant" (
	"participant_id" uuid PRIMARY KEY NOT NULL,
	"call_id" uuid NOT NULL,
	"joined_at" timestamp with time zone NOT NULL,
	"left_at" timestamp with time zone,
	"end_reason" text,
	CONSTRAINT "participant_left_at_check" CHECK ("participant"."left_at" >= "participant"."joined_at"),
	CONSTRAINT "participant_end_reason_check" CHECK ("participant"."end_reason" in ('hangup', 'disconnect', 'error', 'partner_left'))
);
--> statement-breakpoint
CREATE TABLE "voice_command" (
	"command_id" uuid PRIMARY KEY NOT NULL,
	"participant_id" uuid NOT NULL,
	"requested_at" timestamp with time zone NOT NULL,
	"audio_ms" integer NOT NULL,
	"ns_enabled" boolean NOT NULL,
	"stt_latency_ms" integer,
	"status" text NOT NULL,
	CONSTRAINT "voice_command_command_id_participant_id_unique" UNIQUE("command_id","participant_id"),
	CONSTRAINT "voice_command_audio_ms_check" CHECK ("voice_command"."audio_ms" >= 0),
	CONSTRAINT "voice_command_stt_latency_ms_check" CHECK ("voice_command"."stt_latency_ms" >= 0),
	CONSTRAINT "voice_command_status_check" CHECK ("voice_command"."status" in ('recognized', 'unrecognized', 'error'))
);
--> statement-breakpoint
ALTER TABLE "effect_event" ADD CONSTRAINT "effect_event_participant_id_participant_participant_id_fk" FOREIGN KEY ("participant_id") REFERENCES "public"."participant"("participant_id") ON DELETE no action ON UPDATE no action;--> statement-breakpoint
ALTER TABLE "effect_event" ADD CONSTRAINT "effect_event_command_fk" FOREIGN KEY ("command_id","participant_id") REFERENCES "public"."voice_command"("command_id","participant_id") ON DELETE no action ON UPDATE no action;--> statement-breakpoint
ALTER TABLE "participant" ADD CONSTRAINT "participant_call_id_call_call_id_fk" FOREIGN KEY ("call_id") REFERENCES "public"."call"("call_id") ON DELETE no action ON UPDATE no action;--> statement-breakpoint
ALTER TABLE "voice_command" ADD CONSTRAINT "voice_command_participant_id_participant_participant_id_fk" FOREIGN KEY ("participant_id") REFERENCES "public"."participant"("participant_id") ON DELETE no action ON UPDATE no action;--> statement-breakpoint
CREATE INDEX "effect_event_participant_id_occurred_at_index" ON "effect_event" USING btree ("participant_id","occurred_at");--> statement-breakpoint
CREATE INDEX "effect_event_command_id_index" ON "effect_event" USING btree ("command_id");--> statement-breakpoint
CREATE INDEX "participant_call_id_index" ON "participant" USING btree ("call_id");--> statement-breakpoint
CREATE INDEX "voice_command_participant_id_index" ON "voice_command" USING btree ("participant_id");