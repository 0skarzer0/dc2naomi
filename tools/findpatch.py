#!/usr/bin/env python3
"""findpatch.py FILES_DIR : find the dc2naomi patch points of a Katana game (IP.BIN + 1ST_READ.BIN at 0x8c010000).

Prints, for tools/games.py:
- IP.BIN: whether the standard bootstrap cable read (0x8c008382) and G1 timing table (0x8c00dab4/dac0) are there;
- cable: every read of PDTRA (literal 0xff800030 loaded, then mov.w @Rm,Rn) -> (addr, 2, mov #0,Rn);
- maple: literals of an "address to physical" function (and 0x0fffffff on r4) that are loaded right before a jsr
  whose result goes to @(4,Rn) (SB_MDSTAR) -> (literal, 4, HOOK);
- texture DMA: literals 0x11000000 loaded by a mov.l -> candidates for TEXPATH (0x13000000), to check by hand
  (not every such literal is the texture DMA: Virtua Tennis lost its textures with it);
- G1 timings: aligned literals 0xa05f7484/90/94/a0/b4 and 0xa05f707c in 1ST_READ.BIN -> SCRATCH.
Only addresses and instruction words are printed (nothing from the disc goes into the repository).
"""
import os
import struct
import sys

BASE = 0x8C010000


def u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def movl_target(op, pc):
    """mov.l @(disp,pc),Rn -> (literal address, n) or None"""
    if op >> 12 == 0xD:
        return ((pc & ~3) + 4 + (op & 0xFF) * 4, (op >> 8) & 15)
    return None


