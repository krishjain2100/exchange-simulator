# How it works

## Overview

```
browser ──> gateway ──> Redis queue ──> worker ──> sandbox containers
               │                          │               ▲
               └── source (S3 or Redis) ──┘               │ orders over TCP
                                                          │
                             bot nodes (Phase 1), replay (Phase 2)
```

| Service | Job |
|---|---|
| Gateway | Accepts submissions; serves the leaderboard and web page |
| Redis | Job queue, job records, leaderboard |
| Worker | Takes one job at a time, runs the sandbox, verifies and scores |
| Bot node | Runs the bot fleet that loads the engine in Phase 1 |

## Life of a submission

1. The gateway stores the source and queues the job.
2. A worker claims the job and compiles the source in a container with no network.
3. **Correctness.** 1,020 bots send about 2 million orders in 10 seconds: market makers, takers, cancel spammers, wash traders and others. The verifier replays the same orders through a reference engine. Every trade and the final book must match.
4. **Capacity.** The engine runs flat out through a recorded file of 3 million orders, five times. This sets the score.
5. **Steady load.** Orders arrive at a fixed rate that rises until the engine falls behind. The result is shown on the leaderboard but not scored.

The verifier also checks every capacity run and the highest steady level, so an engine can't skip work while it is being timed.

## Trust

A submission can do anything inside its own process, so nothing that matters lives there.

```
            wrapper container                         engine container
bots ─TCP─> port, clock, order log,    ── order ───>  runtime shim + submission
            trade log, results         <── fills ───
                                    shared memory
```

For each order, the wrapper:

1. writes the order to its own log
2. starts the clock and puts the order in shared memory
3. waits for the engine's fills and a "done" message
4. stops the clock and records the fills

The engine container has no network, no access to the results, a read-only filesystem, no Linux capabilities and limited memory, CPU and processes. It does not run as root.

The shared memory itself is treated as hostile. The wrapper keeps its own copy of all positions, copies each message before checking it, and ends the run if a message is impossible, such as more fills than the order's quantity.

### Known limits

- **Early acknowledgement.** A submission could replace the runtime shim and acknowledge an order before finishing it. Its throughput would still be honest, because the next order has to wait, but its latency could look better than it is.
- **Shared kernel.** Containers are not a strong enough boundary for anonymous code. For open signups, add gVisor or small virtual machines.
- **Docker socket.** The worker holds it, which amounts to root on its host. Use a dedicated machine.
- **No accounts.** Anyone can submit under any team name. Only a better score replaces a team's best.

## Scoring

```
score = capacity / (1 + ln(1 + p99 / 1000))
```

Capacity is in orders per second and p99 is the `ProcessOrder` round trip in nanoseconds. Each is the best value over the five runs: other activity on the machine can only slow an engine down, so the best run is closest to what it can really do.

The capacity test is built so that only the engine affects the result:

- The whole file is queued before the clock starts, so the load generator is never the bottleneck and there is no upper limit.
- Every engine gets exactly the same order sequence.
- About 20,000 orders rest in the book throughout. Cancelling one is only cheap with a good index, which separates strong engines from weak ones.

Both numbers include the trip through shared memory. It costs every engine the same, but it narrows the gap between very fast ones.

### How repeatable is it?

Measured by scoring two example engines six times each, on a MacBook with Docker Desktop (5 virtual CPUs) and other containers running. The variation is the gap between the highest and lowest score, relative to the average.

| | L4 | L3 |
|---|---|---|
| Score range | 2.42M to 2.76M | 1.89M to 2.33M |
| Variation | 13% | 20% |
| Variation with pinned cores | 14% | 7% |

L4 beat L3 in every round. On a machine like this, treat two engines within about 20% of each other as tied. Dedicated hardware should do better, but that has not been measured.

### Steady load

Levels are multiples of 20,000 orders per second. The search tries 4x, 8x and so on up to 32x, then every level in the gap below the first failure. A level counts if two of three attempts pass.

An attempt fails if, on three checks in a row, more than 3,000 orders are queued or an order takes over 5 µs. There is one check per 1,000 orders. It also fails if orders go missing, or if the replay delivered less than 90% of its target.

*Ack latency* is measured here: from reading an order off the socket to the engine finishing it, including time spent queued.

All limits are in [shared/benchmarkConfig.js](../shared/benchmarkConfig.js).

## Failures

A failed submission and a failed platform are handled differently.

- **Submission:** wrong results, a crash or a timeout is recorded on the job with the reason.
- **Platform:** a missing bot node or a Docker error puts the job back on the queue, up to three attempts in total.
- **Worker crash:** a running job holds a lease that its worker renews. If the worker dies, the lease runs out and another worker picks the job up after about a minute.

Each measured run has a number, and the message that ends a run carries it. One that arrives late can't end the next run.

## Scaling

- **Workers:** run one per machine. Two on the same machine would disturb each other's timings.
- **Bot nodes:** split the Phase 1 load with `FLEET_SHARDS=3 docker compose up --scale bot-node=3`.

A sandbox can only be reached from its own host, so each worker machine also needs its own bot nodes. Give each machine a different `BOT_POOL`, and point them all at the same Redis. Source storage is already shared, through S3 or Redis.

Compose sets up a single machine. A setup with several machines has not been tested.

### A machine for stable scores

Use Linux on dedicated hardware and reserve cores for the sandbox. For example, with eight cores, boot with `isolcpus=4-7` and set:

```
WRAPPER_CPUSET=4,5
ENGINE_CPUSET=6,7
```

Also set the CPU governor to `performance` and turn off hyper-threading and turbo.
