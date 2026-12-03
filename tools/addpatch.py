#!/usr/bin/env python3
"""addpatch.py IN.bin.gz OUT.bin.gz ADDR=OLD:NEW ... : add 16-bit patches to an image already made, at the end of
its patch table (so in the last group, normally 1ST_READ.BIN). OLD is the halfword the game has there (the resident
checks it before writing NEW). Example, the BIOS checksums of SF Rush 2049 (findpatch.py, "BIOS checksum"):
  addpatch.py rush.bin.gz rush_fix.bin.gz 0x8c072690=0xe18c:0x000b 0x8c072692=0x9326:0xe000 \\
              0x8c0727c8=0xe18c:0x000b 0x8c0727ca=0x9320:0xe000
The words to give are printed by findpatch.py; the OLD halfwords, by dis.sh or a RAM dump of the running game."""
import gzip
import struct
import sys

PATCH_W16 = 2
DIMM_RANGES, DIMM_TRACKS, DIMM_PATCHES = 32, 64, 64


def main(src, dst, specs):
    d = bytearray(gzip.open(src, 'rb').read())
    so, _, sl = struct.unpack_from('<III', d, 0x360)
    bo = (so + sl + 0xffff) & ~0xffff                       # the header after the loader (as convhdr.py)
    po = bo + 40 + 12 * DIMM_RANGES + 12 + 4 * DIMM_TRACKS + 8 + 4 + 28
    table = [struct.unpack_from('<4I', d, po + 16 * i) for i in range(DIMM_PATCHES)]
    n = next(i for i, p in enumerate(table) if p[1] == 0)
    assert n and table[0][1] == 1, 'no patch table there'
    have = {(a, k) for a, k, _v, _e in table[:n]}
    for s in specs:
        a, ov = s.split('=')
        old, new = ov.split(':')
        e = (int(a, 0), PATCH_W16, int(new, 0), int(old, 0))
        assert (e[0], PATCH_W16) not in have, 'already patched: %#x' % e[0]
        assert n < DIMM_PATCHES, 'patch table full'
        struct.pack_into('<4I', d, po + 16 * n, *e)
        print('  %#010x: %#06x -> %#06x' % (e[0], e[3], e[2]))
        n += 1
    with gzip.open(dst, 'wb', 6) as f:
        f.write(d)


if __name__ == '__main__':
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
