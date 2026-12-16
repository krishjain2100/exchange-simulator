# How it works

## Overview

```
browser ──> gateway ──> Redis queue ──> worker ──> sandbox containers
               │                          │               ▲
               └── source (S3 or Redis) ──┘               │ orders over TCP
                                                          │
                             bot nodes (Phase 1), load (Phase 2)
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
3. **Correctness.** 1,020 bots send about 1.7 million orders in 5 seconds: market makers, takers, cancel spammers, wash traders and others. The verifier replays the same orders through a reference engine. Every trade and the final book must match.
4. **Capacity.** The engine runs flat out through 3 million random orders, 5 to 12 times, with new orders each time. It stops once the best three runs score within 2% of each other. The best run sets the score.

After the last capacity run, the verifier checks the best one in the same way, and wrong results fail the whole submission. So skipping work while being timed gains nothing: the only run worth cheating in is the one that gets checked. A mistake in a slower run goes unnoticed.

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
2. puts it in shared memory
3. waits for the engine's fills and a "done" message
4. records the fills and, in the capacity phase, the time

The engine container has no network, no access to the results, a read-only filesystem, no Linux capabilities and limited memory, CPU and processes. It does not run as root.

The shared memory itself is treated as hostile. The wrapper keeps its own copy of all positions, copies each message before checking it, and ends the run if a message is impossible, such as more fills than the order's quantity.

### Known limits

- **Reading ahead.** In the capacity phase up to four orders wait in shared memory. A submission can look at the next three and load their data early. We tried it on L4 and L5, looking one and three orders ahead, and every version scored lower than the honest engine, by 2% to 40%. That was with the earlier capacity orders. With the current ones, only the L4 version that looks three ahead was measured again, and it scored 5% lower. A cleverer version might do better. Hiding the orders would mean sending them one at a time, which puts the judge's own overhead back into every score.
- **Shared kernel.** Containers are not a strong enough boundary for anonymous code. For open signups, add gVisor or small virtual machines.
- **Docker socket.** The worker holds it, which amounts to root on its host. Use a dedicated machine.
- **No accounts.** Anyone can submit under any team name. Only a better score replaces a team's best.

## Scoring

```
score = capacity / (1 + ln(1 + p99 / 1000))
```

Capacity is in orders per second and p99 is the `ProcessOrder` round trip in nanoseconds. Both come from the best run: other activity on the machine can only slow an engine down, so the best run is closest to what it can really do.

The capacity test is built so that only the engine affects the result:

- The whole load is received and logged before the clock starts, so the load generator is never the bottleneck.
- Up to four orders wait in front of the engine. It moves straight from one to the next instead of waiting for the judge.
- About 17,000 orders rest in the book throughout. Cancelling one is only cheap with a good index, which separates strong engines from weak ones.

The orders follow the main patterns of a real market: about 49% limit orders, 49% cancels and 2% market orders, with prices bunched around a middle price that moves, and most cancels aimed at recent orders. About 1 in 70 limit orders trades straight away. It is still a stress test: there are no quiet periods, and every instrument is equally busy.

### Cheats this stops

Both of these gave correct answers, so checking the trades did not catch them. They are in `tests/engines/`.

| Cheat | How it worked | What stops it | Score before | Score now |
|---|---|---|---|---|
| `early_ack` | Says "done", then does the work while the judge prepares the next order | An order's time runs from the previous "done" to its own, and the next order is already waiting, so there is no gap to hide work in | +64% | -3% |
| `memorizer` | Records its answers in the first run and replays them | Every run uses new random orders | +159% | -3% |

Scores are relative to L4, the honest engine both are built on. A 3% difference is within the noise, so the cheats now gain nothing measurable.

### How repeatable is it?

Five scores per engine, taken in turns, on a MacBook with Docker Desktop (5 virtual CPUs). The range is the gap between the highest and lowest score, relative to the average.

| | L3 | L4 | L5 |
|---|---|---|---|
| Average score | 3.5M | 7.7M | 18.2M |
| Range | 17% | 10% | 12% |

L5 beat L4 and L4 beat L3 in every round. Repeating runs evens out random noise, but not a machine that slows down: later the same day, the same engines ran around 10% slower for a while.

Treat engines within about 10% of each other as tied on a machine like this, or score them again in turns. `scripts/measure_capacity.js` repeats this measurement.

### The limit

An engine that does nothing takes about 36 ns per order on the same machine: the time to pass an order over and an answer back. No engine can score better than that. L5 takes about 48 ns, so most of its time is already the judge's. Telling much faster engines apart would need a cheaper way to hand over orders.

## Failures

A failed submission and a failed platform are handled differently.

- **Submission:** wrong results, a crash or an engine that is too slow is recorded on the job with the reason.
- **Platform:** a missing bot node or a Docker error puts the job back on the queue, up to three attempts in total.
- **Worker crash:** a running job holds a lease that its worker renews. If the worker dies, the lease runs out and another worker picks the job up after about a minute.

Each measured run has a number, and the message that ends a run carries it. One that arrives late can't end the next run.

## Scaling

- **Workers:** run one per machine. Two on the same machine would disturb each other's timings.
- **Bot nodes:** split the Phase 1 load with `FLEET_SHARDS=3 docker compose up --scale bot-node=3`.

A sandbox can only be reached from its own host, so each worker machine also needs its own bot nodes. Give each machine a different `BOT_POOL`, and point them all at the same Redis. Source storage is already shared, through S3 or Redis.

Compose sets up a single machine. A setup with several machines has not been tested.

### A machine for stable scores

Use Linux on dedicated hardware and keep the sandbox on its own cores. For example, with eight cores, set:

```
WRAPPER_CPUSET=4,5
ENGINE_CPUSET=6,7
```

Keep everything else on cores 0 to 3. Don't use the `isolcpus` boot option: Linux does not spread threads over isolated cores, so all of a container's threads can end up on one of them. Check with `lscpu -e` that the four cores are separate physical cores that share a cache.

Also set the CPU governor to `performance` and turn off hyper-threading and turbo.
