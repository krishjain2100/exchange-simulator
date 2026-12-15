#!/bin/bash
# Unit and native integration tests. Uses a throwaway Redis if Docker is running.
set -euo pipefail
cd "$(dirname "$0")/.."

if [ -z "${TEST_REDIS_URL:-}" ] && docker info > /dev/null 2>&1; then
    name="hft-test-redis-$$"
    docker run -d --rm --name "$name" -p 127.0.0.1::6379 redis:8-alpine > /dev/null
    trap 'docker stop "$name" > /dev/null' EXIT
    export TEST_REDIS_URL="redis://$(docker port "$name" 6379)"
    until docker exec "$name" redis-cli ping > /dev/null 2>&1; do sleep 0.2; done
fi
node --test --test-reporter=spec tests/*.test.js
