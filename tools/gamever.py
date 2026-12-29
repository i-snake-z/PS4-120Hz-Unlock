#!/usr/bin/env python3
"""Read the installed game version (APP_VER) of every games/<TID>/ folder.

Pulls /system_data/priv/appmeta/<TID>/param.sfo (or /user/appmeta/... as the
app's own store.c does) over the console's FTP - one connection, one tiny RETR
per title - and prints APP_VER + TITLE. That APP_VER is the number written
after a title's name in README.md and games/README.md: the version the preset
was measured on.

    python tools/gamever.py [host] [port]      # default 192.168.1.92 2121
"""
import io
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import deploy  # noqa: E402

HOST = sys.argv[1] if len(sys.argv) > 1 else "192.168.1.92"
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 2121

PATHS = (
    "/system_data/priv/appmeta/{tid}/param.sfo",
    "/user/appmeta/{tid}/param.sfo",
)


def psf_strings(blob: bytes) -> dict[str, str]:
    """The entries of a param.sfo (PSF): key -> string value."""
    if blob[:4] != b"\x00PSF":
        raise ValueError("not a PSF")
    key_start, data_start, count = struct.unpack_from("<III", blob, 8)
    out: dict[str, str] = {}
    for i in range(count):
        koff, fmt, ln, _maxlen, doff = struct.unpack_from("<HHIII", blob, 20 + i * 16)
        key = blob[key_start + koff:blob.index(b"\x00", key_start + koff)].decode("utf-8", "replace")
        raw = blob[data_start + doff:data_start + doff + ln]
        if fmt in (0x0204, 0x0004):  # Utf8 / Utf8-S
            out[key] = raw.split(b"\x00", 1)[0].decode("utf-8", "replace")
        elif fmt == 0x0404:  # Int32
            out[key] = str(struct.unpack_from("<I", raw)[0])
    return out


def main() -> int:
    tids = sorted(d.name for d in (ROOT / "games").iterdir() if d.is_dir())
    ftp = deploy.connect(HOST, PORT)
    print(f"connected {HOST}:{PORT}, {len(tids)} titles")
    for tid in tids:
        got = None
        for pat in PATHS:
            buf = io.BytesIO()
            try:
                ftp.retrbinary(f"RETR {pat.format(tid=tid)}", buf.write)
            except Exception:
                continue
            got = buf.getvalue()
            break
        if not got:
            print(f"{tid}  (no param.sfo)")
            continue
        try:
            s = psf_strings(got)
        except Exception as exc:
            print(f"{tid}  parse error: {exc}")
            continue
        title = s.get("TITLE", "?").encode("ascii", "replace").decode()  # console-safe
        print(f"{tid}  APP_VER={s.get('APP_VER', '?'):8s} TITLE={title!r} "
              f"CAT={s.get('CATEGORY', '?')} ATTRIBUTE={s.get('ATTRIBUTE', '')}")
    ftp.quit()
    return 0


if __name__ == "__main__":
    sys.exit(main())
