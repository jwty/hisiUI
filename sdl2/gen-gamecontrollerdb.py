#!/usr/bin/env python3
"""Fetch the SDL controller database for MinUI.

    sdl2/gen-gamecontrollerdb.py [--url URL] [--out PATH]
"""
import argparse
import hashlib
import os
import sys
import urllib.request

DEFAULT_URL = ("https://raw.githubusercontent.com/mdqinc/SDL_GameControllerDB/"
               "master/gamecontrollerdb.txt")
HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_OUT = os.path.join(HERE, "..", "deps", "sdl2-shared", "share",
                           "gamecontrollerdb.txt")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default=DEFAULT_URL)
    ap.add_argument("--out", default=DEFAULT_OUT)
    args = ap.parse_args()

    with urllib.request.urlopen(args.url) as r:
        raw = r.read().decode("utf-8", "replace")
    digest = hashlib.sha256(raw.encode()).hexdigest()[:12]

    kept, dropped = [], 0
    for line in raw.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if "platform:Linux" not in line:
            dropped += 1
            continue
        kept.append(line)

    header = [
        "# SDL controller database: platform:Linux entries, for SDL2 builds.",
        "# Source:",
        f"#   {args.url}",
        f"#   sha256:{digest}",
        "",
    ]
    out = os.path.normpath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w") as f:
        f.write("\n".join(header + kept) + "\n")

    print(f"{out}: {len(kept)} entries ({os.path.getsize(out)} bytes), "
          f"{dropped} non-Linux entries dropped")
    return 0


if __name__ == "__main__":
    sys.exit(main())
