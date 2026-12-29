import type { AddressInfo } from 'node:net';
import { createApp } from '../src/app.ts';
import type { Env } from '../src/config.ts';
import { createDb } from '../src/db/client.ts';

// the real app on a free port. close it when the test is done
export const startServer = async (env: Env) => {
  const db = createDb(env);
  const server = createApp(db).listen(0, '127.0.0.1');
  await new Promise((resolve) => server.once('listening', resolve));
  const { port } = server.address() as AddressInfo;
  const url = `http://127.0.0.1:${port}`;

  return {
    db,
    get: (path: string) => fetch(url + path),
    post: (path: string, body: unknown) => fetch(url + path, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: typeof body === 'string' ? body : JSON.stringify(body),
    }),
    close: async () => {
      server.close();
      await db.$client.end();
    },
  };
};
