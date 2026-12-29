# Storage service

The service that will save call data in Postgres. The C++ backend will send it over HTTP, and nothing else talks to the database. So far it only has a health check.

Stack: Node, TypeScript, Express, Drizzle, zod, Vitest. Only Postgres runs in Docker.

## Commands

Run from `storage-service/`. The first time:

```sh
npm install
cp .env.example .env   # then set a password
```

```sh
npm run db:up      # start Postgres and wait until it's ready
npm run dev        # start the service, and restart it when a file changes
npm test           # Postgres must be running
npm run typecheck
npm run lint
npm run db:down    # stop Postgres. the data stays
```

Before finishing, `npm run typecheck`, `npm run lint` and `npm test` must all pass.

`docker compose down -v` also deletes the data. The user, password and database name in `.env` are only used when the volume is first created, so changing them later needs that too.

## Layout

| File | Role |
|---|---|
| `src/index.ts` | Starts the server. The address and port are here. |
| `src/app.ts` | The Express app and its endpoints. It takes the database as a parameter, so tests can pass their own. |
| `src/config.ts` | Reads and checks `.env`. |
| `src/db/client.ts` | The Postgres connection pool and Drizzle. |
| `docker-compose.yml` | Postgres. It reads `.env` too. |

## Conventions

- Node runs the `.ts` files directly, so there's no build step. Imports need the `.ts` ending, and syntax that Node can't just strip, like `enum`, doesn't work. `npm run typecheck` catches both.
- Replies hold a `status` field, and `'success'` means it worked, like in the backend's API.
- It has no login, so the service and Postgres must only listen on localhost.
- Postgres can stop at any time. A request then fails with an error status, and the service keeps running.
