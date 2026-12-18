"""Localhost-only HTTP hook listener for Claude Code & build events (127.0.0.1:8346)."""
import asyncio
import json
import logging
import secrets

log = logging.getLogger("companion.hooks")
MAX_BODY = 65536


class HookServer:
    def __init__(self, port, token, on_claude, on_build, get_state):
        self.port = port
        self.token = token
        self.on_claude = on_claude
        self.on_build = on_build
        self.get_state = get_state
        self.server = None

    async def start(self):
        self.server = await asyncio.start_server(self._handle, "127.0.0.1", self.port)
        log.info("hook server listening on 127.0.0.1:%d", self.port)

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
            method, path = parts[0], parts[1]
            headers = {}
            while True:
                line = await asyncio.wait_for(reader.readline(), 2.0)
                if not line or line in (b"\r\n", b"\n"):
                    break
                if b":" in line:
                    k, v = line.decode(errors="ignore").split(":", 1)
                    headers[k.strip().lower()] = v.strip()

            if self.token:
                got = headers.get("x-hook-token", "")
                if not secrets.compare_digest(got, self.token):
                    return await self._send(writer, "401 Unauthorized")

            if method == "GET" and path == "/state":
                data = json.dumps(self.get_state()).encode()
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
            if method == "POST" and path == "/build":
                await self.on_build(payload)
                return await self._send(writer, "204 No Content")
            return await self._send(writer, "404 Not Found")
        except Exception as e:  # noqa: BLE001
            log.debug("hook error: %s", e)
            try:
                writer.close()
            except Exception:  # noqa: BLE001
                pass
