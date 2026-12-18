"""Add "companion" to the cinema's data/plugins.json and set its token. Prints no secret values."""
import json
import os
import shutil
import sys

plugins_json, companion_env = sys.argv[1], sys.argv[2]
token = ""
with open(companion_env) as f:
    for line in f:
        if line.startswith("COMPANION_CINEMA_TOKEN="):
            token = line.split("=", 1)[1].strip()
if not token:
    sys.exit(f"COMPANION_CINEMA_TOKEN missing in {companion_env} (run make install first)")
with open(plugins_json) as f:
    cfg = json.load(f)
shutil.copy2(plugins_json, plugins_json + ".bak-companion")
enabled = cfg.setdefault("enabled", [])
if "companion" not in enabled:
    enabled.append("companion")
cfg.setdefault("settings", {}).setdefault("companion", {})["COMPANION_TOKEN"] = token
tmp = plugins_json + ".tmp"
with open(tmp, "w") as f:
    json.dump(cfg, f, indent=4)
    f.write("\n")
os.chmod(tmp, os.stat(plugins_json).st_mode & 0o777)
os.replace(tmp, plugins_json)
print(f"companion enabled in {plugins_json} (backup: {plugins_json}.bak-companion); restart homebot-cinema to load it")
