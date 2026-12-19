'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const net = require('net');
const { createBridge, pickTarget, toNowPlaying, episodeLabel, STALE_MS, STALE_PLAYING_MS } = require('../server/bridge');
const { register } = require('../server');

function fakeRegistry() {
    const sinks = [];
    const sent = [];
    return {
        sinks, sent,
        attachControllerStream(res) { sinks.push(res); res.sendEvent('targets', { targets: [] }); },
        sendCommand(targetId, action, payload) { sent.push({ targetId, action, payload }); return { ok: true }; },
        targets: [],
        listTargets() { return this.targets; },
        emit(targets) { this.targets = targets; sinks.forEach((s) => s.sendEvent('targets', { targets })); },
    };
}

const playing = (over = {}) => ({
    id: 'mac', name: 'Mac mini', state: 'playing', updatedAt: '2026-12-17T10:00:00Z',
    nowPlaying: { title: 'Dune', type: 'movie', timeMs: 61000, durationMs: 9360000, paused: false, volume: 80, videoId: 'tt1' },
    ...over,
});

test('maps targets to now-playing messages', () => {
    assert.equal(episodeLabel('tt0903747:2:5'), 'S2 E5');
    assert.deepEqual(toNowPlaying(null), { t: 'np', state: 'idle' });
    const m = toNowPlaying(playing());
    assert.deepEqual([m.title, m.kind, m.pos, m.dur, m.vol, m.state], ['Dune', 'movie', 61, 9360, 80, 'playing']);
    const ep = toNowPlaying(playing({ nowPlaying: { title: 'Ozymandias', showName: 'Breaking Bad', type: 'series', videoId: 'tt0903747:5:14' } }));
    assert.deepEqual([ep.title, ep.sub, ep.kind], ['Breaking Bad', 'S5 E14', 'episode']);
    const t = pickTarget([playing({ id: 'a', state: 'paused' }), playing({ id: 'b' }), { id: 'c', state: 'idle' }], 'a');
    assert.equal(t.id, 'b');
});

test('a target that stopped reporting counts as idle', () => {
    const now = 1_000_000;
    const at = (ms) => playing({ nowPlaying: { ...playing().nowPlaying, updatedAt: ms } });
    assert.equal(pickTarget([at(now - 5000)], null, now).id, 'mac');
    assert.equal(pickTarget([at(now - STALE_MS - 1)], null, now), null);
});

test('quitting the app mid-film ends movie mode in seconds, not ~25 s', () => {
    // remote keeps a quit app "playing" and online; only the reports stop.
    const now = 1_000_000;
    const at = (ms, over = {}) => playing({ ...over, nowPlaying: { ...playing().nowPlaying, updatedAt: ms } });
    assert.equal(pickTarget([at(now - STALE_PLAYING_MS - 1)], null, now), null);
    assert.ok(STALE_PLAYING_MS <= 12000);
    // paused targets keep the longer window
    assert.equal(pickTarget([at(now - STALE_PLAYING_MS - 1, { state: 'paused' })], null, now).id, 'mac');
    // a remote that reports the receiver stream closing drops it at once
    assert.equal(pickTarget([at(now - 1000, { connected: false })], null, now), null);
    assert.equal(pickTarget([at(now - 1000, { connected: true })], null, now).id, 'mac');
});

test('register stays off without a token or without remote', () => {
    let reason = null;
    const ctx = { config: { get: (k, d) => d }, plugins: { get: () => null }, disable: (r) => { reason = r; }, log: { info() {} } };
    register(ctx);
    assert.match(reason, /COMPANION_TOKEN/);
    ctx.config.get = (k, d) => (k === 'COMPANION_TOKEN' ? 'x' : d);
    register(ctx);
    assert.match(reason, /remote/);
});

test('talks to the companion over TCP: hello, np, commands, idle', async () => {
    const lines = [];
    let client;
    const server = net.createServer((s) => {
        client = s;
        s.setEncoding('utf8');
        let buf = '';
        s.on('data', (d) => {
            buf += d;
            let i;
            while ((i = buf.indexOf('\n')) >= 0) { lines.push(JSON.parse(buf.slice(0, i))); buf = buf.slice(i + 1); }
        });
    });
    await new Promise((r) => server.listen(0, '127.0.0.1', r));
    const reg = fakeRegistry();
    const bridge = createBridge({ registry: reg, token: 'tok', log: null, connect: () => net.createConnection({ host: '127.0.0.1', port: server.address().port }) });
    bridge.start();
    const wait = (pred) => new Promise((res, rej) => {
        const t0 = Date.now();
        const iv = setInterval(() => { if (pred()) { clearInterval(iv); res(); } else if (Date.now() - t0 > 2000) { clearInterval(iv); rej(new Error('timeout ' + JSON.stringify(lines))); } }, 10);
    });
    await wait(() => lines.length >= 2);
    assert.deepEqual(lines[0], { t: 'hello', role: 'cinema', token: 'tok' });
    assert.equal(lines[1].state, 'idle');

    reg.emit([playing()]);
    await wait(() => lines.some((l) => l.title === 'Dune'));
    client.write(JSON.stringify({ t: 'cmd', action: 'seek', payload: { timeMs: 90000 } }) + '\n');
    client.write(JSON.stringify({ t: 'cmd', action: 'rm -rf', payload: {} }) + '\n');
    client.write(JSON.stringify({ t: 'ping' }) + '\n');
    await wait(() => reg.sent.length === 1 && lines.some((l) => l.t === 'pong'));
    assert.deepEqual(reg.sent[0], { targetId: 'mac', action: 'seek', payload: { timeMs: 90000 } });

    reg.emit([]);
    await wait(() => lines[lines.length - 1].state === 'idle');
    bridge.stop();
    server.close();
});

test('skip segments ride along in np, and only the subtitle key is forwarded', async () => {
    const { boardSegments } = require('../server/bridge');
    assert.deepEqual(boardSegments([{ type: 'intro', start: 61.04, end: 92.96, source: 'introdb' }, { type: 'postcredits', start: 1, end: 2 }, { type: 'x' }]),
        [{ type: 'intro', start: 61, end: 93 }]);
    const reg = fakeRegistry();
    const sentLines = [];
    const sock = new (require('events'))();
    sock.write = (l) => sentLines.push(JSON.parse(l));
    sock.setEncoding = () => {};
    sock.destroy = () => {};
    let lookups = 0;
    const bridge = createBridge({
        registry: reg, token: 't', log: null, connect: () => sock,
        segmentsFor: async (id) => { lookups++; return { segments: [{ type: 'intro', start: 60, end: 90 }], id }; },
    });
    bridge.start();
    sock.emit('connect');
    reg.emit([playing()]);
    await new Promise((r) => setTimeout(r, 20));
    reg.emit([playing({ nowPlaying: { ...playing().nowPlaying, timeMs: 65000 } })]);
    const last = sentLines.filter((l) => l.t === 'np').pop();
    assert.deepEqual(last.seg, [{ type: 'intro', start: 60, end: 90 }]);
    assert.equal(lookups, 1);  // cached per videoId
    assert.equal(bridge.onCommand({ action: 'key', payload: { key: 'Escape' } }).ok, false);
    bridge.onCommand({ action: 'key', payload: { key: 'C' } });
    assert.deepEqual(reg.sent.pop(), { targetId: 'mac', action: 'key', payload: { key: 'c', code: 'KeyC', keyCode: 67 } });
    bridge.stop();
});
