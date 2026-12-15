// Where submitted source files live: S3 when a bucket is configured, otherwise
// Redis, so the platform also runs without an AWS account.
//
// The S3 SDK is passed in because it is installed per service, not in shared/.
const SOURCE_TTL_SECONDS = 7 * 24 * 3600;

const sourceKey = (jobId) => `hackathon:source:${jobId}`;

function storageDriver(env = process.env) {
    const driver = env.STORAGE_DRIVER || (env.S3_BUCKET_NAME ? 's3' : 'redis');
    if (driver !== 's3' && driver !== 'redis') {
        throw new Error(`Unknown STORAGE_DRIVER "${driver}" (expected s3 or redis)`);
    }
    if (driver === 's3' && !env.S3_BUCKET_NAME) {
        throw new Error('STORAGE_DRIVER=s3 needs S3_BUCKET_NAME');
    }
    return driver;
}

function createStorage({ redisClient, s3Sdk, env = process.env }) {
    if (storageDriver(env) === 'redis') {
        return {
            driver: 'redis',
            async put(jobId, source) {
                await redisClient.set(sourceKey(jobId), source.toString('utf8'), { EX: SOURCE_TTL_SECONDS });
            },
            async get(jobId) {
                const source = await redisClient.get(sourceKey(jobId));
                if (source == null) throw new Error(`Source for ${jobId} not found`);
                return Buffer.from(source, 'utf8');
            },
        };
    }

    const s3 = new s3Sdk.S3Client({ region: env.AWS_REGION || 'us-east-1' });
    const location = (jobId) => ({ Bucket: env.S3_BUCKET_NAME, Key: `submissions/${jobId}.cpp` });
    return {
        driver: 's3',
        async put(jobId, source) {
            await s3.send(new s3Sdk.PutObjectCommand({
                ...location(jobId), Body: source, ContentType: 'text/x-c',
            }));
        },
        async get(jobId) {
            const response = await s3.send(new s3Sdk.GetObjectCommand(location(jobId)));
            return Buffer.from(await response.Body.transformToByteArray());
        },
    };
}

module.exports = { createStorage, storageDriver };
