#!/bin/sh
# Runs inside the (untrusted) compile container. Builds the submission together
# with the engine runtime; the trusted wrapper is a separate, prebuilt binary.
exec g++ -O3 -std=c++17 -I/opt/hft/include \
  /opt/hft/engine/Shim.cpp /submission/submission.cpp \
  -o /build/engine -lpthread
