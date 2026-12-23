"""Localhost-only HTTP hook server & Tile Store Web UI (127.0.0.1:8346)."""
import asyncio
import json
import logging
import secrets

log = logging.getLogger("companion.hooks")
MAX_BODY = 65536

STORE_HTML = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>HomeBot Tile Store</title>
<style>
  :root{--bg:#09090c;--panel:#131319;--border:#242430;--text:#f3ece5;--muted:#8b8580;--accent:#e07a5f;--ok:#34d399;}
  *{box-sizing:border-box}
  body{margin:0;padding:28px 20px 60px;background:var(--bg);color:var(--text);font-family:-apple-system,BlinkMacSystemFont,Inter,sans-serif}
  .wrap{max-width:960px;margin:0 auto}
  header{display:flex;justify-content:space-between;align-items:center;margin-bottom:20px;gap:12px;flex-wrap:wrap}
  h1{margin:0;font-size:22px;font-weight:700;letter-spacing:-0.02em}
  .sub{margin:4px 0 0;font-size:13px;color:var(--muted)}
  .pill{font-size:11px;font-weight:700;padding:5px 11px;border-radius:99px;background:rgba(52,211,153,.14);color:var(--ok);border:1px solid rgba(52,211,153,.35)}
  .grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(270px,1fr));gap:14px}
  .card{background:var(--panel);border:1px solid var(--border);border-radius:16px;padding:16px;display:flex;flex-direction:column;gap:10px}
  .card.on{border-color:rgba(52,211,153,.45)}
  .top{display:flex;justify-content:space-between;align-items:center}
  .name{font-weight:700;font-size:15px;display:flex;align-items:center;gap:8px}
  .dot{width:10px;height:10px;border-radius:2px}
  .tag{font-size:10px;font-weight:700;padding:2px 7px;border-radius:99px;background:#1e1e28;color:var(--muted)}
  .card.on .tag{background:rgba(52,211,153,.18);color:var(--ok)}
  .desc{font-size:12.5px;color:var(--muted);line-height:1.45;min-height:36px}
  .meta{font-family:ui-monospace,SFMono-Regular,monospace;font-size:11px;color:#9b9590}
  .row{display:flex;gap:6px}
  button{background:#1f1f2a;color:var(--text);border:1px solid var(--border);border-radius:9px;padding:7px 12px;font-size:12px;font-weight:600;cursor:pointer}
  button.primary{background:var(--accent);color:#141012;border-color:var(--accent)}
  button.on{background:rgba(52,211,153,.16);color:var(--ok);border-color:rgba(52,211,153,.4)}
  input{width:100%;background:#0e0e14;color:var(--text);border:1px solid var(--border);border-radius:8px;padding:6px 9px;font-size:12px}
  label{display:block;font-size:11px;color:var(--muted);margin-bottom:3px}
  .toast{position:fixed;bottom:18px;right:18px;background:#1c1c26;border:1px solid var(--ok);color:var(--ok);padding:8px 14px;border-radius:10px;font-size:12.5px;font-weight:600;display:none}
</style>
</head>
<body>
<div class="wrap">
  <header>
    <div>
      <h1>HomeBot Tile Store</h1>
      <p class="sub">Toggle plugins, reorder your ESP32-S3 right tile carousel, and edit settings live (no reflashing).</p>
    </div>
    <span class="pill" id="status">LIVE · 127.0.0.1:8346</span>
  </header>
  <div class="grid" id="grid"></div>
</div>
<div class="toast" id="toast"></div>
<script>
async function api(path, body){
  const r = await fetch(path, body ? {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)} : {});
  return r.json();
}
function flash(msg){
  const t=document.getElementById('toast'); t.textContent=msg; t.style.display='block';
  clearTimeout(window._t); window._t=setTimeout(()=>t.style.display='none',1600);
}
async function toggle(id, on){ await api('/tiles/toggle',{id,enabled:on}); flash(on?'Tile added':'Tile removed'); load(); }
async function move(id, delta){ await api('/tiles/move',{id,delta}); flash('Reordered'); load(); }
async function saveSetting(id, key){
  const v = document.getElementById('s-'+id+'-'+key).value;
  await api('/tiles/settings',{id,patch:{[key]:v}});
  flash('Saved & synced to board'); load();
}
async function load(){
  const d = await api('/tiles');
  document.getElementById('grid').innerHTML = d.catalog.map(c => {
    const schema = (c.settings_schema||[]).map(s => `
      <div><label>${s.label}</label>
      <div class="row"><input id="s-${c.id}-${s.key}" value="${String(c.settings[s.key]??s.default??'').replace(/"/g,'&quot;')}" />
      <button onclick="saveSetting('${c.id}','${s.key}')">Save</button></div></div>`).join('');
    return `<div class="card ${c.enabled?'on':''}">
      <div class="top">
        <div class="name"><span class="dot" style="background:${c.accent}"></span>${c.name}</div>
        <span class="tag">${c.enabled ? 'TILE #'+(c.order+1) : 'STORE'}</span>
      </div>
      <div class="desc">${c.desc}</div>
      <div class="meta">template: ${c.tpl}</div>
      ${schema}
      <div class="row">
        <button style="flex:1" class="${c.enabled?'on':'primary'}" onclick="toggle('${c.id}',${!c.enabled})">${c.enabled?'Installed ✓':'+ Add Tile'}</button>
        ${c.enabled?`<button onclick="move('${c.id}',-1)">←</button><button onclick="move('${c.id}',1)">→</button>`:''}
      </div>
    </div>`;
  }).join('');
}
load();
</script>
</body>
</html>
""".encode("utf-8")


class HookServer:
    def __init__(self, port, token, on_claude, on_build, get_state, tile_api=None, on_limits=None, on_voice=None):
        self.port = port
        self.token = token
        self.on_claude = on_claude
        self.on_build = on_build
        self.get_state = get_state
        self.tile_api = tile_api  # dict of handlers: list, toggle, move, settings
        self.on_limits = on_limits
        self.on_voice = on_voice
        self.server = None

    async def start(self):
        self.server = await asyncio.start_server(self._handle, "127.0.0.1", self.port)
        log.info("hook server & tile store listening on http://127.0.0.1:%d", self.port)

    async def stop(self):
        if self.server:
            self.server.close()
            await self.server.wait_closed()

    async def _send(self, writer, status, body=b"", ctype="application/json"):
        hdr = (
            f"HTTP/1.1 {status}\r\n"
            f"Content-Type: {ctype}\r\n"
            f"Content-Length: {len(body)}\r\n"
            f"Connection: close\r\n\r\n"
        ).encode()
        writer.write(hdr + body)
        await writer.drain()
        writer.close()

    async def _handle(self, reader, writer):
        try:
            req_line = await asyncio.wait_for(reader.readline(), 2.0)
            parts = req_line.decode(errors="ignore").strip().split()
            if len(parts) < 2:
                return await self._send(writer, "400 Bad Request")
            method, path = parts[0], parts[1].split("?", 1)[0]
            headers = {}
            while True:
                line = await asyncio.wait_for(reader.readline(), 2.0)
                if not line or line in (b"\r\n", b"\n"):
                    break
                if b":" in line:
                    k, v = line.decode(errors="ignore").split(":", 1)
                    headers[k.strip().lower()] = v.strip()

            # Allow localhost Web Tile Store UI without requiring hook header
            if method == "GET" and path in ("/", "/store"):
                return await self._send(writer, "200 OK", STORE_HTML, "text/html; charset=utf-8")

            if self.token and path not in ("/tiles", "/tiles/toggle", "/tiles/move", "/tiles/settings"):
                got = headers.get("x-hook-token", "")
                if not secrets.compare_digest(got, self.token):
                    return await self._send(writer, "401 Unauthorized")

            if method == "GET" and path == "/state":
                data = json.dumps(self.get_state()).encode()
                return await self._send(writer, "200 OK", data)

            if method == "GET" and path == "/tiles" and self.tile_api:
                data = json.dumps(self.tile_api["list"]()).encode()
                return await self._send(writer, "200 OK", data)

            clen = int(headers.get("content-length", "0") or 0)
            if clen > MAX_BODY:
                return await self._send(writer, "413 Payload Too Large")
            raw = await asyncio.wait_for(reader.readexactly(clen), 2.0) if clen > 0 else b"{}"
            payload = json.loads(raw.decode(errors="ignore") or "{}")
            if not isinstance(payload, dict):
                return await self._send(writer, "400 Bad Request")

            if method == "POST" and path == "/claude":
                await self.on_claude(payload)
                return await self._send(writer, "204 No Content")
            if method == "POST" and path == "/limits" and self.on_limits:
                await self.on_limits(payload)
                return await self._send(writer, "204 No Content")
            if method == "POST" and path == "/voice" and self.on_voice:
                await self.on_voice(payload)
                return await self._send(writer, "204 No Content")
            if method == "POST" and path == "/build":
                await self.on_build(payload)
                return await self._send(writer, "204 No Content")
            if method == "POST" and path == "/tiles/toggle" and self.tile_api:
                res = await self.tile_api["toggle"](payload)
                return await self._send(writer, "200 OK", json.dumps(res).encode())
            if method == "POST" and path == "/tiles/move" and self.tile_api:
                res = await self.tile_api["move"](payload)
                return await self._send(writer, "200 OK", json.dumps(res).encode())
            if method == "POST" and path == "/tiles/settings" and self.tile_api:
                res = await self.tile_api["settings"](payload)
                return await self._send(writer, "200 OK", json.dumps(res).encode())
            return await self._send(writer, "404 Not Found")
        except Exception as e:  # noqa: BLE001
            log.debug("hook error: %s", e)
            try:
                writer.close()
            except Exception:  # noqa: BLE001
                pass
