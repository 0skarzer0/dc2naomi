#!/bin/bash
# build_240p.sh [OUT.bin]
#
# 240p Test Suite (Artemio Urbina, GPL-2.0, github.com/ArtemioUrbina/240pTestSuite), Dreamcast PVR version, for the
# NAOMI 2 of the Crazy Taxi cabinet, REBUILT from its sources against KallistiOS 680d1862 + the NAOMI_HOST patch
# (the released .cdi is a plain KallistiOS program: no NAOMI fixes).
#
# Video: the NAOMI_HOST patch makes vid_check_cable() say VGA, so the suite starts as it does on a Dreamcast with a
# VGA box: 640x480 progressive, 31 kHz (VIDEO_480P_SL: the 240p patterns line-doubled with software scanlines; the
# options also offer 480p without scanlines and the 480-line patterns). The 15 kHz modes (240p, 480i, 288p, 576i)
# are hidden by the suite itself with a VGA cable, which is what a 31 kHz-only monitor needs.
#
# What it does:
#   1. KallistiOS 680d1862 + ../mk64/kos-680d1862-naomi_host.patch (own tree) and the kos-ports it links with
#      (zlib, libkmg). KOS_TREE / PORTS_TREE can point at an existing tree (e.g. NesterDC SE's) to skip this.
#   2. The suite at a fixed commit (cloned, never copied into this repository) + our changes, all under NAOMI_HOST:
#      - controller.c: no Jump Pack effect code (680d1862's purupuru_effect_t is the older one; no Jump Pack on a
#        NAOMI anyway).
#   3. "make nofftorde": no FFTW (the microphone lag test needs a Dreamcast microphone) and no Dreameye display.
#   4. Disc: our 1ST_READ.BIN (unscrambled) + IP.BIN from makeip + the suite's 0GDTEX.pvr and mdf/ (MDFourier audio,
#      read from /cd/), then dc2naomi with the profile 240p.
#
# Needs: sh-elf GCC 13-15 in /opt/toolchains/dc/sh-elf, KOS_NAOMI_ENV (environ.sh of a KOS_SUBARCH=naomi tree, for
# dc2naomi's loader), git, curl, python3, genisoimage.
# Environment: WORK (default $HOME/240p-build), KOS_NAOMI_ENV (default /opt/toolchains/dc/kos-naomi/environ.sh),
#              JOBS (3), PROFILE (240p, or 240p_dbg: KallistiOS log and diagnostics on screen), KOS_TREE, PORTS_TREE.
set -eo pipefail   # (not -u: KallistiOS's environ.sh reads unset variables)
HERE=$(cd "$(dirname "$0")" && pwd)
D2N=$(cd "$HERE/../.." && pwd)
PROFILE=${PROFILE:-240p}
OUT=$(realpath -m "${1:-$D2N/build/${PROFILE}_dc2naomict.bin}")
WORK=${WORK:-$HOME/240p-build}
KOS_NAOMI_ENV=${KOS_NAOMI_ENV:-/opt/toolchains/dc/kos-naomi/environ.sh}
JOBS=${JOBS:-3}

KOS_URL=https://github.com/KallistiOS/KallistiOS.git
KOS_REV=680d1862
PORTS_URL=https://github.com/KallistiOS/kos-ports.git
PORTS_REV=f4faacc42faaf552625777b7709e871a827e1055
SUITE_URL=https://github.com/ArtemioUrbina/240pTestSuite.git
SUITE_REV=ef373f9ab056e0cfdb0296bee678559c7de99dd4
PORTS="zlib libkmg"

say() { echo; echo "== $*"; }
[ -f "$KOS_NAOMI_ENV" ] || { echo "no $KOS_NAOMI_ENV (KallistiOS with KOS_SUBARCH=naomi, for the loader)" >&2; exit 1; }
mkdir -p "$WORK"

# 1. KallistiOS + NAOMI_HOST, own tree; kos-ports in their own tree too
KOS=${KOS_TREE:-$WORK/kos}
if [ ! -f "$KOS/lib/dreamcast/libkallisti.a" ] ||
   ! git -C "$KOS" apply -R --check "$D2N/homebrew/mk64/kos-680d1862-naomi_host.patch" 2>/dev/null; then
    [ -z "$KOS_TREE" ] || { echo "KOS_TREE=$KOS is not a built KallistiOS $KOS_REV with the NAOMI_HOST patch" >&2; exit 1; }
    say "KallistiOS $KOS_REV + NAOMI_HOST"
    [ -d "$KOS/.git" ] || git clone -q "$KOS_URL" "$KOS"
    git -C "$KOS" checkout -q -f "$KOS_REV"
    git -C "$KOS" apply "$D2N/homebrew/mk64/kos-680d1862-naomi_host.patch"
    sed -e "s#^export KOS_BASE=.*#export KOS_BASE=\"$KOS\"#" -e "s#^export KOS_PORTS=.*#export KOS_PORTS=\"$WORK/kos-ports\"#" \
        "$KOS/doc/environ.sh.sample" > "$KOS/environ.sh"
    sed -i 's#^export KOS_CFLAGS="${KOS_CFLAGS} -O2"#export KOS_CFLAGS="${KOS_CFLAGS} -DNAOMI_HOST"\n&#' "$KOS/environ.sh"
    grep -q NAOMI_HOST "$KOS/environ.sh"
    rm -f "$KOS/lib/dreamcast/libkallisti.a"
    (source "$KOS/environ.sh" && cd "$KOS" && make -j"$JOBS")
