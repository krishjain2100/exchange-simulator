FROM node:22-bookworm AS native
WORKDIR /src
COPY core/ core/
COPY native/ native/
COPY scripts/build_native.sh scripts/
RUN scripts/build_native.sh capacity_load verifier

FROM node:22-bookworm-slim
COPY --from=docker:29-cli /usr/local/bin/docker /usr/local/bin/docker
WORKDIR /workspace/worker
COPY worker/package*.json ./
RUN npm ci --omit=dev
COPY --from=native /src/build/ /workspace/build/
COPY shared/ /workspace/shared/
COPY worker/ ./
CMD ["node", "worker.js"]
