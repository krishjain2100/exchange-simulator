const express = require('express');
const fs = require('fs');
const multer = require('multer');
const path = require('path');
const createLogger = require('../../shared/logger');
const { JOBS_LIST, getJob, fetchLeaderboard, nextJobId, submitJob } = require('../../shared/redisStore');

const log = createLogger('API');
const MAX_SOURCE_BYTES = 1024 * 1024;
const MAX_TEAM_LENGTH = 40;
const FRONTEND_DIST = path.resolve(__dirname, '../frontend/dist');

// Returns an error message, or null if the submission is acceptable.
function validateSubmission(team, file) {
    if (!team) return 'Team name is required';
    if (team.length > MAX_TEAM_LENGTH) return `Team name must be at most ${MAX_TEAM_LENGTH} characters`;
    if (!file) return 'No file uploaded';
    if (!/\.(cpp|cc|cxx)$/i.test(file.originalname)) return 'Upload a C++ source file (.cpp)';
    if (file.size === 0) return 'The file is empty';
    return null;
}

function createApp({ redisClient, storage }) {
    const app = express();
    const upload = multer({
        storage: multer.memoryStorage(),
        limits: { fileSize: MAX_SOURCE_BYTES, files: 1, fields: 5, fieldSize: 1024 },
    });

    app.post('/api/submit', upload.single('code_file'), async (req, res) => {
        const team = String(req.body?.team_name ?? '').trim();
        const problem = validateSubmission(team, req.file);
        if (problem) return res.status(400).json({ success: false, message: problem });

        const job_id = await nextJobId(redisClient);
        await storage.put(job_id, req.file.buffer);
        await submitJob(redisClient, { job_id, team });
        log.info(`Queued ${job_id} for ${team}`);
        res.json({ success: true, job_id, message: 'Submission queued' });
    });

    app.get('/api/leaderboard', async (_req, res) => {
        res.json(await fetchLeaderboard(redisClient));
    });

    app.get('/api/jobs', async (_req, res) => {
        const ids = await redisClient.lRange(JOBS_LIST, 0, 199);
        res.json((await Promise.all(ids.map((id) => getJob(redisClient, id)))).filter(Boolean));
    });

    if (fs.existsSync(FRONTEND_DIST)) app.use(express.static(FRONTEND_DIST));

    app.use((err, _req, res, _next) => {
        if (err instanceof multer.MulterError) {
            const tooLarge = err.code === 'LIMIT_FILE_SIZE';
            return res.status(tooLarge ? 413 : 400).json({
                success: false, message: tooLarge ? 'The file is larger than 1 MB' : err.message,
            });
        }
        log.error(err);
        res.status(500).json({ success: false, message: 'Internal server error' });
    });

    return app;
}

module.exports = { createApp, validateSubmission };
