'use strict';
// Plugin "companion": bridge to the HomeBot Companion. See AGENTS.md.
const net = require('net');
const { createBridge } = require('./bridge');

function register(ctx, deps = {}) {
    const token = ctx.config.get('COMPANION_TOKEN', '');
    if (!token) return ctx.disable('COMPANION_TOKEN not set');
    const remote = ctx.plugins.get('remote');
    if (!remote || !remote.registry) return ctx.disable('plugin "remote" is not active');
    const host = ctx.config.get('COMPANION_HOST', 'host.docker.internal');
    const port = Number(ctx.config.get('COMPANION_PORT', '8345')) || 8345;
    // Skip intro / recap: the "skip" plugin's segments, if it exports a lookup (segments(videoId)).
    const skip = ctx.plugins.get('skip');
    const segmentsFor = skip && typeof skip.segments === 'function' ? (id) => skip.segments(id) : null;
    const bridge = createBridge({
        registry: remote.registry,
        segmentsFor,
        token,
        log: ctx.log,
        connect: deps.connect || (() => net.createConnection({ host, port })),
    });
    bridge.start();
    ctx.log.info(`bridging cast screens to the companion at ${host}:${port}`);
    return { bridge };
}

module.exports = { register };
