#!/usr/bin/env python3
"""Install hz120.prx on the console and switch it on for one title.

Over the GoldHEN FTP server (port 2121, anonymous) this script:

  1. uploads plugin/build/hz120.prx to /data/GoldHEN/plugins/hz120.prx
  2. makes sure /data/GoldHEN/plugins.ini lists that path under [<TITLE_ID>],
     touching nothing else in the file (a copy of the old file is kept next to
     the built plugin as plugins.ini.backup)
  3. writes /data/hz120/<TITLE_ID>.ini unless it already exists
  4. optionally downloads the plugin's own log to klog_plugin.txt

Usage:
  python tools\\deploy.py --host <console-ip> --title <TITLE_ID>
  python tools\\deploy.py --host <console-ip> --title <TITLE_ID> --pull
  python tools\\deploy.py --host <console-ip> --title <TITLE_ID> --hz120 0
  python tools\\deploy.py --host <console-ip> --title <TITLE_ID> --skip-cfg --watch 90
  python tools\\deploy.py --host <console-ip> --title <TITLE_ID> --skip-cfg --watch 120 --keep
"""

from __future__ import annotations

import argparse
import ftplib
import io
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PRX = ROOT / "plugin" / "build" / "hz120.prx"
REMOTE_DIR = "/data/GoldHEN/plugins"
REMOTE_PRX = REMOTE_DIR + "/hz120.prx"
INI = "/data/GoldHEN/plugins.ini"
CFG_DIR = "/data/hz120"


def connect(host: str, port: int) -> ftplib.FTP:
    ftp = ftplib.FTP()
    ftp.connect(host, port, timeout=15)
    err = None
    for user, pw in (("anonymous", "anonymous"), ("anonymous", "")):
        try:
            ftp.login(user, pw)
            return ftp
        except ftplib.error_perm as exc:
            err = exc
    raise RuntimeError(f"ftp login failed: {err}")


def list_dir(host: str, port: int, path: str) -> list[str] | None:
    """Lower-case names in `path`, or None when the server did not answer."""
    try:
        ftp = connect(host, port)
    except Exception:
        return None
    try:
        return [n.rsplit("/", 1)[-1].lower() for n in ftp.nlst(path)]
    except ftplib.error_perm:
        return []
    except OSError:
        return None
    finally:
        try:
            ftp.quit()
        except OSError:
            ftp.close()


def watch(host: str, port: int, title: str, seconds: float, keep: bool, delay: float) -> None:
    """Follow the marker file the plugin writes just before it switches.

    The plugin gives the new mode 15 s to be confirmed by /data/hz120/keep-<TID>
    and reverts by itself when that file does not appear. It also deletes a keep
    file that is already there before it starts switching, so a keep left over
    from an earlier run never confirms a new one - and a marker left behind by a
    title that was killed is still on disk when the next run starts. With --keep
    the file is therefore (re)written for as long as the marker is there,
    starting `delay` seconds after it first shows up; without it the run is a
    pure auto-revert test.
    """
    marker = f"hz_live-{title}".lower()
    keepf = f"keep-{title}"
    t0 = time.monotonic()
    seen_at = 0.0
    last_keep = 0.0
    was_there = False
    print(f"watching {CFG_DIR}/{marker} for {seconds:.0f} s"
          f" ({'will write ' + keepf if keep else 'no keep file'})")
    while time.monotonic() - t0 < seconds:
        names = list_dir(host, port, CFG_DIR)
        if names is None:
            time.sleep(1.0)
            continue
        now = marker in names
        if now and not was_there:
            seen_at = time.monotonic()
            print(f"[{time.strftime('%H:%M:%S')}] marker is there - the plugin is switching")
        elif not now and was_there:
            seen_at = 0.0
            print(f"[{time.strftime('%H:%M:%S')}] marker gone - the display is back to the old mode"
                  " (or confirmed and held)")
        was_there = now
        if now and keep and seen_at and time.monotonic() - seen_at >= delay:
            if last_keep == 0.0 or time.monotonic() - last_keep >= 2.0:
                try:
                    ftp = connect(host, port)
                    ftp.storbinary("STOR " + f"{CFG_DIR}/{keepf}", io.BytesIO(b"1\n"))
                    ftp.quit()
                    if last_keep == 0.0:
                        print(f"[{time.strftime('%H:%M:%S')}] wrote {keepf} - 120 Hz is kept")
                    last_keep = time.monotonic()
                except Exception as exc:
                    print(f"could not write {keepf}: {exc}")
        time.sleep(1.0)


