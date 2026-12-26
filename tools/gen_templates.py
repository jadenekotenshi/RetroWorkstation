#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Turn lemu's machines/*/*/run.sh recipes into RetroWorkstation's templates/lemu.json.

Each run.sh is run in an empty copy of its folder, with a stand-in for the
lemu binary that only writes down the options it was given. Nothing is
emulated and lemu's tree is not written to.

    tools/gen_templates.py /path/to/lemu [--unixzoo /path/to/unixzoo]
"""
import argparse
import concurrent.futures
import datetime
import json
import os
import pathlib
import plistlib
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

OUT = pathlib.Path(__file__).resolve().parent.parent / "templates" / "lemu.json"

# Folder in lemu's machines/ -> (vendor shown in the tree, machine family)
FAMILIES = {
    "40p": ("IBM", "RS/6000 40P (PReP)"),
    "7006": ("IBM", "RS/6000 7006"),
    "acorn": ("Acorn", "Archimedes and Risc PC"),
    "amigaone": ("Amiga", "AmigaOne"),
    "ataritt": ("Atari", "TT030"),
    "bebox": ("Be", "BeBox"),
    "hp300": ("HP", "HP 9000/300"),
    "hppa": ("HP", "HP 9000 (PA-RISC)"),
    "ia64": ("HP", "Itanium"),
    "indy": ("SGI", "Indy"),
    "es40": ("DEC", "AlphaServer ES40"),
    "jazz": ("MIPS", "Magnum (Jazz)"),
    "jensen": ("DEC", "Jensen (Alpha)"),
    "lisa": ("Apple", "Lisa"),
    "mac99": ("Apple", "Power Mac G4"),
    "macii": ("Apple", "Macintosh II"),
    "next": ("NeXT", "NeXT (68k)"),
    "pc": ("PC", "PC compatible"),
    "pegasos2": ("Amiga", "Pegasos II"),
    "pseries": ("IBM", "pSeries (POWER)"),
    "q800": ("Apple", "Quadra 800"),
    "rc2030": ("MIPS", "RC2030"),
    "rm200": ("Siemens Nixdorf", "RM200 and RM300"),
    "sam440ep": ("Amiga", "Sam440ep"),
    "sun4m": ("Sun", "SPARCstation (sun4m)"),
    "sun4u": ("Sun", "Ultra 5 (sun4u, PCI)"),
    "sun4v-ldom": ("Sun", "UltraSPARC T (sun4v)"),
    "xt": ("PC", "IBM PC XT"),
}

# Recipes that need an argument or a hand to give up their options.
RECIPE_ARGS = {"hppa/hpux64": ["11.11"]}

# Recipes that are more than one VM's options.
SKIP = {
    "pc/aix13tcf": "a cluster of two VMs that have to run together",
    "40p/os2beta1": "its script answers the installer's console while it runs",
}

# Kit names that neither the pack scripts nor the folder names give away.
KITS = {
    "indy/irix53": "indy-irix53", "indy/irix65": "indy-irix65",
    "7006/aix325": "aix325rs6000", "ataritt/asv": "ataritt-asv1106-ultimate",
    "pc/aix13": "aix13ps2", "pc/dellunix": "dellunix22", "pc/dellunix221apps": "dellunix221-apps",
    "pc/dgux": "dgux420x86", "pc/icldrsnx": "icldrsnx77x86", "pc/ix20": "386ix20x86",
    "pc/sinixz": "sinixz542", "pc/sol7": "sol7-x86", "pc/sol8": "sol8-x86", "pc/sol9": "sol9-x86",
    "pc/sol10": "sol10-x86", "pc/sol11": "sol11-x86", "q800/macminix": "macminix15q800",
    "rm200/sinix545": "sinixn545", "sun4m/sol7": "sol7-ss20", "sun4m/sol8": "sol8-ss20",
    "sun4m/sol9": "sol9-ss20", "sun4u/sol7": "sol7-ultra", "sun4u/sol8": "sol8-ultra",
    "sun4u/sol9": "sol9-ultra", "sun4u/sol10": "sol10-ultra", "sun4v-ldom/sol11": "sol11-ldom",
}

CD_MARK = "/RW-CD.iso"

STUB = """#!/bin/sh
case "$1" in create) exit 0 ;; esac
{ printf '%s\\0' "${0##*/}"; for a in "$@"; do printf '%s\\0' "$a"; done; } > "$RW_OUT.part"
mv "$RW_OUT.part" "$RW_OUT"
"""


def option_table(lemu):
    """Option names that take a value, from lemu's own option list."""
    text = (lemu / "qemu-options.hx").read_text()
    return {n: a.strip() == "HAS_ARG" for n, a in re.findall(r'^DEF\("([^"]+)",\s*([^,]+),', text, re.M)}


