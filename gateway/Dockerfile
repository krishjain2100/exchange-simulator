FROM node:22-bookworm-slim AS frontend
WORKDIR /src
COPY gateway/frontend/package*.json ./
RUN npm ci
COPY gateway/frontend/ ./
RUN npm run build

FROM node:22-bookworm-slim
WORKDIR /workspace/gateway/backend
COPY gateway/backend/package*.json ./
RUN npm ci --omit=dev
COPY shared/ /workspace/shared/
COPY gateway/backend/*.js ./
COPY --from=frontend /src/dist/ /workspace/gateway/frontend/dist/
USER node
CMD ["node", "server.js"]
