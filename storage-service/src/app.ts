import { sql } from 'drizzle-orm';
import express from 'express';
import { saveCallEnd, saveCallStart, saveEffectEvent, saveVoiceCommand } from './db/calls.ts';
import type { Db } from './db/client.ts';
import { handleError } from './errors.ts';
import { CallEndSchema, CallStartSchema, EffectEventSchema, VoiceCommandSchema } from './packets.ts';

export const createApp = (db: Db) => {
  const app = express();
  app.use(express.json());

  app.get('/api/health', async (_req, res) => {
    try {
      await db.execute(sql`select 1`);
      res.json({ status: 'success' });
    } catch (error) {
      console.error('Health check failed:', error);
      res.status(503).json({ status: 'database_unavailable' });
    }
  });

  app.post('/api/save_call_start', async (req, res) => {
    await saveCallStart(db, CallStartSchema.parse(req.body));
    res.json({ status: 'success' });
  });

  app.post('/api/save_call_end', async (req, res) => {
    await saveCallEnd(db, CallEndSchema.parse(req.body));
    res.json({ status: 'success' });
  });

  app.post('/api/save_voice_command', async (req, res) => {
    await saveVoiceCommand(db, VoiceCommandSchema.parse(req.body));
    res.json({ status: 'success' });
  });

  app.post('/api/save_effect_event', async (req, res) => {
    await saveEffectEvent(db, EffectEventSchema.parse(req.body));
    res.json({ status: 'success' });
  });

  app.use(handleError);

  return app;
};
