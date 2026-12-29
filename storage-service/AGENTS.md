# Storage service

The service that will save call data in Postgres. The C++ backend will send it over HTTP, and nothing else talks to the database. So far it has the tables and a health check, and nothing is saved yet.

Stack: Node, TypeScript, Express, Drizzle, zod, Vitest. Only Postgres runs in Docker.

## Commands

Run from `storage-service/`. The first time:

```sh
npm install
cp .env.example .env   # then set a password
```

```sh
npm run db:up        # start Postgres and wait until it's ready
npm run db:migrate   # create or update the tables. does nothing if they're up to date
npm run dev          # start the service, and restart it when a file changes
npm test             # Postgres must be running
npm run typecheck
npm run lint
npm run db:generate  # write a migration after changing src/db/schema.ts
npm run db:down      # stop Postgres. the data stays
```

Before finishing, `npm run typecheck`, `npm run lint` and `npm test` must all pass.

`docker compose down -v` also deletes the data. The user, password and database name in `.env` are only used when the volume is first created, so changing them later needs that too.

## Layout

| File | Role |
|---|---|
| `src/index.ts` | Starts the server. The address and port are here. The backend's copy of the port is `StorageClient::kPort`. |
| `src/app.ts` | The Express app and its endpoints. It takes the database as a parameter, so tests can pass their own. |
| `src/config.ts` | Reads and checks `.env`. |
| `src/db/client.ts` | The Postgres connection pool and Drizzle. |
| `src/db/schema.ts` | The tables, and the values their text columns allow. |
| `src/db/migrate.ts` | Runs the migrations. This is `npm run db:migrate`. |
| `migrations/` | The SQL generated from the schema, and Drizzle's own files in `meta/`. |
| `drizzle.config.ts` | Tells `db:generate` where the schema and the migrations are. |
| `docker-compose.yml` | Postgres. It reads `.env` too. |

## Tables

`call` → `participant` → `voice_command` → `effect_event`. Each one belongs to the one before it. An `effect_event` also belongs directly to its participant, since its command can be empty.

- To change a table, edit `schema.ts`, run `npm run db:generate -- --name <what_changed>` and commit the new migration with it. Never edit a migration that's already committed: databases that ran it won't run it again.
- The backend creates all the IDs and times, so the tables don't generate any.
- **Never save a session ID.** Whoever has one can act as that user.
- Give a constraint its own name if the generated one is too long for Postgres, which cuts it off.

## Conventions

- Node runs the `.ts` files directly, so there's no build step. Imports need the `.ts` ending, and syntax that Node can't just strip, like `enum`, doesn't work. `npm run typecheck` catches both.
- Replies hold a `status` field, and `'success'` means it worked, like in the backend's API.
- It has no login, so the service and Postgres must only listen on localhost.
- Postgres can stop at any time. A request then fails with an error status, and the service keeps running.

## Testing

- Tests go in `tests/` and use a real Postgres, in a separate database (`testEnv()`), so they never touch saved calls. Never use `loadEnv()` in a test.
- `tests/globalSetup.ts` creates that database again on every run and fills it with the real migrations. Tests share it, so each one inserts its own rows with new IDs.
- Check which constraint rejected a row, not only that it was rejected.
