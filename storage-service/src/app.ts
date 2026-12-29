import { sql } from 'drizzle-orm';
import express from 'express';
import type { Db } from './db/client.ts';

export const createApp = (db: Db) => {
  const app = express();

  app.get('/api/health', async (_req, res) => {
    try {
      await db.execute(sql`select 1`);
      res.json({ status: 'success' });
    } catch (error) {
      console.error('Health check failed:', error);
      res.status(503).json({ status: 'database_unavailable' });
    }
  });

  return app;
};
