#!/usr/bin/env python3
"""Write the ESP Web Tools manifest for the web flasher (make web, GitHub Pages).

Usage: web_manifest.py <src/config.h> <out manifest.json>
The version comes from HB_FW_VERSION in config.h. Offsets: the ESP32-S3 Arduino defaults
(bootloader 0x0, partition table 0x8000, boot_app0 0xe000, app 0x10000).
"""
import json
import re
import sys


def main():
    cfg, out = sys.argv[1], sys.argv[2]
    m = re.search(r'#define\s+HB_FW_VERSION\s+"([^"]+)"', open(cfg).read())
    if not m:
        sys.exit("HB_FW_VERSION not found in " + cfg)
    manifest = {
        "name": "HomeBot Desk Companion",
        "version": m.group(1),
        "new_install_prompt_erase": True,
        "new_install_improv_wait_time": 20,
        "builds": [{
            "chipFamily": "ESP32-S3",
            "parts": [
                {"path": "firmware/bootloader.bin", "offset": 0x0},
                {"path": "firmware/partitions.bin", "offset": 0x8000},
                {"path": "firmware/boot_app0.bin", "offset": 0xE000},
                {"path": "firmware/homebot-bot.bin", "offset": 0x10000},
            ],
        }],
    }
    with open(out, "w") as f:
        json.dump(manifest, f, indent=2)
    print(f"wrote {out} (version {m.group(1)})")


if __name__ == "__main__":
    main()
