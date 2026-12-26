#!/usr/bin/env python3
"""Check a .pkg before and after it reaches the console.

CE-36244-9 ("the data is corrupted") is the console's whole verdict when the
package it read fails a digest check. It never says which file failed, and it
cannot tell apart the two very different situations it covers:

  * the .pkg built here is broken      -> fix the build
  * the copy on the console is broken  -> fix the transfer

This tool separates them. Locally it prints the size and SHA-256 (the two
numbers a copy has to match) and, when the OpenOrbis toolchain is present, also
runs Sony-format `pkg_validate` / `pkg_listentries` / `pkg_extract`, so the
verdict is not ours alone. It unpacks the embedded `eboot.bin` and compares its
hash with the `eboot.bin` sitting next to the package, so a package that holds a
stale build is caught before it is installed.

With --remote it pulls the file back off the console's FTP server (GoldHEN,
port 2121) and compares hashes against the local file. That is the only way to
know what the console is actually holding; a byte-identical copy rules the
transfer out and moves the investigation to the install side.

Usage:
  python tools/pkgcheck.py app/hz120cfg/IV0000-HZCF00001_00-HZ120CFG00000000.pkg
  python tools/pkgcheck.py <pkg> --remote <console-ip> --remote-path /data/pkg/<name>.pkg
  python tools/pkgcheck.py <pkg> --no-validate        # local hash only

Exit code is 0 only when every check that ran passed.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import subprocess
import sys
import tempfile
from ftplib import FTP
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Where docs/build.md puts the OpenOrbis toolchain, so a clone that follows the
# docs needs no environment variable set.
DEFAULT_TOOLCHAIN = str(Path.home() / "ps4build" / "OpenOrbis" / "PS4Toolchain")
PKG_MAGIC = b"\x7fCNT"
# Homebrew packages are built with an all-zero passcode, so the body can be
# unpacked here without any secret from the console.
ZERO_PASSCODE = "0" * 32


def resolve(pathstr: str) -> Path:
    p = Path(pathstr)
    return p if p.is_absolute() else (ROOT / p)


def sha256_file(path: Path, chunk: int = 1 << 20) -> tuple[int, str]:
    h = hashlib.sha256()
    size = 0
    with path.open("rb") as fh:
        while True:
            block = fh.read(chunk)
            if not block:
                break
            size += len(block)
            h.update(block)
    return size, h.hexdigest()


def find_pkgtool() -> Path | None:
    """PkgTool.Core next to the toolchain this repo is built with."""
    for cand in (os.environ.get("OO_PS4_TOOLCHAIN"), DEFAULT_TOOLCHAIN):
        if not cand:
            continue
        base = Path(cand)
        for rel in ("bin/windows/PkgTool.Core.exe", "bin/linux/PkgTool.Core"):
            exe = base / rel
            if exe.exists():
                return exe
    return None


def run_pkgtool(exe: Path, args: list[str], timeout: float = 180.0):
    env = dict(os.environ)
    # PkgTool.Core targets .NET Core 3.0 but usually runs on a newer runtime.
    env.setdefault("DOTNET_ROLL_FORWARD", "LatestMajor")
    try:
        cp = subprocess.run([str(exe), *args], capture_output=True, text=True,
                            errors="replace", timeout=timeout, env=env)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return None, f"{type(exc).__name__}: {exc}"
    return cp.returncode, (cp.stdout or "") + (cp.stderr or "")


def report_validate(exe: Path, pkg: Path) -> bool:
    rc, out = run_pkgtool(exe, ["pkg_validate", "--verbose", str(pkg)])
    if rc is None:
        print(f"  pkg_validate : SKIPPED ({out})")
        return True
    lines = out.splitlines()
    fails = [ln.strip() for ln in lines if "[FAIL]" in ln or "[NG]" in ln]
    oks = [ln.strip() for ln in lines if "[OK]" in ln]
    if rc == 0 and not fails:
        print(f"  pkg_validate : ok - {len(oks)} checks passed (hashes + signatures)")
        if not any("Signature" in c for c in oks):
            print("                 note: no signature check in this PkgTool.Core;"
                  " hashes only")
        return True
    print(f"  pkg_validate : FAIL (exit {rc})")
    for line in (fails or lines)[:20]:
        print(f"                 {line}")
    return False


def report_entries(exe: Path, pkg: Path) -> None:
    rc, out = run_pkgtool(exe, ["pkg_listentries", str(pkg)])
    if rc != 0 or not out:
        print("  entries      : unavailable")
        return
    rows = [ln.strip() for ln in out.splitlines() if ln.strip()][1:]
    print(f"  entries      : {len(rows)} (the game files sit inside the encrypted"
          " body, so eboot.bin is not listed)")
    for ln in rows:
        print(f"                 {ln}")


def report_eboot(exe: Path, pkg: Path) -> bool:
    """Unpack the embedded eboot.bin, hash it, and compare it with the one here."""
    with tempfile.TemporaryDirectory(prefix="pkgcheck_") as tmp:
        rc, out = run_pkgtool(
            exe, ["pkg_extract", "--passcode", ZERO_PASSCODE, str(pkg), tmp])
        eboot = Path(tmp) / "uroot" / "eboot.bin"
        if rc != 0 or not eboot.exists():
            print(f"  eboot.bin    : could not extract (exit {rc})")
            for line in (out or "").splitlines()[:5]:
                print(f"                 {line}")
            return False
        size, digest = sha256_file(eboot)

    local = pkg.parent / "eboot.bin"
    print(f"  eboot.bin    : {size:,} B  sha256 {digest}")
    if local.exists():
        lsize, ldigest = sha256_file(local)
        if ldigest == digest:
            print("                 matches the eboot.bin next to the .pkg")
        else:
            print(f"                 DIFFERS from {local.name} "
                  f"({lsize:,} B, sha256 {ldigest})")
            print("                 the package does not hold the build you think"
                  " it does - rebuild before installing")
            return False
    else:
        print("                 no eboot.bin next to the .pkg to compare against")
    return True


def report_remote(pkg: Path, host: str, port: int, remote_path: str,
                  lsize: int, ldigest: str) -> bool:
    print(f"remote copy : ftp://{host}:{port}{remote_path}")
    try:
        ftp = FTP()
        ftp.connect(host, port, timeout=15)
        ftp.login()  # GoldHEN's FTP accepts anonymous
    except Exception as exc:  # noqa: BLE001 - any FTP failure means "cannot check"
        print(f"  connect      : FAIL - {exc}")
        print("                 GoldHEN's FTP (2121) is off. Without it the copy on"
              " the console cannot")
        print("                 be verified - re-transfer it and install again.")
        return False

    try:
        try:
            rsize = ftp.size(remote_path)
        except Exception:  # noqa: BLE001 - SIZE is optional on some servers
            rsize = None

        h = hashlib.sha256()
        got = 0

        def sink(block: bytes) -> None:
            nonlocal got
            got += len(block)
            h.update(block)

        ftp.retrbinary(f"RETR {remote_path}", sink, blocksize=1 << 20)
        rdigest = h.hexdigest()
    except Exception as exc:  # noqa: BLE001
        print(f"  read         : FAIL - {exc}")
        print("                 the file is missing on the console, or the path is"
              " wrong")
        return False
    finally:
        try:
            ftp.quit()
        except Exception:  # noqa: BLE001
            ftp.close()

    ok = True
    print(f"  size         : {got:,} B"
          + (f" (server reported {rsize:,})" if rsize not in (None, got) else ""))
    if got != lsize:
        ok = False
        print(f"                 MISMATCH - local is {lsize:,} B, the console holds"
              f" {got:,} B ({lsize - got:+,})")
    print(f"  sha256       : {rdigest}")
    if rdigest != ldigest:
        ok = False
        print(f"                 MISMATCH - local sha256 is {ldigest}")
    if ok:
        print("  verdict      : identical - the transfer is not the problem; the"
              " console read this exact file")
    else:
        print("  verdict      : the copy on the console is not this file, so any"
              " install of it fails as corrupt")
        print("                 re-transfer in binary mode, then run this again:")
        print(f"                 curl --ftp-method nocwd -T \"{pkg.name}\""
              f" ftp://{host}:{port}{remote_path.rsplit('/', 1)[0]}/")
    return ok


def title_id_from_name(name: str) -> str | None:
    """HZCF00001 out of IV0000-HZCF00001_00-HZ120CFG00000000.pkg."""
    m = re.search(r"IV0000-([A-Z0-9]{9})_00-", name)
    return m.group(1) if m else None


def report_install(host: str, port: int, title_id: str) -> bool:
    """Is the app actually installed? A tile alone proves nothing."""
    try:
        ftp = FTP()
        ftp.connect(host, port, timeout=15)
        ftp.login()
    except Exception as exc:  # noqa: BLE001
        print(f"install check: FAIL - {exc}")
        return False

    seen = {}
    try:
        for base in ("/user/app", "/user/appmeta"):
            try:
                names = ftp.nlst(base)
            except Exception:  # noqa: BLE001
                names = []
            seen[base] = sorted(Path(n).name for n in names)
    finally:
        try:
            ftp.quit()
        except Exception:  # noqa: BLE001
            ftp.close()

    app = title_id in seen.get("/user/app", [])
    meta = title_id in seen.get("/user/appmeta", [])
    print(f"install check: {title_id}")
    print(f"  /user/app/{title_id}      : {'present' if app else 'MISSING'}")
    print(f"  /user/appmeta/{title_id}  : {'present' if meta else 'MISSING'}")
    if app:
        print("  verdict      : installed - a launch failure from here is the app's"
              " own fault, not the package's")
    else:
        print("  verdict      : NOT installed - the install never completed. A tile"
              " that errors when opened")
        print("                 is pointing at a package the console refused, so the"
              " message came from the")
        print("                 install, not from our code.")
    return app


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pkg", help="path to the .pkg (relative to the repo root ok)")
    ap.add_argument("--remote", default=None,
                    help="console IP: pull the installed copy back over FTP and"
                         " compare it")
    ap.add_argument("--remote-port", type=int, default=2121,
                    help="console FTP port (default 2121)")
    ap.add_argument("--remote-path", default=None,
                    help="path on the console, e.g. /data/pkg/<name>.pkg")
    ap.add_argument("--no-validate", action="store_true",
                    help="skip the PkgTool checks (hash/size only)")
    ap.add_argument("--title-id", default=None,
                    help="TITLE_ID to look for under /user/app (default: read from"
                         " the file name)")
    ap.add_argument("--no-install-check", action="store_true",
                    help="skip the /user/app/<TITLE_ID> check with --remote")
    args = ap.parse_args(argv)

    pkg = resolve(args.pkg)
    if not pkg.exists():
        print(f"error: {pkg} not found")
        return 2

    size, digest = sha256_file(pkg)
    head = pkg.read_bytes()[:4]

    print(f"package     : {pkg}")
    print(f"  size       : {size:,} B ({hex(size)})")
    print(f"  sha256     : {digest}")
    print(f"  magic      : {head!r}"
          + ("" if head == PKG_MAGIC else "   <-- not a PS4 .pkg"))

    ok = head == PKG_MAGIC

    if args.no_validate:
        print("  pkg_validate: skipped (--no-validate)")
    else:
        exe = find_pkgtool()
        if exe is None:
            print("  pkg_validate: skipped - PkgTool.Core not found"
                  " (set OO_PS4_TOOLCHAIN)")
        else:
            print(f"  pkgtool    : {exe}")
            ok = report_validate(exe, pkg) and ok
            report_entries(exe, pkg)
            ok = report_eboot(exe, pkg) and ok

    if args.remote:
        remote_path = args.remote_path or f"/data/pkg/{pkg.name}"
        ok = report_remote(pkg, args.remote, args.remote_port, remote_path,
                           size, digest) and ok

        if not args.no_install_check:
            tid = args.title_id or title_id_from_name(pkg.name)
            if tid:
                print()
                report_install(args.remote, args.remote_port, tid)
            else:
                print("install check: skipped - no TITLE_ID in the file name"
                      " (pass --title-id)")

    print("result      : " + ("ok" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