def read_ini(ftp: ftplib.FTP, path: str) -> bytes:
    buf = io.BytesIO()
    ftp.retrbinary("RETR " + path, buf.write)
    return buf.getvalue()


def ensure_dir(ftp: ftplib.FTP, path: str) -> None:
    try:
        ftp.mkd(path)
        print(f"  created {path}")
    except ftplib.error_perm:
        pass  # 550 = already there


def section_of(lines: list[str], title: str) -> tuple[int, int, list[str]] | None:
    """Return (header index, end index, entries) for [TITLE], or None."""
    head = "[" + title + "]"
    start = None
    for i, line in enumerate(lines):
        if line.strip().lower() == head.lower():
            start = i
            break
    if start is None:
        return None
    end = len(lines)
    for i in range(start + 1, len(lines)):
        if lines[i].strip().startswith("["):
            end = i
            break
    entries = [l.strip() for l in lines[start + 1:end] if l.strip()]
    return start, end, entries


def patch_plugins_ini(ftp: ftplib.FTP, title: str) -> bool:
    raw = read_ini(ftp, INI)
    text = raw.decode("utf-8", "replace")
    eol = "\r\n" if "\r\n" in text else "\n"
    lines = text.splitlines()
    found = section_of(lines, title)

    if found is not None and REMOTE_PRX.lower() in [e.lower() for e in found[2]]:
        print(f"  {INI}: [{title}] already lists {REMOTE_PRX} - untouched")
        return False

    backup = PRX.parent / "plugins.ini.backup"
    backup.write_bytes(raw)
    print(f"  saved old {INI} to {backup}")

    if found is None:
        if lines and lines[-1].strip():
            lines.append("")
        lines.append(f"[{title}]")
        lines.append(REMOTE_PRX)
    else:
        start, _end, _entries = found
        lines.insert(start + 1, REMOTE_PRX)

    new = (eol.join(lines) + eol).encode("utf-8")
    ftp.storbinary("STOR " + INI, io.BytesIO(new))
    print(f"  {INI}: added {REMOTE_PRX} under [{title}]")
    return True


def remote_size(ftp: ftplib.FTP, path: str) -> int | None:
    """On-disk size from LIST.

    Not SIZE: GoldHEN's FTP server decrypts a fake-SELF on read, so SIZE/RETR
    report the unpacked ELF length while LIST reports what was written.
    """
    lines: list[str] = []
    try:
        ftp.retrlines("LIST " + path, lines.append)
    except ftplib.error_perm:
        return None
    for line in lines:
        parts = line.split()
        if len(parts) > 4 and parts[-1].split("/")[-1].lower() == path.split("/")[-1].lower():
            try:
                return int(parts[4])
            except ValueError:
                return None
    return None


