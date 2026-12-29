import { loadEnv, type Env } from '../src/config.ts';

// a database of its own on the same Postgres, so tests never touch saved calls
export const testEnv = (): Env => {
  const env = loadEnv();
  return { ...env, POSTGRES_DB: `${env.POSTGRES_DB}_test` };
};
