# Exchange Simulator

A judge for C++ matching engines. Upload a `.cpp` file; the platform checks that it matches orders correctly, measures how fast it is, and ranks it on a leaderboard.

[How it works](docs/architecture.pdf) covers the design, scoring, measurements and known limits.

## Run it

You need Docker.

```bash
docker compose up --build      # http://localhost:3000
```

Uploaded engines are kept in Redis unless you set `S3_BUCKET_NAME`. See [.env.example](.env.example) for all settings.

For development, `./start_cluster.sh` runs the services directly, with a hot-reloading frontend on http://localhost:5173. It needs Node 22, g++ and Docker, and reads your settings from `.env`.

## Write an engine

Implement [`ExchangeEngine`](core/include/ExchangeEngine.h) and define `CreateEngine()`.

- Match on price, then arrival order. Orders don't always arrive in `sequence_id` order.
- A cancel carries the target's `sequence_id` in its `price` field.
- Reject an order that would trade against the same `client_id`.
- Drop an order whose `sequence_id` was already seen.
- Call `Telemetry::ReportTrade()` for every fill, inside `ProcessOrder()`.

Prices stay below 65,536.

Two optional features can make an engine faster:

- **Two threads.** `ProcessOrder()` gets one order at a time unless you override `Threads()` and `ThreadFor()`. Then each order goes to the thread you pick, usually by instrument. [two_threads.cpp](tests/engines/two_threads.cpp) shows how.
- **Looking ahead.** [`LookAhead::Peek()`](core/include/LookAhead.h) shows up to 63 of the orders that come next, so you can load their data early. [look_ahead.cpp](tests/engines/look_ahead.cpp) shows how.

The [examples](examples/) go from naive to fast. L1 is correct but too slow to finish the capacity phase; L5 is close to the fastest the judge can measure.

## Test

```bash
./scripts/test.sh        # unit and native integration tests
node tests/e2e.js        # against a running stack; includes cheating engines
node scripts/measure_capacity.js 5 examples/L4.cpp examples/L5.cpp   # how repeatable are scores?
```

After editing `docs/architecture.tex`, run `./scripts/build_docs.sh` to update the PDF. It needs [tectonic](https://tectonic-typesetting.github.io).

## Layout

| Path | Contents |
|---|---|
| `core/` | C++ that runs in the sandbox: the trusted wrapper (`src`), the engine runtime (`engine`) and shared headers (`include`) |
| `native/` | C++ tools that run outside it: bot fleet, verifier |
| `worker/` | Job runner, with `phases/`, `sandbox/` and `load/` |
| `bot_node/` | Starts the bot fleet on request |
| `gateway/` | API and web page |
| `shared/` | Queue, storage and scoring |
| `examples/` | Sample engines |
| `tests/` | Tests, including hostile engines |
| `data/`, `build/` | Generated; not in git |
