import type { AddressInfo } from 'node:net';
import { afterEach, expect, test } from 'vitest';
import { createApp } from '../src/app.ts';
import type { Env } from '../src/config.ts';
import { createDb } from '../src/db/client.ts';
import { testEnv } from './testDb.ts';

const cleanups: (() => Promise<unknown>)[] = [];

afterEach(async () => {
  for (const cleanup of cleanups.splice(0)) await cleanup();
});

const getHealth = async (env: Env) => {
  const db = createDb(env);
  const server = createApp(db).listen(0, '127.0.0.1');
  cleanups.push(async () => server.close(), () => db.$client.end());
  await new Promise((resolve) => server.once('listening', resolve));

  const { port } = server.address() as AddressInfo;
  return fetch(`http://127.0.0.1:${port}/api/health`);
};

test('succeeds when the database answers', async () => {
  const response = await getHealth(testEnv());

  expect(response.status).toBe(200);
  expect(await response.json()).toEqual({ status: 'success' });
});

test('fails when the database is down', async () => {
  // nothing listens on port 1
  const response = await getHealth({ ...testEnv(), POSTGRES_PORT: 1 });

  expect(response.status).toBe(503);
  expect(await response.json()).toEqual({ status: 'database_unavailable' });
});
