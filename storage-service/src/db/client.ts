import { drizzle } from 'drizzle-orm/node-postgres';
import { Pool } from 'pg';
import type { Env } from '../config.ts';

// so a request fails instead of hanging when Postgres doesn't answer
const TIMEOUT_MS = 3000;

export const createDb = (env: Env) => {
  const pool = new Pool({
    host: '127.0.0.1',
    port: env.POSTGRES_PORT,
    user: env.POSTGRES_USER,
    password: env.POSTGRES_PASSWORD,
    database: env.POSTGRES_DB,
    connectionTimeoutMillis: TIMEOUT_MS,
    query_timeout: TIMEOUT_MS,
  });
  // without a listener, Postgres stopping would crash the process. the pool opens a new connection when it needs one
  pool.on('error', (error) => console.error(`Lost a database connection: ${error.message}`));

  return drizzle({ client: pool });
};

export type Db = ReturnType<typeof createDb>;