def analyze(ip, b, print=lambda *a, **k: None):
    """Patch points of a Katana game: {"ip_std": bool, "cable": [(addr, reg)], "aica": [addr],
    "hook": [addr] (best candidates first), "g1": [addr]}."""
    res = {"ip_std": u16(ip, 0x382) == 0x8532 and u32(ip, 0x5AB4) == 0xA05F7490 and u32(ip, 0x5AC0) == 0xA05F74A0,
           "cable": [], "aica": [], "hook": [], "hook_strict": False, "g1": [], "texdma": []}
    print("IP.BIN 0x382 = %#06x (0x8532 = mov.w @(4,r3),r0 expected), 0x5ab4 = %#010x, 0x5ac0 = %#010x"
          % (u16(ip, 0x382), u32(ip, 0x5AB4), u32(ip, 0x5AC0)))
    n = len(b)
    end = BASE + n

    def lit(a):
        o = a - BASE
        return u32(b, o) if 0 <= o <= n - 4 else None

    # cable
    print("# cable (PDTRA reads)")
    for i in range(0, n - 3, 2):
        t = movl_target(u16(b, i), BASE + i)
        if t and lit(t[0]) == 0xFF800030:
            m = t[1]
            for k in range(1, 4):
                if i + 2 * k + 1 >= n:
                    break
                op = u16(b, i + 2 * k)
                if op & 0xF00F == 0x6001 and (op >> 4) & 15 == m:      # mov.w @Rm,Rn
                    rn = (op >> 8) & 15
                    res["cable"].append((BASE + i + 2 * k, rn))
                    print("    (0x%08X, 2, mov_imm0(%d)),   # cable: mov.w @r%d,r%d (PDTRA) -> mov #0,r%d"
                          % (BASE + i + 2 * k, rn, m, rn, rn))
                    break
            else:
                print("    ? PDTRA loaded at 0x%08X, no mov.w @r%d,Rn right after" % (BASE + i, m))

    # cable type the Dreamcast BIOS leaves in the AICA (0xa0702c00 bits 9:8: shlr8; and #3,r0), as Ikaruga
    print("# cable (AICA 0xa0702c00 bits 9:8)")
    for i in range(0, n - 3, 2):
        t = movl_target(u16(b, i), BASE + i)
        if t and lit(t[0]) == 0xA0702C00:
            for k in range(1, 16):
                if i + 2 * k + 3 >= n:
                    break
                if u16(b, i + 2 * k) == 0x4019 and u16(b, i + 2 * k + 2) == 0xC903:   # shlr8 r0 ; and #3,r0
                    res["aica"].append(BASE + i + 2 * k + 2)
                    print("    (0x%08X, 2, mov_imm0(0)),   # AICA cable bits: and #3,r0 -> mov #0,r0"
                          % (BASE + i + 2 * k + 2))
                    break

    # "to physical" functions
    phys = set()
    for i in range(0, n - 1, 2):
        t = movl_target(u16(b, i), BASE + i)
        if t and lit(t[0]) == 0x0FFFFFFF:
            rx = t[1]
            win = [u16(b, i + 2 * k) for k in range(-3, 4) if 0 <= i + 2 * k < n - 1]
            if ((0x2009 | rx << 4) in win and (0x6043 in win or 0x60F2 in win)) or (rx == 0 and 0x2049 in win):  # and Rx,r0 + mov r4,r0 / and r4,r0
                for s in range(i - 8, i + 2, 2):                       # function start: a few candidates
                    phys.add(BASE + s)
    print("# maple (literal of the to-physical call before SB_MDSTAR)")
    strict, loose, strict_txt, loose_txt = [], [], [], []
    for i in range(0, n - 3, 4):
        v = u32(b, i)
        if (v & 0x1FFFFFFF) | 0x80000000 in phys and (v >> 29) in (0, 4, 5):
            la = BASE + i
            # who loads it
            for j in range(max(0, i - 1024), min(n - 1, i + 4), 2):
                t = movl_target(u16(b, j), BASE + j)
                if t and t[0] == la:
                    rr = t[1]
                    for k in range(1, 24):
                        if j + 2 * k >= n - 1:
                            break
                        op = u16(b, j + 2 * k)
                        if op == (0x400B | rr << 8):                    # jsr @rr
                            after = [u16(b, j + 2 * k + 2 * q) for q in range(1, 24) if j + 2 * k + 2 * q < n - 1]
                            if any(x & 0xF0FF == 0x1001 for x in after[:12]):     # mov.l r0,@(4,Rn)
                                strict.append(la)
                                strict_txt.append("    (0x%08X, 4, HOOK),   # -> %#010x, loaded at 0x%08X, jsr at 0x%08X"
                                              % (la, v, BASE + j, BASE + j + 2 * k))
                            elif any(x & 0xF0FF == 0x2002 for x in after[:3]) and any(x & 0xF00F == 0x1006 for x in after[:10]):
                                # mov.l r0,@Rn (Rn = base+4), then mov.l Rm,@(24,Rn) (SB_MDST = 1)
                                loose.insert(0, la)
                                loose_txt.insert(0, "    (0x%08X, 4, HOOK),   # -> %#010x, loaded at 0x%08X, jsr at 0x%08X (r0,@Rn; MDST)"
                                             % (la, v, BASE + j, BASE + j + 2 * k))
                            elif any(x & 0xF0FF == 0x2002 for x in after[:3]):    # mov.l r0,@Rn (Rn = base+4)
                                loose.append(la)
                                loose_txt.append("    (0x%08X, 4, HOOK),   # -> %#010x, loaded at 0x%08X, jsr at 0x%08X (r0,@Rn)"
                                             % (la, v, BASE + j, BASE + j + 2 * k))
                            break
    for line in strict_txt or loose_txt:
        print(line)
    res["hook"] = list(dict.fromkeys(strict or loose))
    res["hook_strict"] = bool(strict)
    if not (strict or loose):
        print("    ? none found (bsr call or another driver): look by hand")

    print("# G1 timings in 1ST_READ.BIN")
    slot = 0x20
    for i in range(0, n - 3, 4):
        v = u32(b, i)
        if v in (0xA05F7484, 0xA05F7488, 0xA05F748C, 0xA05F7490, 0xA05F7494, 0xA05F74A0, 0xA05F74B4, 0xA05F707C):
            print("    (0x%08X, 4, SCRATCH + 0x%02x),   # %#010x" % (BASE + i, slot, v))
            res["g1"].append(BASE + i)
            slot += 0x10

    # direct texture path 0x11000000 (LMMODE0 = 0) loaded by a mov.l: the channel 2 DMA to it writes nothing to
    # VRAM on a NAOMI 2; its mirror 0x13000000 works and is the same path on a Dreamcast (games.py TEXPATH)
    print("# texture DMA base 0x11000000 (-> TEXPATH 0x13000000)")
    for i in range(0, n - 3, 4):
        if u32(b, i) == 0x11000000:
            la = BASE + i
            for j in range(max(0, i - 1024), i, 2):
                t = movl_target(u16(b, j), BASE + j)
                if t and t[0] == la:
                    res["texdma"].append(la)
                    print("    (0x%08X, 4, TEXPATH),   # loaded at 0x%08X" % (la, BASE + j))
                    break

    # checksum of the Dreamcast BIOS code in RAM (0x8c000000 built as mov #-116,Rn; shll16; shll8, then loops of
    # mov.w @Rm+ ; dt ; add/sub into r0): 0 means a real BIOS. Our resident lives there instead, so the sum is never
    # 0: SF Rush 2049 then redid its menu set-up every frame (slow, no music, no answer to the controls).
    # Patched to rts ; mov #0,r0 at the start of the function (an address some literal points to: it is called).
    print("# BIOS checksum (-> rts ; mov #0,r0)")
    res["biossum"] = []
    words = {u32(b, i) for i in range(0, n - 3, 4)}
    for i in range(0, n - 1, 2):
        op = u16(b, i)
        if op & 0xF0FF != 0xE08C:                                      # mov #-116,Rn
            continue
        rn = (op >> 8) & 15
        nxt = [u16(b, i + 2 * k) for k in range(1, 8) if i + 2 * k < n - 1]
        if (0x4028 | rn << 8) not in nxt or (0x4018 | rn << 8) not in nxt:   # shll16 Rn ; shll8 Rn
            continue
        body = [u16(b, i + 2 * k) for k in range(1, 40) if i + 2 * k < n - 1]
        loop = any(x & 0xF00F == 0x6005 and y & 0xF0FF == 0x4010 for x, y in zip(body, body[1:]))  # mov.w @Rm+ ; dt
        if loop and 0x000B in body and BASE + i in words:
            res["biossum"].append(BASE + i)
            print("    (0x%08X, 2, 0x000B), (0x%08X, 2, mov_imm0(0)),   # BIOS checksum -> rts ; mov #0,r0"
                  % (BASE + i, BASE + i + 2))
    return res


def main(d):
    ip = open(os.path.join(d, "IP.BIN"), "rb").read()
    b = open(os.path.join(d, "1ST_READ.BIN"), "rb").read()
    analyze(ip, b, print=print)


if __name__ == "__main__":
    main(sys.argv[1])
