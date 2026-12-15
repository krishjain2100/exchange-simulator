# Sandbox image, used for three kinds of container (see worker/sandbox/):
# compiling a submission, running the engine, and running the trusted wrapper.
FROM alpine:3.22 AS wrapper
RUN apk add --no-cache g++
COPY core/ /core/
RUN g++ -O3 -std=c++17 -I/core/include /core/src/*.cpp -o /wrapper -lpthread

FROM alpine:3.22
RUN apk add --no-cache g++
COPY core/include/ /opt/hft/include/
COPY core/engine/ /opt/hft/engine/
COPY core/compile.sh /opt/hft/compile.sh
COPY --from=wrapper /wrapper /opt/hft/wrapper
USER 10001:10001
WORKDIR /tmp