def upload_prx(ftp: ftplib.FTP) -> None:
    """Send plugin/build/hz120.prx and check the size that was written.

    The size has to come from LIST, not SIZE/RETR: GoldHEN's FTP server hands a
    fake-SELF (the prx is one) back decrypted, so SIZE and RETR report the
    unpacked ELF - a 92,848-byte prx reads back as 116,272 bytes with a
    different sha256. LIST reports the bytes that were actually stored, which
    is what this compares. What the console really loaded is in the plugin's
    own log: `[hz120] plugin_load 1.0.5 ...` for each title it runs in
    (/data/hz120/hz120-<TITLE>.log, see --pull).

    The file is chmod'ed 777 after the STOR: GoldHEN's plugins loader opens the
    prx with an access check and refuses a file without the execute bit
    (VOP_ACCESS() error / 0x8002000d in the klog, docs/remote.md). STOR already
    lands 0777 on this server; the chmod keeps that true if it ever does not.
    """
    if not PRX.is_file():
        raise SystemExit(f"missing {PRX} - run .\\build.ps1 -Target plugin first")
    data = PRX.read_bytes()
    ftp.storbinary("STOR " + REMOTE_PRX, io.BytesIO(data))
    try:
        ftp.sendcmd("SITE CHMOD 777 " + REMOTE_PRX)
    except ftplib.error_perm:
        pass
    got = remote_size(ftp, REMOTE_PRX)
    if got != len(data):
        raise SystemExit(f"upload size mismatch: console has {got}, local is {len(data)}")
    print(f"  {REMOTE_PRX} <- {PRX.name} ({len(data):,} B, 0777, verified)")


def write_title_cfg(ftp: ftplib.FTP, title: str, hz120: int, cap: int) -> None:
    ensure_dir(ftp, CFG_DIR)
    path = f"{CFG_DIR}/{title}.ini"
    body = f"hz120={hz120}\ncap={cap}\n".encode("utf-8")
    ftp.storbinary("STOR " + path, io.BytesIO(body))
    print(f"  {path}: hz120={hz120} cap={cap}")


def pull_log(ftp: ftplib.FTP, title: str) -> None:
    remote = f"{CFG_DIR}/hz120-{title}.log"
    buf = io.BytesIO()
    try:
        ftp.retrbinary("RETR " + remote, buf.write)
    except ftplib.error_perm as exc:
        print(f"  no plugin log yet ({remote}: {exc})")
        return
    local = ROOT / "klog_plugin.txt"
    local.write_bytes(buf.getvalue())
    print(f"  {remote} -> {local}")
    print("-" * 60)
    print(buf.getvalue().decode("utf-8", "replace").rstrip())
    print("-" * 60)


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True, help="console IP")
    ap.add_argument("--port", type=int, default=2121, help="GoldHEN FTP port")
    ap.add_argument("--title", required=True, help="title id, e.g. CUSA03041")
    ap.add_argument("--hz120", type=int, default=1, choices=(0, 1),
                    help="value for hz120= in the per-title ini")
    ap.add_argument("--cap", type=int, default=0,
                    help="value for cap= in the per-title ini (0 = off)")
    ap.add_argument("--skip-cfg", action="store_true",
                    help="do not touch /data/hz120/<TITLE>.ini")
    ap.add_argument("--pull", action="store_true",
                    help="download and print the plugin's log")
    ap.add_argument("--watch", type=float, default=0.0, metavar="SECONDS",
                    help="after deploying, follow the marker file for this long")
    ap.add_argument("--keep", action="store_true",
                    help="with --watch: create keep-<TITLE> so the new mode is held")
    ap.add_argument("--keep-delay", type=float, default=2.0, metavar="SECONDS",
                    help="how long to wait after the marker before writing keep")
    args = ap.parse_args(argv)

    title = args.title.upper()
    print(f"ftp://{args.host}:{args.port}  title={title}")
    try:
        ftp = connect(args.host, args.port)
    except Exception as exc:
        raise SystemExit(f"cannot reach the console: {exc}")
    try:
        ensure_dir(ftp, REMOTE_DIR)
        upload_prx(ftp)
        patch_plugins_ini(ftp, title)
        if not args.skip_cfg:
            write_title_cfg(ftp, title, args.hz120, args.cap)
        if args.pull and not args.watch:
            pull_log(ftp, title)
    finally:
        try:
            ftp.quit()
        except OSError:
            ftp.close()
    if args.watch > 0:
        watch(args.host, args.port, title, args.watch, args.keep, args.keep_delay)
        if args.pull:
            try:
                pull_log(connect(args.host, args.port), title)
            except Exception as exc:
                print(f"could not read the plugin log: {exc}")
    else:
        print("done - launch the title from the PS4 home screen, then run this again with --pull")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
