#!/usr/bin/env python3
"""Record klog to a file, surviving console-side restarts.

A fixed-duration capture gives up if the console is not listening yet. That is
useless when the interesting line happens *during* a game start or a plugin
load, because the console may restart its klog service (GoldHEN off/on) between
starting the recorder and launching the title.

This recorder reconnects forever, timestamps every line, and never filters
anything out by default - a panic trace or a `signal 11` is exactly the evidence
you cannot afford to grep away.

Usage:
  python tools/klogrec.py --host <console-ip> --seconds 300 --out klog.txt
  python tools/klogrec.py --host <console-ip> --seconds 300 --grep vout120
"""

from __future__ import annotations

import argparse
import socket
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True, help="console IP")
    ap.add_argument("--port", type=int, default=3232)
    ap.add_argument("--seconds", type=float, default=300.0)
    ap.add_argument("--grep", default=None,
                    help="only write matching lines (default: everything)")
    ap.add_argument("--out", default="klog.txt",
                    help="file to append to, relative to the repo root")
    args = ap.parse_args(argv)

    out = Path(args.out)
    if not out.is_absolute():
        out = ROOT / out

    needle = args.grep.lower() if args.grep else None
    deadline = time.monotonic() + args.seconds
    lines = 0
    connects = 0

    with out.open("a", encoding="utf-8", buffering=1) as fh:
        def emit(text: str) -> None:
            nonlocal lines
            fh.write(text + "\n")
            if needle is None or needle in text.lower():
                print(text, flush=True)
            lines += 1

        while time.monotonic() < deadline:
            connects += 1
            try:
                with socket.create_connection((args.host, args.port), timeout=5.0) as s:
                    s.settimeout(1.0)
                    emit(f"### connected #{connects} at {time.strftime('%H:%M:%S')}")
                    buf = b""
                    while time.monotonic() < deadline:
                        try:
                            chunk = s.recv(65536)
                        except socket.timeout:
                            continue
                        if not chunk:
                            emit(f"### closed by console at {time.strftime('%H:%M:%S')}")
                            break
                        buf += chunk
                        while b"\n" in buf:
                            raw, buf = buf.split(b"\n", 1)
                            emit(raw.decode("utf-8", "replace").rstrip())
                    if buf:
                        emit(buf.decode("utf-8", "replace").rstrip())
            except OSError as exc:
                emit(f"### unreachable at {time.strftime('%H:%M:%S')}: {exc}")
                time.sleep(0.5)

    print(f"-- wrote {lines} line(s) to {out} --", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
