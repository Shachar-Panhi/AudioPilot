import { sql } from 'drizzle-orm';
import { migrate } from 'drizzle-orm/node-postgres/migrator';
import { loadEnv } from '../src/config.ts';
import { createDb } from '../src/db/client.ts';
import { testEnv } from './testDb.ts';

// runs once before all the tests, so every run starts with empty tables and tests the real migrations
export default async () => {
  const name = sql.identifier(testEnv().POSTGRES_DB);
  const mainDb = createDb(loadEnv());
  await mainDb.execute(sql`drop database if exists ${name} with (force)`);
  await mainDb.execute(sql`create database ${name}`);
  await mainDb.$client.end();

  const testDb = createDb(testEnv());
  await migrate(testDb, { migrationsFolder: 'migrations' });
  await testDb.$client.end();
};
