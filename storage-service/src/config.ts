import { existsSync } from 'node:fs';
import { z } from 'zod';

const ENV_FILE = new URL('../.env', import.meta.url);

const EnvSchema = z.object({
  POSTGRES_USER: z.string().min(1),
  POSTGRES_PASSWORD: z.string().min(1),
  POSTGRES_DB: z.string().min(1),
  POSTGRES_PORT: z.coerce.number().int().min(1).max(65535),
});

export type Env = z.infer<typeof EnvSchema>;

export const loadEnv = (): Env => {
  if (existsSync(ENV_FILE)) process.loadEnvFile(ENV_FILE);

  const env = EnvSchema.safeParse(process.env);
  if (!env.success) {
    throw new Error(`Copy .env.example to .env and fill it in.\n${z.prettifyError(env.error)}`);
  }
  return env.data;
};
