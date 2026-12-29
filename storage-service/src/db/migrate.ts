import { migrate } from 'drizzle-orm/node-postgres/migrator';
import { loadEnv } from '../config.ts';
import { createDb } from './client.ts';

const db = createDb(loadEnv());
await migrate(db, { migrationsFolder: 'migrations' });
await db.$client.end();
console.log('The database is up to date');
