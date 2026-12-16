#!/bin/bash
# Runs the services directly on this machine, for development. Redis, the bots
# and the sandboxes run in Docker. Ctrl+C stops everything.
set -euo pipefail
cd "$(dirname "$0")"

export REDIS_URL="${REDIS_URL:-redis://127.0.0.1:6379}"
export DOCKER_NET=hft-dev
services=()

say() { echo "[Cluster] $*"; }

cleanup() {
    trap - SIGINT SIGTERM
    say "Shutting down..."
    # Services first: the worker hands its job back to Redis on the way out.
    kill "${services[@]}" 2>/dev/null || true
    wait "${services[@]}" 2>/dev/null || true
    docker stop hft-bots hft-redis > /dev/null 2>&1 || true
    exit 0
}
trap cleanup SIGINT SIGTERM

# start <directory> <command>...
start() {
    local dir=$1
    shift
    (cd "$dir" && exec "$@") &
    services+=($!)
}

wait_for_docker() {
    docker info > /dev/null 2>&1 && return
    say "Starting Docker Desktop..."
    open -a Docker > /dev/null 2>&1 || true
    for _ in $(seq 45); do
        docker info > /dev/null 2>&1 && return
        sleep 2
    done
    say "Docker is not running. Start it and try again."
    exit 1
}

wait_for_docker
for dir in worker gateway/backend gateway/frontend; do
    [ -d "$dir/node_modules" ] || (cd "$dir" && npm ci)
done

say "Building..."
docker build -q -t hft-sandbox . > /dev/null
docker build -q -t hft-bots -f bot_node/Dockerfile . > /dev/null
scripts/build_native.sh verifier

say "Starting..."
docker network inspect "$DOCKER_NET" > /dev/null 2>&1 || docker network create "$DOCKER_NET" > /dev/null
docker rm -f hft-redis hft-bots > /dev/null 2>&1 || true # left over from a crash
# Only reachable from this machine: this Redis has no password.
docker run -d --rm --name hft-redis --network "$DOCKER_NET" -p 127.0.0.1:6379:6379 \
    redis:8-alpine > /dev/null
until docker exec hft-redis redis-cli ping > /dev/null 2>&1; do sleep 0.2; done
# In a container next to the sandboxes, because a thousand connections through
# Docker Desktop's port forwarding can bring it down.
docker run -d --rm --name hft-bots --network "$DOCKER_NET" -e REDIS_URL=redis://hft-redis:6379 \
    hft-bots > /dev/null

start gateway/backend node server.js
start worker node worker.js
start gateway/frontend npm run dev

say "Ready: http://localhost:5173 (API on http://localhost:3000). Ctrl+C to stop."
wait
