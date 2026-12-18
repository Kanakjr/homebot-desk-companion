'use strict';
// Bridge between plugin "remote"'s target registry and the HomeBot Companion (TCP, newline JSON).
// Pure enough to test: the registry and the socket factory are passed in.

const MAX_LINE = 8192;
// The player reports every 5 s, paused or not, and says "idle" when it closes. A target that has
// gone quiet (app quit, network gone) would otherwise stay "playing" forever.
const STALE_MS = 20000;
const ACTIONS = new Set(['pause', 'resume', 'seek', 'setVolume', 'next']);

/** "tt123:2:5" -> "S2 E5" */
function episodeLabel(videoId) {
    const m = /:(\d+):(\d+)$/.exec(videoId || '');
    return m ? `S${Number(m[1])} E${Number(m[2])}` : '';
}

/** The target worth showing: playing first, then paused; the current one wins ties. */
function pickTarget(targets, currentId, now = Date.now()) {
    const fresh = (t) => !Number.isFinite(t.nowPlaying.updatedAt) || now - t.nowPlaying.updatedAt < STALE_MS;
    const live = (targets || []).filter((t) => t && t.nowPlaying && (t.state === 'playing' || t.state === 'paused') && fresh(t));
    if (!live.length) return null;
    const rank = (t) => (t.state === 'playing' ? 2 : 1) + (t.id === currentId ? 0.5 : 0);
    return live.sort((a, b) => rank(b) - rank(a) || String(b.updatedAt).localeCompare(String(a.updatedAt)))[0];
}

/** remote's target -> companion "np" message */
function toNowPlaying(target) {
    if (!target) return { t: 'np', state: 'idle' };
    const np = target.nowPlaying || {};
    const series = np.type === 'series';
    const msg = {
        t: 'np',
        state: target.state === 'paused' || np.paused ? 'paused' : 'playing',
        title: (series && np.showName) || np.title || 'Now playing',
        sub: series ? (episodeLabel(np.videoId) || (np.showName ? np.title : '')) : '',
        kind: series ? 'episode' : 'movie',
        target: target.name || '',
    };
    if (Number.isFinite(np.durationMs)) msg.dur = Math.round(np.durationMs / 100) / 10;
    if (Number.isFinite(np.timeMs)) msg.pos = Math.round(np.timeMs / 100) / 10;
    if (Number.isFinite(np.volume)) msg.vol = np.volume;
    return msg;
}

function createBridge({ registry, connect, token, log = console, minBackoffMs = 2000, maxBackoffMs = 30000,
    now = Date.now, sweepMs = 5000 }) {
    let sock = null;
    let buf = '';
    let backoff = minBackoffMs;
    let timer = null;
    let stopped = false;
    let currentId = null;
    let lastSent = '';
    let lastTargets = [];
    let sweep = null;

    function send(msg) {
        if (!sock || sock.destroyed || !sock.helloSent) return false;
        sock.write(JSON.stringify(msg) + '\n');
        return true;
    }

    function publish(force = false) {
        const target = pickTarget(lastTargets, currentId, now());
        currentId = target ? target.id : null;
        const msg = toNowPlaying(target);
        const key = JSON.stringify(msg);
        if (!force && key === lastSent) return;
        if (send(msg)) lastSent = key;
    }

    function onCommand(cmd) {
        const action = cmd && cmd.action;
        if (!ACTIONS.has(action) || !currentId) return { ok: false };
        const payload = cmd.payload && typeof cmd.payload === 'object' ? cmd.payload : {};
        const res = registry.sendCommand(currentId, action, payload, null);
        if (log && log.info) log.info(`board: ${action} -> ${currentId} (${res && res.ok ? 'sent' : (res && res.error) || 'failed'})`);
        return res;
    }

    function onLine(line) {
        let msg;
        try { msg = JSON.parse(line); } catch (_) { return; }
        if (!msg || typeof msg !== 'object') return;
        if (msg.t === 'ping') send({ t: 'pong' });
        else if (msg.t === 'cmd') onCommand(msg);
    }

    function scheduleReconnect() {
        if (stopped || timer) return;
        timer = setTimeout(() => { timer = null; dial(); }, backoff);
        backoff = Math.min(backoff * 2, maxBackoffMs);
    }

    function dial() {
        if (stopped) return;
        const s = connect();
        sock = s;
        buf = '';
        s.setEncoding && s.setEncoding('utf8');
        s.on('connect', () => {
            s.write(JSON.stringify({ t: 'hello', role: 'cinema', token }) + '\n');
            s.helloSent = true;
            backoff = minBackoffMs;
            if (log && log.info) log.info('connected to the companion');
            publish(true);
        });
        s.on('data', (chunk) => {
            buf += chunk;
            if (buf.length > MAX_LINE * 4) { buf = ''; return; }
            let i;
            while ((i = buf.indexOf('\n')) >= 0) {
                const line = buf.slice(0, i);
                buf = buf.slice(i + 1);
                if (line.trim()) onLine(line);
            }
        });
        s.on('error', () => {});
        s.on('close', () => {
            if (sock === s) sock = null;
            scheduleReconnect();
        });
    }

    function start() {
        registry.attachControllerStream({
            sendEvent: (event, data) => {
                if (event !== 'targets' || !data) return;
                lastTargets = Array.isArray(data.targets) ? data.targets : [];
                publish();
            },
        }, null, null);
        // Re-check on a timer too: a target that stopped reporting sends no broadcast.
        sweep = setInterval(() => {
            try { lastTargets = registry.listTargets(null); } catch (_) { /* keep the last list */ }
            publish();
        }, sweepMs);
        if (sweep.unref) sweep.unref();
        dial();
    }

    function stop() {
        stopped = true;
        if (timer) clearTimeout(timer);
        if (sweep) clearInterval(sweep);
        if (sock) sock.destroy();
    }

    return { start, stop, publish, onCommand, get currentId() { return currentId; } };
}

module.exports = { createBridge, pickTarget, toNowPlaying, episodeLabel, STALE_MS };