def capture(recipe, lemu, env_extra, args):
    """Run one recipe against the stand-in binary; return [binary, arg, ...]."""
    src = lemu / "machines" / recipe / "run.sh"
    text = src.read_text()
    with tempfile.TemporaryDirectory() as tmp:
        d = pathlib.Path(tmp) / "kit"
        d.mkdir()
        shutil.copy(src, d / "run.sh")
        out = pathlib.Path(tmp) / "out"
        stub = pathlib.Path(tmp) / "stub"
        stub.write_text(STUB)
        stub.chmod(0o755)
        # every path to a lemu binary the script names, relative to the kit
        names = {n.lstrip("-") for n in re.findall(r"[\w./-]*qemu-(?:system-\w+|img)", text)}
        for n in names:
            for p in (d / n, pathlib.Path(tmp) / "path" / os.path.basename(n)):
                if pathlib.Path(tmp) in pathlib.Path(os.path.normpath(p)).parents and not p.exists():
                    p.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy(stub, p)
        # files the script insists on before it starts
        for m in re.findall(r"^for f in ([^;]+); do", text, re.M):
            for f in m.split():
                if re.fullmatch(r"[\w./-]+", f):
                    (d / f).parent.mkdir(parents=True, exist_ok=True)
                    (d / f).touch()
        env = {k: v for k, v in os.environ.items() if k in ("HOME", "USER", "LANG")}
        env["PATH"] = f"{tmp}/path:/usr/bin:/bin"
        env["RW_OUT"] = str(out)
        binary = re.search(r"qemu-system-\w+", text)
        if "${QEMU:-" in text and binary:
            env["QEMU"] = str(pathlib.Path(tmp) / "path" / binary.group(0))
        env.update(env_extra)
        log = pathlib.Path(tmp) / "log"
        with log.open("w") as f:
            proc = subprocess.Popen(["/bin/sh", "./run.sh", *args], cwd=d, env=env, stdout=f, stderr=f,
                                    stdin=subprocess.DEVNULL, start_new_session=True)
        end = time.monotonic() + 20
        while proc.poll() is None and not out.exists() and time.monotonic() < end:
            time.sleep(0.02)
        try:                            # helpers a recipe leaves behind
            os.killpg(proc.pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            pass
        proc.wait()
        err = log.read_text(errors="replace")
        if not out.exists():
            raise RuntimeError(err.strip().splitlines()[-1] if err.strip() else "no command found")
        return out.read_text().split("\0")[:-1], str(d.resolve())


def pair(argv, table):
    """Split an option list into [name, value-or-None] pairs."""
    res, i = [], 0
    while i < len(argv):
        a = argv[i]
        if not a.startswith("-"):
            raise RuntimeError(f"stray argument {a!r}")
        name = a.lstrip("-")
        if name not in table:
            raise RuntimeError(f"unknown option {a!r}")
        if table[name]:
            res.append([name, argv[i + 1]])
            i += 2
        else:
            res.append([name, None])
            i += 1
    return res


def relative_clock(value, now):
    """A date worked out from today becomes {now-28y} or {utcnow-28y}."""
    def sub(m):
        try:
            t = datetime.datetime.fromisoformat(m.group(0))
        except ValueError:
            return m.group(0)
        for word, base in (("now", now.astimezone().replace(tzinfo=None)),
                           ("utcnow", now.astimezone(datetime.timezone.utc).replace(tzinfo=None))):
            for years in range(1, 100):
                try:
                    past = base.replace(year=base.year - years)
                except ValueError:
                    past = base.replace(year=base.year - years, day=28)
                if abs((past - t).total_seconds()) < 300:
                    return "{%s-%dy}" % (word, years)
        return m.group(0)
    return re.sub(r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d", sub, value)


def for_a_window(opts):
    """Recipes use the terminal for the monitor and consoles. RetroWorkstation has none:
    consoles become a tab of lemu's window, and RetroWorkstation adds its own monitor."""
    res, nographic = [], False
    for name, val in opts:
        if name == "nographic":
            nographic = True
        elif name == "monitor" and val == "stdio":
            continue
        elif name == "serial" and val in ("stdio", "mon:stdio"):
            res.append([name, "vc"])
        else:
            res.append(["M" if name == "machine" else name, val])
    if nographic:
        for o in res:
            if o[0] == "M":
                o[1] += ",graphics=off"
                break
        if not any(n == "serial" for n, _ in res):
            res.append(["serial", "vc"])
    return res


def notes_for(folder):
    readme = folder / "README.txt"
    if readme.exists():
        return readme.read_text(errors="replace").strip()
    lines = []
    for line in (folder / "run.sh").read_text().splitlines()[1:]:
        if line.startswith("# ") and "SPDX" not in line:
            lines.append(line[2:])
    return "\n".join(lines).strip()


def summary_for(name, notes):
    first = notes.splitlines()[0].strip() if notes else ""
    return first if 0 < len(first) <= 220 else name


def zoo_cards(zoo):
    """kit file name -> card title, from the links on the cards."""
    cards = {}
    for f in sorted(zoo.glob("content/*/*")) + sorted(zoo.glob("vms/*/*")):
        if f.suffix == ".webloc":
            try:
                url = plistlib.loads(f.read_bytes()).get("URL", "")
            except Exception:
                continue
        elif f.suffix in (".url", ".desktop"):
            m = re.search(r"^URL=(\S+)", f.read_text(errors="replace"), re.M)
            url = m.group(1) if m else ""
        else:
            continue
        m = re.search(r"/([^/]+)-lemu\.tar\.\w+$", url)
        if m:
            cards[m.group(1)] = f.parent.name.replace("\u2215", "/")
    return cards


def card_for(recipe, cards, lemu):
    """Match a recipe to its kit through the pack scripts, else by folder name."""
    if recipe in KITS:
        return cards.get(KITS[recipe])
    group, guest = recipe.split("/", 1) if "/" in recipe else (recipe, "")
    for script in sorted((lemu / "machines" / group / "release").glob("*.sh")):
        m = re.search(rf"^\s*{re.escape(guest)}\)\s*(?:.*\s)?name=([\w.-]+?)(?:-lemu)?\s", script.read_text(), re.M)
        if m and m.group(1) in cards:
            return cards[m.group(1)]
    hits = {cards[k] for k in cards if k == guest or k.startswith(guest + "-") or k.startswith(guest + SUFFIX.get(group, "\0"))}
    return hits.pop() if len(hits) == 1 else None


SUFFIX = {"jensen": "axp", "pseries": "pseries", "q800": "q800", "macii": "macii", "pc": "x86",
          "mac99": "mac99", "ia64": "rx2660", "xt": "xt", "rc2030": "rs2030", "hp300": "-hp9k370"}


def convert(recipe, lemu, table, cards):
    folder = lemu / "machines" / recipe
    args = RECIPE_ARGS.get(recipe, [])
    now = datetime.datetime.now(datetime.timezone.utc)
    argv, kit_dir = capture(recipe, lemu, {}, args)
    opts = pair(argv[1:], table)
    cd = []
    if re.search(r"\$\{?CD\b", (folder / "run.sh").read_text()):
        with_cd = pair(capture(recipe, lemu, {"CD": CD_MARK}, args)[0][1:], table)
        if any(CD_MARK in (v or "") for _, v in with_cd):
            cd = [o for o in with_cd if o not in opts]
            if len(with_cd) == len(opts):   # CD only replaces a file name
                cd = []
    clean = lambda o: [o[0], None if o[1] is None else
                       relative_clock(o[1], now).replace(kit_dir + "/", "")]
    opts = [clean(o) for o in opts]
    name = next((v for n, v in opts if n == "name"), recipe)
    notes = notes_for(folder)
    group = recipe.split("/")[0]
    vendor, family = FAMILIES.get(group, ("Other", group))
    return {
        "id": recipe,
        "name": name,
        "vendor": vendor,
        "family": family,
        "arch": argv[0].removeprefix("qemu-system-"),
        "summary": summary_for(name, notes),
        "notes": notes,
        "unixzoo": card_for(recipe, cards, lemu),
        "options": [o for o in for_a_window(opts) if o[0] != "name"],
        "cd": for_a_window(cd),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("lemu", type=pathlib.Path)
    ap.add_argument("--unixzoo", type=pathlib.Path)
    ap.add_argument("-o", "--output", type=pathlib.Path, default=OUT)
    a = ap.parse_args()
    table = option_table(a.lemu)
    cards = zoo_cards(a.unixzoo) if a.unixzoo else {}
    recipes = sorted(str(p.parent.relative_to(a.lemu / "machines"))
                     for p in (a.lemu / "machines").glob("*/**/run.sh"))
    # a run.sh beside guest folders is the developer's copy of one of them
    recipes = [r for r in recipes if "/" in r and r not in SKIP]
    done, failed = [], []
    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        jobs = {r: pool.submit(convert, r, a.lemu, table, cards) for r in recipes}
        for r, job in jobs.items():
            try:
                done.append(job.result())
            except Exception as e:
                failed.append((r, e))
    commit = subprocess.run(["git", "-C", str(a.lemu), "rev-parse", "HEAD"],
                            capture_output=True, text=True).stdout.strip()
    done.sort(key=lambda t: (t["vendor"].lower(), t["family"], t["id"]))
    a.output.write_text(json.dumps({"lemuCommit": commit, "templates": done}, indent=1, ensure_ascii=False) + "\n")
    print(f"{len(done)} templates, {sum(bool(t['unixzoo']) for t in done)} with a unixzoo card, "
          f"{len(failed)} failed -> {a.output}")
    for r, why in SKIP.items():
        print(f"  left out {r}: {why}")
    for r, e in failed:
        print(f"  {r}: {e}", file=sys.stderr)
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
