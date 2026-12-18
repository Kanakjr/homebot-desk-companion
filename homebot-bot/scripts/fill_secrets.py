"""Fill secrets.h from the Mac's own config files. Prints no secret values.

- HOMEBOT_API_KEY from HomeBot's .env (HOMEBOT_ENV, default ~/HomeServer/Apps/homebot/.env)
- COMPANION_TOKEN from the companion's .env (COMPANION_ENV, default
  ~/HomeServer/Apps/homebot-companion/.env, key COMPANION_BOARD_TOKEN); appended if the
  secrets.h predates movie mode.
"""
import os
import sys

target = sys.argv[1]


def read_key(path, name):
    try:
        with open(path) as f:
            for line in f:
                if line.startswith(name + "="):
                    return line.split("=", 1)[1].strip().strip('"').strip("'")
    except OSError:
        pass
    return ""


def quoted(v):
    return '"' + v.replace("\\", "\\\\").replace('"', '\\"') + '"'


with open(target) as f:
    text = f.read()

env_path = os.environ.get("HOMEBOT_ENV", os.path.expanduser("~/HomeServer/Apps/homebot/.env"))
key = read_key(env_path, "HOMEBOT_API_KEY")
if '"REPLACE_ME"' in text:
    if key:
        text = text.replace('"REPLACE_ME"', quoted(key))
        print(f"API key copied into {target} from {env_path}")
    else:
        print(f"HOMEBOT_API_KEY not found in {env_path}; fill it into {target} by hand")

comp_path = os.environ.get("COMPANION_ENV", os.path.expanduser("~/HomeServer/Apps/homebot-companion/.env"))
tok = read_key(comp_path, "COMPANION_BOARD_TOKEN")
if "COMPANION_TOKEN" not in text:
    text += '\n// Movie mode (see secrets.example.h)\n#define COMPANION_TOKEN "REPLACE_COMPANION"\n'
if '"REPLACE_COMPANION"' in text:
    if tok:
        text = text.replace('"REPLACE_COMPANION"', quoted(tok))
        print(f"companion token copied into {target} from {comp_path}")
    else:
        text = text.replace('"REPLACE_COMPANION"', '""')
        print(f"COMPANION_BOARD_TOKEN not found in {comp_path}; movie mode stays off (run make install in homebot-companion)")

with open(target, "w") as f:
    f.write(text)
