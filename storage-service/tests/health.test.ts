import { expect, test } from 'vitest';
import type { Env } from '../src/config.ts';
import { testEnv } from './testDb.ts';
import { startServer } from './testServer.ts';

const getHealth = async (env: Env) => {
  const server = await startServer(env);
  const response = await server.get('/api/health');
  const body = await response.json();
  await server.close();
  return { code: response.status, body };
};

test('succeeds when the database answers', async () => {
  expect(await getHealth(testEnv())).toEqual({ code: 200, body: { status: 'success' } });
});

test('fails when the database is down', async () => {
  // nothing listens on port 1
  expect(await getHealth({ ...testEnv(), POSTGRES_PORT: 1 }))
    .toEqual({ code: 503, body: { status: 'database_unavailable' } });
});
