import { defineConfig } from 'drizzle-kit';

// only for generating migrations. src/db/migrate.ts runs them
export default defineConfig({
  dialect: 'postgresql',
  schema: './src/db/schema.ts',
  out: './migrations',
});
