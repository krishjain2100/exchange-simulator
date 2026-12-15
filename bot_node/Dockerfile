FROM node:22-bookworm AS native
WORKDIR /src
COPY core/include/ core/include/
COPY native/bot_fleet.cpp native/
COPY scripts/build_native.sh scripts/
RUN scripts/build_native.sh bot_fleet

FROM node:22-bookworm-slim
WORKDIR /workspace/bot_node
COPY bot_node/package*.json ./
RUN npm ci --omit=dev
COPY --from=native /src/build/ /workspace/build/
COPY shared/ /workspace/shared/
COPY bot_node/bot_worker.js ./
USER node
CMD ["node", "bot_worker.js"]
