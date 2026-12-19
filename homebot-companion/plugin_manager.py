"""Plugin loader & declarative Tile Store registry for HomeBot Companion (stdlib only).

Each plugin module in plugins/*.py exposes:
  PLUGIN_META = {
      "id": "git",
      "name": "Git & Build Streak",
      "desc": "...",
      "tpl": "matrix_grid",          # quad_arcs | sparkline_kv | matrix_grid | button_ring | metric_ring
      "accent": "#39d353",
      "default_enabled": True,
      "settings_schema": [{"key": "github_user", "label": "GitHub User", "default": ""}],
  }
  def render_tile(ctx, settings) -> dict: ...
  def on_action(action_id, ctx, settings) -> tuple[bool, str]: ...   # optional
"""
import importlib.util
import json
import logging
import os

log = logging.getLogger("companion.plugins")

DEFAULT_CONFIG = {
    "tile_order": ["room", "pulse", "git", "macros"],
    "plugins": {},
}


class PluginManager:
    def __init__(self, base_dir=None):
        self.base_dir = base_dir or os.path.dirname(os.path.abspath(__file__))
        self.plugins_dir = os.path.join(self.base_dir, "plugins")
        self.config_path = os.path.join(self.base_dir, "plugins.json")
        self.modules = {}   # id -> module
        self.metas = {}     # id -> PLUGIN_META
        self.config = {"tile_order": [], "plugins": {}}
        self.load_all()

    def _load_config(self):
        cfg = None
        if os.path.exists(self.config_path):
            try:
                with open(self.config_path, "r", encoding="utf-8") as f:
                    cfg = json.load(f)
            except (OSError, ValueError) as e:
                log.warning("bad plugins.json (%s), using defaults", e)
        if not isinstance(cfg, dict):
            cfg = {"tile_order": list(DEFAULT_CONFIG["tile_order"]), "plugins": {}}
        cfg.setdefault("tile_order", [])
        cfg.setdefault("plugins", {})
        self.config = cfg

    def save_config(self):
        tmp = self.config_path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(self.config, f, indent=2)
            f.write("\n")
        os.replace(tmp, self.config_path)

    def load_all(self):
        self.modules.clear()
        self.metas.clear()
        self._load_config()
        if not os.path.isdir(self.plugins_dir):
            return
        for fn in sorted(os.listdir(self.plugins_dir)):
            if not fn.endswith(".py") or fn.startswith("_"):
                continue
            path = os.path.join(self.plugins_dir, fn)
            mod_name = f"hb_plugin_{fn[:-3]}"
            try:
                spec = importlib.util.spec_from_file_location(mod_name, path)
                mod = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(mod)
                meta = getattr(mod, "PLUGIN_META", None)
                if not isinstance(meta, dict) or not meta.get("id"):
                    continue
                pid = str(meta["id"])
                self.modules[pid] = mod
                self.metas[pid] = meta
                pcfg = self.config["plugins"].setdefault(pid, {})
                if "enabled" not in pcfg:
                    pcfg["enabled"] = bool(meta.get("default_enabled", False))
                for s in meta.get("settings_schema") or []:
                    pcfg.setdefault(s["key"], s.get("default", ""))
                if pcfg["enabled"] and pid not in self.config["tile_order"]:
                    self.config["tile_order"].append(pid)
            except Exception as e:  # noqa: BLE001
                log.warning("failed to load plugin %s: %s", fn, e)

        # Keep tile_order clean: unique, existing, enabled only
        seen = set()
        cleaned = []
        for pid in self.config["tile_order"]:
            if pid in self.metas and pid not in seen and self.is_enabled(pid):
                cleaned.append(pid)
                seen.add(pid)
        for pid in self.metas:
            if pid not in seen and self.is_enabled(pid):
                cleaned.append(pid)
                seen.add(pid)
        self.config["tile_order"] = cleaned

    def is_enabled(self, pid):
        return bool(self.config["plugins"].get(pid, {}).get("enabled", False))

    def settings_for(self, pid):
        return dict(self.config["plugins"].get(pid, {}))

    def list_catalog(self):
        order = self.config["tile_order"]
        items = []
        for pid, meta in self.metas.items():
            enabled = self.is_enabled(pid)
            items.append({
                "id": pid,
                "name": meta.get("name", pid),
                "desc": meta.get("desc", ""),
                "tpl": meta.get("tpl", "metric_ring"),
                "accent": meta.get("accent", "#e07a5f"),
                "enabled": enabled,
                "order": order.index(pid) if pid in order else -1,
                "settings_schema": meta.get("settings_schema") or [],
                "settings": self.settings_for(pid),
            })
        items.sort(key=lambda x: (0 if x["enabled"] else 1, x["order"] if x["order"] >= 0 else 999, x["name"]))
        return items

    def set_enabled(self, pid, enabled):
        if pid not in self.metas:
            return False
        pcfg = self.config["plugins"].setdefault(pid, {})
        pcfg["enabled"] = bool(enabled)
        order = self.config["tile_order"]
        if enabled and pid not in order:
            order.append(pid)
        elif not enabled and pid in order:
            order.remove(pid)
        self.save_config()
        return True

    def move_tile(self, pid, delta):
        order = self.config["tile_order"]
        if pid not in order:
            return False
        i = order.index(pid)
        j = max(0, min(len(order) - 1, i + int(delta)))
        if i == j:
            return False
        order[i], order[j] = order[j], order[i]
        self.save_config()
        return True

    def update_settings(self, pid, patch):
        if pid not in self.metas or not isinstance(patch, dict):
            return False
        pcfg = self.config["plugins"].setdefault(pid, {})
        allowed = {s["key"] for s in (self.metas[pid].get("settings_schema") or [])}
        for k, v in patch.items():
            if k in allowed:
                pcfg[k] = v
        self.save_config()
        return True

    def build_tiles(self, ctx):
        """Render all enabled tiles in order as compact JSON dicts for the ESP32-S3."""
        out = []
        order = [pid for pid in self.config["tile_order"] if pid in self.modules and self.is_enabled(pid)]
        total = len(order)
        for idx, pid in enumerate(order):
            mod = self.modules[pid]
            meta = self.metas[pid]
            try:
                tile = mod.render_tile(ctx, self.settings_for(pid)) or {}
                tile.setdefault("tpl", meta.get("tpl", "metric_ring"))
                tile.setdefault("accent", meta.get("accent", "#e07a5f"))
                tile["t"] = "tile"
                tile["id"] = pid
                tile["idx"] = idx
                tile["of"] = total
                out.append(tile)
            except Exception as e:  # noqa: BLE001
                log.warning("plugin %s render error: %s", pid, e)
        return out

    def handle_action(self, tile_id, action_id, ctx):
        mod = self.modules.get(tile_id)
        if not mod or not hasattr(mod, "on_action"):
            return False, "No action handler"
        try:
            return mod.on_action(action_id, ctx, self.settings_for(tile_id))
        except Exception as e:  # noqa: BLE001
            log.warning("plugin %s action error: %s", tile_id, e)
            return False, str(e)[:40]
