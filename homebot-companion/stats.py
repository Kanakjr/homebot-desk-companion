"""Extended Mac mini system telemetry for HomeBot Companion (stdlib only)."""
import ctypes
import ctypes.util
import os
import plistlib
import re
import shutil
import subprocess
import time


class SysStats:
    """Mac health for the board's Orbit rings, stdlib only (no venv under launchd).

    v1 fields: cpu (%), ram (%), disk (%), therm (0..3)
    v2 fields: ram_gb, ram_total_gb, disk_free_gb, net_down, net_up (MB/s),
               top_cpu ([[name, pct] x3]), top_ram ([[name, gb] x3])
    """

    DISK_PATH = "/System/Volumes/Data"

    def __init__(self):
        self.ncpu = os.cpu_count() or 1
        self._therm = self._thermal_reader()
        self._ram_total_gb = self._read_ram_total_gb()
        self._last_net = None  # (monotonic_ts, ibytes, obytes)
        self._display_id = self._read_main_display_id()

    @staticmethod
    def _read_main_display_id():
        try:
            cg = ctypes.CDLL("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics")
            cg.CGMainDisplayID.restype = ctypes.c_uint32
            return int(cg.CGMainDisplayID())
        except Exception:  # noqa: BLE001
            return None

    @staticmethod
    def _parse_monitor_control_brightness(prefs, display_id=None):
        """Return effective 0..100 brightness from MonitorControl prefs dict, or None."""
        if not isinstance(prefs, dict):
            return None
        suffix = f"@{display_id})" if display_id is not None else None
        hw_val = None
        sw_val = None
        for k, v in prefs.items():
            if not isinstance(k, str) or not isinstance(v, (int, float)):
                continue
            if suffix and not k.endswith(suffix):
                continue
            if k.startswith("value16("):
                hw_val = float(v)
            elif k.startswith("SwBrightness("):
                sw_val = float(v)
        if hw_val is None and sw_val is None:
            return None
        eff = (1.0 if hw_val is None else hw_val) * (1.0 if sw_val is None else sw_val)
        return int(max(0, min(100, round(eff * 100))))

    def _sample_brightness(self):
        """Read main monitor brightness (0..100) via MonitorControl prefs or DisplayServices."""
        did = self._display_id or self._read_main_display_id()
        if did:
            self._display_id = did
        try:
            raw = subprocess.run(
                ["defaults", "export", "app.monitorcontrol.MonitorControl", "-"],
                capture_output=True,
                timeout=3,
            ).stdout
            if raw:
                prefs = plistlib.loads(raw)
                pct = self._parse_monitor_control_brightness(prefs, did)
                if pct is None:
                    pct = self._parse_monitor_control_brightness(prefs, None)
                if pct is not None:
                    return pct
        except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
            pass
        if did:
            try:
                ds = ctypes.CDLL("/System/Library/PrivateFrameworks/DisplayServices.framework/DisplayServices")
                b = ctypes.c_float(-1.0)
                if ds.DisplayServicesGetBrightness(ctypes.c_uint32(did), ctypes.byref(b)) == 0 and 0.0 <= b.value <= 1.0:
                    return int(round(b.value * 100))
            except Exception:  # noqa: BLE001
                pass
        return None

    @staticmethod
    def _thermal_reader():
        try:
            objc = ctypes.cdll.LoadLibrary(ctypes.util.find_library("objc"))
            ctypes.cdll.LoadLibrary("/System/Library/Frameworks/Foundation.framework/Foundation")
            objc.objc_getClass.restype = ctypes.c_void_p
            objc.sel_registerName.restype = ctypes.c_void_p
            send = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)(("objc_msgSend", objc))
            send_long = ctypes.CFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p)(("objc_msgSend", objc))
            info = send(objc.objc_getClass(b"NSProcessInfo"), objc.sel_registerName(b"processInfo"))
            sel = objc.sel_registerName(b"thermalState")
            return lambda: int(send_long(info, sel))
        except Exception:  # noqa: BLE001
            return None

    @staticmethod
    def _run(*cmd):
        return subprocess.run(cmd, capture_output=True, text=True, timeout=4).stdout

    def _read_ram_total_gb(self):
        try:
            b = int(self._run("sysctl", "-n", "hw.memsize").strip())
            return round(b / (1024 ** 3), 1)
        except (OSError, ValueError, subprocess.SubprocessError):
            return 0.0

    def _sample_net(self):
        """Return (down_mb_s, up_mb_s) across en0/en1 via `netstat -ib` delta."""
        try:
            out = self._run("netstat", "-ib")
            ibytes = obytes = 0
            seen = set()
            for line in out.splitlines()[1:]:
                parts = line.split()
                if len(parts) < 10:
                    continue
                iface = parts[0]
                if not iface.startswith("en") or iface in seen:
                    continue
                if "<Link#" not in parts[2]:
                    continue
                seen.add(iface)
                # Columns: Name Mtu Network Address Ipkts Ierrs Ibytes Opkts Oerrs Obytes
                ibytes += int(parts[6])
                obytes += int(parts[9])
            now = time.monotonic()
            prev = self._last_net
            self._last_net = (now, ibytes, obytes)
            if not prev:
                return 0.0, 0.0
            dt = max(0.2, now - prev[0])
            down = max(0.0, (ibytes - prev[1]) / (1024 * 1024) / dt)
            up = max(0.0, (obytes - prev[2]) / (1024 * 1024) / dt)
            return round(down, 1), round(up, 1)
        except (OSError, ValueError, IndexError, subprocess.SubprocessError):
            return 0.0, 0.0

    def _sample_top_procs(self):
        """Return (cpu_total_pct, top_cpu, top_ram) from a single `ps` invocation."""
        try:
            out = self._run("ps", "-Aceo", "pcpu,rss,comm")
            cpu_by_app = {}
            ram_by_app = {}
            total_cpu = 0.0
            for line in out.splitlines()[1:]:
                parts = line.strip().split(None, 2)
                if len(parts) < 3:
                    continue
                try:
                    pcpu = float(parts[0])
                    rss_kb = int(parts[1])
                except ValueError:
                    continue
                name = os.path.basename(parts[2].strip())[:18]
                total_cpu += pcpu
                cpu_by_app[name] = cpu_by_app.get(name, 0.0) + pcpu
                ram_by_app[name] = ram_by_app.get(name, 0) + rss_kb

            cpu_pct = int(min(100, round(total_cpu / self.ncpu)))
            top_cpu = [
                [k, round(v / self.ncpu, 1)]
                for k, v in sorted(cpu_by_app.items(), key=lambda kv: kv[1], reverse=True)[:3]
            ]
            top_ram = [
                [k, round(v / (1024 * 1024), 1)]
                for k, v in sorted(ram_by_app.items(), key=lambda kv: kv[1], reverse=True)[:3]
            ]
            return cpu_pct, top_cpu, top_ram
        except (OSError, ValueError, subprocess.SubprocessError):
            return None, [], []

    def sample(self):
        out = {"t": "sys"}
        cpu_pct, top_cpu, top_ram = self._sample_top_procs()
        if cpu_pct is not None:
            out["cpu"] = cpu_pct
            out["top_cpu"] = top_cpu
            out["top_ram"] = top_ram
        try:
            avail_pct = int(self._run("sysctl", "-n", "kern.memorystatus_level").strip())
            ram_pct = int(max(0, min(100, 100 - avail_pct)))
            out["ram"] = ram_pct
            if self._ram_total_gb > 0:
                out["ram_total_gb"] = self._ram_total_gb
                out["ram_gb"] = round(self._ram_total_gb * ram_pct / 100.0, 1)
        except (OSError, ValueError, subprocess.SubprocessError):
            pass
        try:
            path = self.DISK_PATH if os.path.isdir(self.DISK_PATH) else "/"
            du = shutil.disk_usage(path)
            out["disk"] = int(round((du.total - du.free) * 100 / du.total))
            out["disk_free_gb"] = round(du.free / (1024 ** 3), 1)
        except OSError:
            pass
        if self._therm:
            try:
                out["therm"] = self._therm()
            except Exception:  # noqa: BLE001
                pass
        down, up = self._sample_net()
        out["net_down"] = down
        out["net_up"] = up
        bright = self._sample_brightness()
        if bright is not None:
            out["bright"] = bright
        return out
