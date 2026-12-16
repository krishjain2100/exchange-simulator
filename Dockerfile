# Sandbox image, used for three kinds of container (see worker/sandbox/):
# compiling a submission, running the engine, and running the trusted wrapper.
#
# Not Alpine: its memory allocator makes engines with two threads very slow.
FROM debian:trixie-slim AS base
RUN apt-get update \
    && apt-get install -y --no-install-recommends g++ libc6-dev \
    && rm -rf /var/lib/apt/lists/*

FROM base AS wrapper
COPY core/ /core/
RUN g++ -O3 -std=c++17 -I/core/include /core/src/*.cpp -o /wrapper -lpthread

FROM base
COPY core/include/ /opt/hft/include/
COPY core/engine/ /opt/hft/engine/
COPY core/compile.sh /opt/hft/compile.sh
COPY --from=wrapper /wrapper /opt/hft/wrapper
USER 10001:10001
WORKDIR /tmp
