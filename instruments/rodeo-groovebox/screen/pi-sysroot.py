#!/usr/bin/env python3
"""The Pi's headers and libraries, on another machine: a sysroot for pi-build.sh.

    pi-sysroot.py DIR [--suite trixie] [--mirror URL]

Downloads the packages the screen links against, and what they depend on, from
Raspbian (what 32-bit Raspberry Pi OS is built on) and unpacks them into DIR. It
installs nothing, needs no root, and never talks to the Pi.

Raspbian and not Debian: the Zero W is ARMv6, and Debian's armhf C runtime
(crt1.o, libgcc.a), which is linked into every program, is ARMv7: a program built
with it dies on the Zero with an illegal instruction.

Each package is checked against the SHA-256 in the archive's index, and the
index is fetched over HTTPS.
"""
import argparse
import gzip
import hashlib
import pathlib
import re
import shutil
import subprocess
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor

MIRROR = "https://archive.raspbian.org/raspbian"  # raspbian.raspberrypi.com has no HTTPS
WANT = ["libc6-dev", "libasound2-dev", "libdrm-dev", "libgbm-dev", "libegl-dev", "libgles-dev"]


def fetch(url):
    with urllib.request.urlopen(url, timeout=60) as r:
        return r.read()


def read_index(mirror, suite):
    """The suite's packages, by name, and who provides each virtual one."""
    text = gzip.decompress(fetch(f"{mirror}/dists/{suite}/main/binary-armhf/Packages.gz")).decode()
    packages, provides = {}, {}
    for stanza in text.split("\n\n"):
        fields = dict(re.findall(r"^([A-Za-z0-9-]+): (.*)$", stanza, re.M))
        if "Package" not in fields:
            continue
        name = fields["Package"]
        packages[name] = fields
        for virtual in names(fields.get("Provides", "")):
            provides.setdefault(virtual[0], name)
    return packages, provides


def names(field):
    """'a (>= 1), b:any | c' -> [[a], [b, c]], without versions."""
    out = []
    for group in filter(None, (g.strip() for g in field.split(","))):
        out.append([re.split(r"[\s:(]", alt.strip())[0] for alt in group.split("|")])
    return [g for g in out if g[0]]


def closure(packages, provides, want):
    """want and everything it depends on."""
    chosen, todo = {}, list(want)
    while todo:
        name = todo.pop()
        name = name if name in packages else provides.get(name, name)
        if name in chosen:
            continue
        if name not in packages:
            sys.exit(f"{name} is not in the archive")
        fields = chosen[name] = packages[name]
        for alternatives in names(fields.get("Depends", "")) + names(fields.get("Pre-Depends", "")):
            known = [a for a in alternatives if a in packages or a in provides]
            if not known:
                sys.exit(f"{name} needs {' or '.join(alternatives)}, which is not in the archive")
            todo.append(known[0])
    return chosen


def unpack(deb, root):
    # --keep-directory-symlink: /lib is a link to usr/lib, and must stay one
    ar = subprocess.Popen(["dpkg-deb", "--fsys-tarfile", deb], stdout=subprocess.PIPE)
    subprocess.run(["tar", "-x", "--no-same-owner", "--keep-directory-symlink", "-C", root,
                    "--exclude=./usr/share", "--exclude=./usr/bin", "--exclude=./dev"],
                   stdin=ar.stdout, check=True)
    if ar.wait():
        sys.exit(f"{deb} did not unpack")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("dir", type=pathlib.Path)
    ap.add_argument("--suite", default="trixie")
    ap.add_argument("--mirror", default=MIRROR)
    args = ap.parse_args()
    if not shutil.which("dpkg-deb"):
        sys.exit("needs dpkg-deb (the dpkg package)")

    packages, provides = read_index(args.mirror, args.suite)
    # the C++ library that goes with the release's own compiler: g++ depends on g++-14, say
    gcc = next(m[1] for g in names(packages["g++"]["Depends"]) for m in [re.match(r"g\+\+-(\d+)$", g[0])] if m)
    chosen = closure(packages, provides, WANT + [f"libstdc++-{gcc}-dev"])

    # built beside DIR and moved into place whole, so DIR is never half a sysroot
    tmp = args.dir.with_name(args.dir.name + ".part")
    shutil.rmtree(tmp, ignore_errors=True)
    (tmp / "debs").mkdir(parents=True)
    (tmp / "usr/lib").mkdir(parents=True)
    (tmp / "lib").symlink_to("usr/lib")

    def get(fields):
        data = fetch(f"{args.mirror}/{fields['Filename']}")
        if hashlib.sha256(data).hexdigest() != fields["SHA256"]:
            sys.exit(f"{fields['Filename']}: wrong checksum")
        path = tmp / "debs" / pathlib.Path(fields["Filename"]).name
        path.write_bytes(data)
        return path

    print(f"{args.suite}: {len(chosen)} packages, {sum(int(f['Size']) for f in chosen.values()) / 1e6:.0f} MB")
    with ThreadPoolExecutor(8) as pool:
        for deb in pool.map(get, chosen.values()):
            unpack(deb, tmp)
    shutil.rmtree(tmp / "debs")
    (tmp / "suite").write_text(args.suite + "\n")
    shutil.rmtree(args.dir, ignore_errors=True)
    tmp.rename(args.dir)


if __name__ == "__main__":
    main()
