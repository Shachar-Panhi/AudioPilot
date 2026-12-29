import { createApp } from './app.ts';
import { loadEnv } from './config.ts';
import { createDb } from './db/client.ts';

// this computer only, since the service has no login
const HOST = '127.0.0.1';
const PORT = 8081;

const app = createApp(createDb(loadEnv()));

app.listen(PORT, HOST, (error) => {
  if (error) throw error;
  console.log(`Storage service listening on http://${HOST}:${PORT}`);
});