fi
source "$KOS/environ.sh" >/dev/null 2>&1
[ -z "$PORTS_TREE" ] || export KOS_PORTS=$PORTS_TREE
if [ -z "$PORTS_TREE" ]; then
    [ -d "$KOS_PORTS/.git" ] || git clone -q "$PORTS_URL" "$KOS_PORTS"
    git -C "$KOS_PORTS" checkout -q "$PORTS_REV"
fi
# zlib.net keeps only the latest zlib: 1.3.2 from its GitHub releases (kos-ports checks size and SHA-256)
Z=$KOS_PORTS/zlib/dist/zlib-1.3.2.tar.gz
if [ ! -f "$KOS_PORTS/lib/libz.a" ] && [ "$(stat -c %s "$Z" 2>/dev/null)" != 1502830 ]; then
    mkdir -p "$(dirname "$Z")"; curl -sfL -o "$Z" https://github.com/madler/zlib/releases/download/v1.3.2/zlib-1.3.2.tar.gz
fi
for p in $PORTS; do
    lib=$p.a; [ $p = zlib ] && lib=libz.a
    [ -f "$KOS_PORTS/lib/$lib" ] && continue
    say "kos-ports: $p"; (cd "$KOS_PORTS/$p" && make install clean)
done

# 2. the suite + our changes (fresh copy every time)
[ -d "$WORK/240pTestSuite/.git" ] || git clone -q "$SUITE_URL" "$WORK/240pTestSuite"
git -C "$WORK/240pTestSuite" cat-file -e "$SUITE_REV^{commit}" 2>/dev/null || git -C "$WORK/240pTestSuite" fetch -q origin
git -C "$WORK/240pTestSuite" checkout -q -f "$SUITE_REV"
SRC=$WORK/src; rm -rf "$SRC"; cp -r "$WORK/240pTestSuite/240psuite/Dreamcast/PVR" "$SRC"
python3 -I - "$SRC" <<'PY'
import os, sys
src = sys.argv[1]
def edit(name, old, new):
    p = os.path.join(src, name)
    with open(p, encoding="latin-1", newline="") as f: s = f.read()
    nl = "\r\n" if "\r\n" in s else "\n"
    old, new = old.replace("\n", nl), new.replace("\n", nl)
    assert s.count(old) == 1, (name, old[:60])
    with open(p, "w", encoding="latin-1", newline="") as f: f.write(s.replace(old, new))
# KallistiOS 680d1862 has the older purupuru_effect_t (no cont/motor/fpow...); a NAOMI has no Jump Pack
edit("controller.c",
     "\tif (dev->info.function_data[0] & 0x00000001) {\n\t\tpurupuru_effect_t effect = {0};\n",
     "#ifndef NAOMI_HOST\n\tif (dev->info.function_data[0] & 0x00000001) {\n\t\tpurupuru_effect_t effect = {0};\n")
edit("controller.c",
     "\t\treturn (purupuru_rumble(dev, &effect) == MAPLE_EOK);\n\t}\n",
     "\t\treturn (purupuru_rumble(dev, &effect) == MAPLE_EOK);\n\t}\n#endif\n")
print("240p: NAOMI changes applied")
PY

# 3. build
say "240p Test Suite (nofftorde)"
make -C "$SRC" -j"$JOBS" nofftorde

# 4. disc and dc2naomi
DISC=$WORK/disc; rm -rf "$DISC"; mkdir -p "$DISC"
cp -r "$SRC/0GDTEX.pvr" "$SRC/mdf" "$DISC/"
cp "$SRC/main.bin" "$DISC/1ST_READ.BIN"
printf '%s\n' "Device Info   : CD-ROM1/1" "Area Symbols  : JUE" "Peripherals   : E000F10" "Product No    : T0001" \
    "Version       : V2.030" "Release Date  : 20261203" "Boot Filename : 1ST_READ.BIN" "SW Maker Name : ARTEMIO URBINA" \
    "Game Title    : 240P TEST SUITE" > "$WORK/ip.txt"
"$KOS/utils/makeip/makeip" "$WORK/ip.txt" "$DISC/IP.BIN" >/dev/null
say "dc2naomi: $PROFILE -> $OUT"
cd "$D2N"; mkdir -p "$(dirname "$OUT")"
(source "$KOS_NAOMI_ENV" && REBUILD=1 ./build.sh "$PROFILE" "$DISC" "$OUT")
python3 -I - "$OUT" <<'PY'
import gzip, os, sys
src = sys.argv[1]; name = os.path.basename(src)
with open(src + ".gz", "wb") as raw, gzip.GzipFile(filename=name, mode="wb", fileobj=raw, compresslevel=6, mtime=0) as gz:
    with open(src, "rb") as f:
        while (b := f.read(1 << 20)): gz.write(b)
print(src + ".gz", os.path.getsize(src + ".gz"), "bytes")
PY
