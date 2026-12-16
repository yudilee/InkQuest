#!/usr/bin/env python3
"""Run one RSS sync against a local HTTP fixture in the simulator.

The test proves that a valid feed produces a cached article list, and that a
200 HTML response is reported as an error instead of silently replacing the
cache with an empty feed.
"""

from __future__ import annotations

import argparse
import http.server
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_PROGRAM = ROOT / ".pio" / "build" / "simulator" / "program"

FEED_XML = """<?xml version="1.0" encoding="UTF-8"?>
<rss version="2.0"><channel>
<title>Local fixture</title><link>http://example.invalid/</link><description>fixture</description>
<item><title>First fixture item</title><link>http://example.invalid/1</link>
<description>First body.</description></item>
<item><title>Second fixture item</title><link>http://example.invalid/2</link>
<description>Second body.</description></item>
<item><title>Third fixture item</title><link>http://example.invalid/3</link>
<description>Third body.</description></item>
</channel></rss>
"""
NOT_A_FEED = "<!doctype html><html><body>This is not an RSS feed.</body></html>"


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self) -> None:
        if self.path == "/feed.xml":
            body = FEED_XML.encode("utf-8")
            content_type = "application/rss+xml"
        elif self.path == "/not-a-feed":
            body = NOT_A_FEED.encode("utf-8")
            content_type = "text/html"
        else:
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format: str, *args: object) -> None:
        pass


def main() -> int:
    parser = argparse.ArgumentParser(description="Test RSS sync in the native simulator")
    parser.add_argument("--program", type=Path, default=DEFAULT_PROGRAM)
    parser.add_argument("--timeout", type=float, default=30.0)
    args = parser.parse_args()
    if not args.program.exists():
        raise SystemExit(f"Simulator program not found: {args.program}")

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    port = server.server_address[1]

    with tempfile.TemporaryDirectory(prefix="rss-sim-test-") as tmp:
        root = Path(tmp)
        fs = root / "fs_"
        (fs / "rss").mkdir(parents=True)
        (fs / "rss" / "feeds.txt").write_text(
            f"Valid Feed|http://127.0.0.1:{port}/feed.xml|max=5,full=0,keep=7\n"
            f"HTML Page|http://127.0.0.1:{port}/not-a-feed|max=5,full=0,keep=7\n",
            encoding="utf-8",
        )
        env = os.environ.copy()
        for key in list(env):
            if key.startswith(("CROSSINK_SIMULATOR_SMOKE", "CROSSPOINT_SIM_INPUT_SCRIPT",
                               "CROSSPOINT_SIM_SCREENSHOTS")):
                env.pop(key)
        env["SDL_VIDEODRIVER"] = "dummy"
        env["CROSSPOINT_SIM_INPUT_SCRIPT"] = (
            "2500:DOWN;2900:DOWN;3300:DOWN;3700:ENTER;4500:ENTER;15000:QUIT"
        )
        try:
            proc = subprocess.run(
                [str(args.program)],
                cwd=root,
                env=env,
                text=True,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                timeout=args.timeout,
            )
        finally:
            server.shutdown()
            server.server_close()

        if proc.returncode != 0:
            print(proc.stdout[-4000:], file=sys.stderr)
            return proc.returncode
        if re.search(r"Segmentation fault|Assertion failed|std::bad_alloc|uncaught exception", proc.stdout):
            print(proc.stdout[-4000:], file=sys.stderr)
            return 2

        cache = fs / ".crosspoint" / "rss"
        valid = cache / "feed_0.dat"
        if not valid.exists():
            print(proc.stdout[-4000:], file=sys.stderr)
            print("Valid feed produced no cache file", file=sys.stderr)
            return 2
        data = valid.read_bytes()
        if data[:4] != b"RSS2" or struct.unpack_from("<H", data, 4)[0] != 3:
            print(f"Unexpected cached feed header: {data[:8]!r}", file=sys.stderr)
            return 2
        if (cache / "feed_1.dat").exists():
            print("HTML response was cached as an empty feed", file=sys.stderr)
            return 2
        error_meta = cache / "feed_1.meta"
        if not error_meta.exists() or b"No RSS/Atom items" not in error_meta.read_bytes():
            print("HTML response did not record the expected parse error", file=sys.stderr)
            return 2
        if b"OK" not in (cache / "feed_0.meta").read_bytes():
            print("Valid feed did not record OK", file=sys.stderr)
            return 2

    print("RSS simulator test passed: 3 valid items cached; HTML response rejected without empty cache")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
