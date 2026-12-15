const redis = require('redis');
const path = require('path');
require('dotenv').config({ path: path.resolve(__dirname, '../../.env'), quiet: true });
const s3Sdk = require('@aws-sdk/client-s3');
const { STSClient, GetCallerIdentityCommand } = require('@aws-sdk/client-sts');
const createLogger = require('../../shared/logger');
const { connectRedisWithRetry } = require('../../shared/redisStore');
const { createStorage } = require('../../shared/storage');
const { createApp } = require('./app');

const log = createLogger('API');
const PORT = Number(process.env.PORT) || 3000;

async function main() {
    if (!process.env.REDIS_URL) throw new Error('REDIS_URL is not set');
    const redisClient = redis.createClient({ url: process.env.REDIS_URL });
    const storage = createStorage({ redisClient, s3Sdk });
    if (storage.driver === 's3') {
        // Fail at startup rather than on the first upload.
        await new STSClient({ region: process.env.AWS_REGION || 'us-east-1' })
            .send(new GetCallerIdentityCommand({}))
            .catch((err) => { throw new Error(`AWS credentials were rejected: ${err.name || err.message}`); });
    }
    await connectRedisWithRetry(redisClient, { label: 'API' });

    createApp({ redisClient, storage }).listen(PORT, '0.0.0.0', () => {
        log.info(`Listening on http://localhost:${PORT} (storage: ${storage.driver})`);
    });
}

main().catch((err) => {
    log.error(err.message);
    process.exit(1);
});
