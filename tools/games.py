"""Per-game settings for build_image.py.

Patches come in groups, one per program as it sits in memory: `file` is the
file on the disc (IP.BIN = the 16 sectors of the system area), `base` the
address it is loaded at (written through P1, 0x8c...). Every patch is
(address, size, new value); the build script reads the original value from
the file, so the resident part only patches memory that still holds it, and
each group starts with a check word taken from the same file. HOOK = the
resident maple hook. The disc files never go into this repository: the
values here are addresses and instruction words only.

How to find the three things a Katana game needs patched (see HANDOFF.md):
- cable type: the read of PDTRA (0xff800030, or @(4,PCTRA 0xff80002c)) ->
  mov #0,Rn (VGA);
- maple: the literal with the "address to physical" function the driver
  calls right before writing SB_MDSTAR (base+4) and SB_MDST (base+24) -> HOOK;
- G1 bus timings (0xa05f7484.., 0xa05f7490/94, 0xa05f74a0, 0xa05f74b4) in
  hardware init tables -> aimed at spare RAM (SCRATCH).
"""

HOOK = 0xFFFFFFFF
G2CHK0 = 0xFFFFFFFE  # resident G2 FIFO check with a timeout (SB_FFST bit 0)
G2CPU = 0xFFFFFFFC   # resident g2cpu: G2 DMA start done by the CPU
G2CHK4 = 0xFFFFFFFD  # the same for bit 4
HOOKST = 0xFFFFFFFB  # KallistiOS maple_dma_addr(): the maple hook, and its result written to SB_MDSTAR
PDPOS = 0xFFFFFFF7   # resident pd_pos: Power Drift's stream position for its mixer
PDMON = 0xFFFFFFF8   # (debug) resident pd_mon: Power Drift's sound tick with measurements
TRAMP = "tramp"  # value for a jump literal: through the resident (patches the next program first)
# The channel 2 DMA to the direct texture path at 0x11000000 (LMMODE0 = 0) writes nothing to VRAM on a
# NAOMI 2 (measured on the board, CH2TEST); its mirror at 0x13000000 (LMMODE1 = 0) works, and is the
# same path on a Dreamcast. Texture DMA bases 0x11000000 -> 0x13000000.
TEXPATH = 0x13000000
# A call literal of a function taking such a destination in r4: through a resident stub that turns
# 0x11xxxxxx into 0x13xxxxxx (only one shared function per program: up to 4 different targets).
R4FIX = "r4fix"
SCRATCH = 0xADD7F000  # RES_SCRATCH in resident.h


def mov_imm0(reg):
    """mov #0,Rn"""
    return 0xE000 | reg << 8


GAMES = {
    # Daytona USA 2001 (US). First attempt: black screen on the real board.
    "daytona": {
        "title": "DAYTONA USA DC",
        "pads": "menu",       # START (on release), START + lever = up/down, lever = B/A, wheel lock = left/right
        "region": 1,          # USA
        "language": 1,        # English
        "layout": "rebuild",  # needs re-encoded music to fit 512 MB
        "volume": "DAYTONAUSA",
        "music_rate": 32000,
        "flags": 0x0004,      # no user break (the UBC hangs the real board: the old 0x0001 sampler
                              # used it, which is probably why Daytona was black on the board)
        "hook_pc": [],
        "groups": [
            {"file": "IP.BIN", "base": 0x8C008000, "patches": [
                (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type: VGA
                (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
                (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
            ]},
            {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
                (0x8C1D21EE, 2, 0x000B),               # syCblCheck (copy 1): rts
                (0x8C1D21F0, 2, mov_imm0(0)),          #   mov #0,r0 -> VGA
                (0x8C1F6866, 2, 0x000B),               # syCblCheck (copy 2)
                (0x8C1F6868, 2, mov_imm0(0)),
                (0x8C1E966C, 4, HOOK),                 # maple: address-to-physical call
                # (2026-11-09: aimed at SCRATCH, not at 0xac00fe00.. in the Katana system area as before)
                (0x8C1F3764, 4, SCRATCH + 0x20),       # G1RWC.. (0xa05f7484) -> RAM
                (0x8C1F3778, 4, SCRATCH + 0x30),       # G1GDRC, G1GDWC (0xa05f74a0)
                (0x8C1F3784, 4, SCRATCH + 0x40),       # G1CRDYC.. (0xa05f74b4)
            ]},
        ],
    },

    # Yu Suzuki Game Works Vol. 1 (Japan; the Shenmue II bonus disc).
    # 1ST_READ.BIN = a 64 KB monitor (copied to 0x8c004000, own VBR at
    # 0x8c00f400) + the menu YSC.BIN at 0x8c020000, which runs OutRun,
    # Hang-On, After Burner II and Space Harrier as overlays with its own
    # drivers. Power Drift is a program of its own: the menu puts LOADER.BIN
    # at 0x8c800000, copies PD.BIN to 0x8c010000 and jumps there; on exit
    # PD goes through mon.bin and LOADER.BIN (at 0x0c800000), which loads
    # 1ST_READ.BIN again and jumps to 0x0c010000.
    "ysgw": {
        "title": "YU SUZUKI GAME WORKS",
        "pads": "ysgw",       # default wheel controls; START + wheel full right/left = plane/driving controls
        "region": 0,          # Japan
        "language": 0,        # Japanese
        "layout": "gdi",      # original sector layout (213 MB: track 6 + system area)
        # no user break (0x0004): on the real board the program-start break (DBR) hung right as
        # 1ST_READ.BIN started (license screen, then black). Trampolines + GD-ROM polls instead.
        "flags": 0x0004,
        "hook_pc": [0x8C010000, 0x0C010000],
        "groups": [
            {"file": "IP.BIN", "base": 0x8C008000, "patches": [
                (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type: mov.w @(4,r3),r0 -> VGA
                (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490 (GD PIO timing)
                (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0 (GD DMA timing)
            ]},
            {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
                (0x8C1F58C6, 2, mov_imm0(2)),          # YSC cable: mov.w @r1,r2 (PDTRA) -> mov #0,r2
                (0x8C1F1F60, 4, HOOK),                 # YSC maple: literal of the call before SB_MDSTAR
                (0x8C053688, 4, TRAMP),                # YSC: jmp to PD.BIN at 0x8c010000 -> trampoline
                (0x8C2151B0, 4, TEXPATH),              # YSC texture DMA: 0x11000000 + VRAM offset
                # YSC: every call of the ch2 DMA queue function 0x8c2122a0 (destination in r4)
                (0x8C206338, 4, R4FIX), (0x8C2065F4, 4, R4FIX), (0x8C2098F0, 4, R4FIX),
                (0x8C20CDCC, 4, R4FIX), (0x8C214698, 4, R4FIX), (0x8C2151B4, 4, R4FIX),
            ]},
            {"file": "PD.BIN", "base": 0x8C010000, "patches": [
                (0x8C01B766, 2, mov_imm0(4)),          # Power Drift cable: mov.w @r3,r4 -> mov #0,r4
                (0x8C032D44, 4, HOOK),                 # Power Drift maple
                (0x8C02A404, 4, TEXPATH),              # Power Drift texture DMA
                # Power Drift's music: the stream position its mixer asks for, through the resident (pd_pos in
                # resident.c has the whole story). For measurements: (0x8C010598, 4, PDMON) puts the resident's pd_mon
                # in front of the game's 125 Hz sound tick (read pdmon[] over the NetDIMM, wipi-side script in HANDOFF).
                (0x8C011CA4, 4, PDPOS),
            ]},
            {"file": "LOADER.BIN", "base": 0x8C800000, "patches": [
                (0x8C80BCA6, 2, mov_imm0(2)),          # loader cable (runs at 0x0c80bca6)
                (0x8C8112DC, 4, HOOK),                 # loader maple
                (0x8C800480, 4, TRAMP),                # loader: jsr to 1ST_READ.BIN at 0x0c010000 -> trampoline
                (0x8C822B4C, 4, TEXPATH),              # loader texture DMA
            ]},
        ],
    },
    # Namco Museum (USA, 2000; Mass Media). One program: 1ST_READ.BIN at 0x8c010000,
    # Shinobi 1.43 + KAMUI2 (1999), no G1 timing writes of its own. Has Pole Position.
    "nmus": {
        "title": "NAMCO MUSEUM",
        "pads": "pole",       # menu controls + Pole Position: gas = A, brake = B, lever = R (Low/High)
        # no VMU: with the emulated VMU the board stays black after the SEGA logo (nmus5); without, it plays (2026-11-09)       # plain START (on release), START + lever = up/down, wheel lock = left/right
        "region": 1,          # USA
        "language": 1,        # English
        "layout": "gdi",
        "flags": 0x0004,      # no user break
        "hook_pc": [],
        "groups": [
            {"file": "IP.BIN", "base": 0x8C008000, "patches": [
                (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
                (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
                (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
            ]},
            {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
                (0x8C0A8782, 2, mov_imm0(4)),          # cable: mov.w @r3,r4 (PDTRA) -> mov #0,r4
                (0x8C02E860, 4, HOOK),                 # maple: address-to-physical call before SB_MDSTAR
                (0x8C01A0C0, 4, TEXPATH),              # KAMUI2 texture DMA: 0x11000000 | VRAM offset
                # (2026-11-09) The SB_FFST bit 5 patch (0x8C0A9944 tst #32 -> tst #0) is now only in
                # "nmus_ffst": the real hang was most likely the resident's PCTRA write (removed).
            ]},
        ],
    },
    # Crazy Taxi 2 (USA, 2001; Hitmaker). One program: 1ST_READ.BIN at 0x8c010000, Shinobi 1.76.
    # Only boot patches: the maple driver calls its address-to-physical routine (0x8c16852e) with bsr,
    # so there is no literal for the hook yet (controls not adapted).
    "ct2": {
        "title": "CRAZY TAXI 2",
        "region": 1,          # USA
        "language": 1,        # English
        "layout": "gdi",
        "flags": 0x0004,      # no user break
        "hook_pc": [],
        "groups": [
            {"file": "IP.BIN", "base": 0x8C008000, "patches": [
                (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
                (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
                (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
            ]},
            {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
                (0x8C15E656, 2, mov_imm0(4)),          # cable: mov.w @r3,r4 (PDTRA) -> mov #0,r4
            ]},
        ],
    },
    # Ikaruga (Japan, 2002; Treasure). One program: 1ST_READ.BIN 1 MB at 0x8c010000, Shinobi (cvFs/gdCi 1.03).
    # Boot patches only (controls not adapted). SB_FFST waits test bits 0 and 4.
    "ikaruga": {
        "title": "IKARUGA",
        "pads": "joy",        # standard NAOMI cabinet: 2 sticks, 6 buttons per player, 2 STARTs
        "region": 0,          # Japan
        "language": 0,        # Japanese
        "layout": "gdi",
        "flags": 0x0004,      # no user break
        "hook_pc": [],
        "groups": [
            {"file": "IP.BIN", "base": 0x8C008000, "patches": [
                (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
                (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
                (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
            ]},
            {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
                (0x8C04D0E4, 2, mov_imm0(0)),          # cable: mov.w @r3,r0 (PDTRA) -> mov #0,r0
                # The game first asks the cable type the Dreamcast BIOS leaves in the AICA register
                # 0xa0702c00 (bits 9:8; function 0x8c04d03c: shlr8; and #3,r0). A NAOMI never wrote it,
                # and a 3 there sends the game on to a "composite" (15 kHz) mode, which a VGA monitor
                # cannot show. and #3,r0 -> mov #0,r0: always VGA.
                (0x8C04D05C, 2, mov_imm0(0)),
                # maple: literal of the "address to physical" call (0x8c04ae50, and 0x0fffffff) right
                # before the start of the maple DMA (r8 = SB_MDSTAR, then 1 -> SB_MDST) -> resident hook,
                # so the game talks to the resident's controller (JVS inputs) instead of the MIE.
                (0x8C048758, 4, HOOK),
            ]},
        ],
    },
}

# Ikaruga with the G2 FIFO watch (diagnostics): the two Shinobi "G2 FIFO empty?" checks
# (0x8c044c28: SB_FFST bit 0, 0x8c045308: bit 4; each `mov.l @(12,pc),r2; mov.l @r2,r0; tst #n,r0;
# movt r3; rts; mov.l r3,@r4`) become `mov.l @(4,pc),r0; jmp @r0; nop; nop; .long resident`, so a
# wait that never ends gives up after ~1 s and draws rows 16-19 (see resident.c, g2chk).
import copy as _copy
GAMES["ikaruga_g2"] = _copy.deepcopy(GAMES["ikaruga"])
GAMES["ikaruga_g2"]["groups"][1]["patches"] += [
    (0x8C044C28, 2, 0xD001), (0x8C044C2A, 2, 0x402B), (0x8C044C2C, 2, 0x0009), (0x8C044C2E, 2, 0x0009),
    (0x8C044C30, 4, G2CHK0),
    (0x8C045308, 2, 0xD001), (0x8C04530A, 2, 0x402B), (0x8C04530C, 2, 0x0009), (0x8C04530E, 2, 0x0009),
    (0x8C045310, 4, G2CHK4),
]

# Ikaruga without the sound uploads (test): the G2 DMA start function of the sound library
# (0x8c04522c, the only caller 0x8c04f8de) returns 0 at once: no sound bank ever goes to the AICA.
# Hangs in Flycast too (no end callback: the .MLT loader waits for it forever). Superseded by g2cpu.
GAMES["ikaruga_nosnd"] = _copy.deepcopy(GAMES["ikaruga"])
GAMES["ikaruga_nosnd"]["groups"][1]["patches"] += [
    (0x8C04522C, 2, 0x000B),   # mov.l r14,@-r15 -> rts
    (0x8C04522E, 2, 0xE000),   # mov.l r13,@-r15 -> mov #0,r0
]

# Ikaruga with the sound library's G2 DMA start (0x8c04522c) sent to the resident g2cpu: the data
# goes to the AICA by CPU and the game's end-of-DMA handler (0x8c044cbc) runs a few ms later from
# TMU2, as the interrupt would (on the board the AICA G2 DMA never ends: ADST stays 1). Reaches the
# title in Flycast with no real G2 DMA at all. Build with tools/drvpatch.py (AICA 8 MB mode) on top.
GAMES["ikaruga_g2cpu"] = _copy.deepcopy(GAMES["ikaruga"])
GAMES["ikaruga_g2cpu"]["groups"][1]["patches"] += [
    (0x8C04522C, 2, 0xD001), (0x8C04522E, 2, 0x402B), (0x8C045230, 2, 0x0009), (0x8C045232, 2, 0x0009),
    (0x8C045234, 4, G2CPU),
]

# Ikaruga with the AICA G2 DMA started by the CPU alone: ADTSEL = 0 (the library writes 5 = hardware
# trigger | suspend enable). On the board ADSUSP bit 4 (DMA request input from the AICA) read 0, while
# in Flycast it is 1 from the second transfer on: with suspend enabled the DMA may wait for a request
# that never comes. The earlier CPU-trigger test wrote 4 and kept suspend enable.
GAMES["ikaruga_tsel0"] = _copy.deepcopy(GAMES["ikaruga"])
GAMES["ikaruga_tsel0"]["groups"][1]["patches"] += [
    (0x8C0452A6, 2, 0xE100),   # mov.l @(20,r14),r1 (desc TSEL) -> mov #0,r1
    (0x8C0452A8, 2, 0xE300),   # or r1,r3 -> mov #0,r3
]

# Virtua Tennis (USA; Hitmaker). One program: 1ST_READ.BIN 2 MB at 0x8c010000. Its sound goes to the
# AICA by CPU, not by G2 DMA (Flycast trace: only the G2 DMA library's setup transfer), so it tells
# whether the G2 DMA stall Ikaruga hits is what stops every game on the board. Boot patches only.
GAMES["vt"] = {
    "title": "VIRTUA TENNIS",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "gdi",
    "flags": 0x0004,      # no user break
    "hook_pc": [],
    "groups": [
        {"file": "IP.BIN", "base": 0x8C008000, "patches": [
            (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
            (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
            (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
        ]},
        {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
            (0x8C1EA8AA, 2, mov_imm0(4)),          # cable: mov.w @r3,r4 (PDTRA) -> mov #0,r4
        ]},
    ],
}

# Virtua Athlete 2000 (USA; Hitmaker, 2000). Made for Dreamcast first, ported to NAOMI in 2002 (Virtua
# Athletics, GDS-0019). One program: 1ST_READ.BIN 1.7 MB at 0x8c010000, Shinobi 1.69, sd for DC 2.02.07,
# CRI ADX. The NAOMI version runs the same code on "Kunoichi for NAOMI 0.96" (syG2 1.02.01, sd 2.02.11);
# its G2 DMA start function is the same as the Dreamcast one. Boot patches only.
GAMES["va"] = {
    "title": "VIRTUA ATHLETE 2000",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "gdi",
    "flags": 0x0004,      # no user break
    "hook_pc": [],
    "groups": [
        {"file": "IP.BIN", "base": 0x8C008000, "patches": [
            (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
            (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
            (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
        ]},
        {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
            (0x8C19325A, 2, mov_imm0(4)),          # cable: mov.w @r3,r4 (PDTRA) -> mov #0,r4
        ]},
    ],
}

# Virtua Athlete with the AICA G2 DMA started by the CPU alone (ADTSEL 0), as ikaruga_tsel0.
GAMES["va_tsel0"] = _copy.deepcopy(GAMES["va"])
GAMES["va_tsel0"]["groups"][1]["patches"] += [
    (0x8C1943FA, 2, 0xE100),   # mov.l @(20,r14),r1 (desc TSEL) -> mov #0,r1
    (0x8C1943FC, 2, 0xE300),   # or r1,r3 -> mov #0,r3
]

# Midway's Greatest Arcade Hits Vol. 2 (USA, 2001; Digital Eclipse). A Windows CE disc: IP.BIN boots
# 0WINCEOS.BIN (the CE kernel, at 0x8c010000), which loads its DLLs and the emulators (Spy Hunter,
# 720°, Gauntlet, Paperboy, Rampage...). 28 high-density tracks (data 3 and 30, 26 CDDA music tracks
# the resident does not play). CE reads the cable type from the AICA register 0x2c00, which the
# resident now sets to VGA at boot. Boot patches only (no maple hook: Windows CE has MAPLE.DLL).
GAMES["mw2"] = {
    "title": "MIDWAY ARCADE HITS 2",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "gdi",
    "boot": "0WINCEOS.BIN",
    "flags": 0x0004,      # no user break
    "hook_pc": [],
    "groups": [
        {"file": "IP.BIN", "base": 0x8C008000, "patches": [
            (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
            (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
            (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
        ]},
    ],
}

# Re-Volt (USA, 1999; Acclaim). One program: 1ST_READ.BIN 2.9 MB at 0x8c010000, Shinobi 1.43 with the
# Audio64 sound driver (SFX/AUDIO64.DRV). Music in 14 CDDA tracks (not played by the resident).
# Boot patches only.
GAMES["rv"] = {
    "title": "RE-VOLT",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "gdi",
    "flags": 0x0004,      # no user break
    "hook_pc": [],
    "groups": [
        {"file": "IP.BIN", "base": 0x8C008000, "patches": [
            (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
            (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
            (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
        ]},
        {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
            (0x8C0F2082, 2, mov_imm0(4)),          # cable: mov.w @r3,r4 (PDTRA) -> mov #0,r4
            # Shinobi 1.43 G2 library: the same SB_FFST bit 5 wait as Namco Museum (0x8c0a9944):
            # tst #32,r0 -> tst #0,r0
            (0x8C0F2FE4, 2, 0xC800),
        ]},
    ],
}

# Crazy Taxi 2 with the maple hook: the DMA start (0x8c166e40..5e: r8 = SB_MDSTAR, jsr to the
# address-to-physical function 0x8c16852e through the literal 0x8c166ee0) -> resident hook, so the
# game talks to the resident (JVS inputs) instead of the MIE. On the board the plain ct2 got past the
# logo to the memory card screen about 1 time in 6: the maple scan of the MIE is a suspect.
GAMES["ct2h"] = _copy.deepcopy(GAMES["ct2"])
GAMES["ct2h"]["groups"][1]["patches"] += [
    (0x8C166EE0, 4, HOOK),
]


# DreamShell (DC-SWAT, https://github.com/DC-SWAT/DreamShell) by netboot: a KallistiOS program, so the loader
# and the resident just play the Dreamcast BIOS. SOURCE is a directory with IP.BIN (a standard SEGA one, here
# taken from the user's own disc: the boot patches below are those of Virtua Tennis), 1ST_READ.BIN = DS_CORE.BIN
# with KallistiOS's top of RAM lowered from 0x8e000000 to 0x8dc00000 (the resident lives there) and the DS/
# folder of the release. DreamShell finds its root at /cd/DS (KallistiOS iso9660 through the GD syscalls).
GAMES["ds"] = {
    "title": "DREAMSHELL",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "DREAMSHELL",
    "flags": 0x0404,      # no user break, GD DMA reads in one call
    "hook_pc": [],
    "groups": [
        {"file": "IP.BIN", "base": 0x8C008000, "patches": [
            (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
            (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
            (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
        ]},
        {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
            (0x8C25D4C4, 4, 0x8DC00000),           # arch_stack_32m (4.0.4 release): top of RAM below the resident
        ]},
    ],
}


# The same with EMU_DS_CORE.BIN of the release (built with DS_EMU: no IDE/SD probe at start, so nothing pokes the
# G1 ATA registers, which on NAOMI are the cartridge port) and without KallistiOS's G1 bus protection unlock in
# cdrom_init (write 0x1fffff to 0xa05f74e4 and read the whole BIOS so the bus checks it): on NAOMI that bus is the
# NetDIMM's, and with a multibios the check may fail and lock it. First seen on the board: DreamShell alive (GD
# calls going on) but black, as if every read came back as garbage.
GAMES["ds_emu"] = dict(GAMES["ds"], groups=[
    GAMES["ds"]["groups"][0],
    {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
        (0x8C25D4C4, 4, 0x8DC00000),           # arch_stack_32m: top of RAM below the resident
        (0x8C15BA1E, 2, 0x0018),               # cdrom_init: cmp/eq #3,r0 (protection passed?) -> sett: skip the unlock
    ]},
])


# dc2naomi/tools/dstest (built against the DC-SWAT KallistiOS fork, Dreamcast build): DreamShell's boot steps
# with readable text on the screen. Same disc layout as "ds" (the DS/ folder), its own 1ST_READ.BIN.
GAMES["dstest"] = dict(GAMES["ds"], title="DSTEST", groups=[GAMES["ds"]["groups"][0]])


# DEBUG_DS_CORE.BIN of the release (DS_DEBUG: KallistiOS log level KDEBUG, timings; IDE/SD probes on). With
# CONSOLE=1 the whole log is drawn on the screen.
GAMES["ds_dbg"] = dict(GAMES["ds"], groups=[
    GAMES["ds"]["groups"][0],
    {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
        (0x8C25D504, 4, 0x8DC00000),           # arch_stack_32m (DEBUG core): top of RAM below the resident
    ]},
])

# Namco Museum with the old SB_FFST bit 5 patch (Shinobi 1.43 G2 library waits, interrupts masked, for bit 5 to
# clear; newer libraries and KOS test bits 0 and 4): tst #32,r0 -> tst #0,r0.
GAMES["nmus_ffst"] = dict(GAMES["nmus"], groups=[
    GAMES["nmus"]["groups"][0],
    dict(GAMES["nmus"]["groups"][1], patches=GAMES["nmus"]["groups"][1]["patches"] + [(0x8C0A9944, 2, 0xC800)]),
])

# F355 Challenge: Passione Rossa (USA, 2000; AM2). One program: 1ST_READ.BIN 1.6 MB at 0x8c010000 (KAMUI 1.11,
# Shinobi maple driver with the context at +0x10bc/+0x10f4 as Power Drift). Its startup also writes the G1 GD
# timings (0x8c011046, only in one config mode) and sets SB_MDAPRO = 0x6155404f (the resident reopens it).
def _katana_drive(title, cable, hook):
    return {
        "title": title,
        "pads": "menu",       # START (on release), START + lever = up/down, lever = B/A, wheel lock = left/right
        # no VMU: the emulated VMU fails on the board (Namco Museum black, F355 stuck at Now Loading, 2026-11-09)
        "region": 1,          # USA
        "language": 1,        # English
        "layout": "gdi",
        "flags": 0x0004,      # no user break
        "hook_pc": [],
        "groups": [
            {"file": "IP.BIN", "base": 0x8C008000, "patches": [
                (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
                (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
                (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
            ]},
            {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
                (cable, 2, mov_imm0(2)),               # cable: mov.w @r1,r2 (PDTRA 0xff800030) -> mov #0,r2
                (hook, 4, HOOK),                       # maple: literal of the "to physical" call before SB_MDSTAR
                (0x8C011128, 4, SCRATCH + 0x20),       # startup G1 timings: 0xa05f7490/94
                (0x8C01112C, 4, SCRATCH + 0x30),       #   0xa05f74a0
                (0x8C011130, 4, SCRATCH + 0x40),       #   0xa05f707c
            ]},
        ],
    }


GAMES["f355"] = _katana_drive("FERRARI 355 DC",  # no title starting "F355": Flycast takes it for the arcade F355 (own BIOS)
                                  0x8C0DE946, 0x8C0EC81C)
# 18 Wheeler: American Pro Trucker (USA, 2001; AM2). Same startup and maple driver (KAMUI2, Shinobi).
GAMES["w18"] = _katana_drive("18 WHEELER DC", 0x8C15B2A6, 0x8C16A580)
# Board, 2026-11-10: the "menu" map has no X/Y, so the view (Y) could not be changed; "wheel" gives
# START + gas = Y (change view) and START + brake = X (horn).
GAMES["w18"]["pads"] = "wheel"

# Namco Museum without the emulated VMU (to tell a VMU problem from a maple one on the board).
GAMES["nmus_novmu"] = dict(GAMES["nmus"], vmu=False)


# Fighting games for the standard NAOMI cabinet (2 sticks, 6 buttons per player, 2 STARTs): mandos `joy`.
# Patch points found with tools/findpatch.py (cable read of PDTRA, maple "to physical" literal), checked by hand.
def _katana_joy(title, region, language, patches):
    return {
        "title": title,
        "pads": "joy",
        "region": region,
        "language": language,
        "layout": "gdi",
        "flags": 0x0004,      # no user break
        "hook_pc": [],
        "groups": [
            {"file": "IP.BIN", "base": 0x8C008000, "patches": [
                (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
                (0x8C00DAB4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
                (0x8C00DAC0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
            ]},
            {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": patches},
        ],
    }


# The King of Fighters: Dream Match 1999 (USA). 42 CDDA tracks (music): the resident plays no CDDA.
GAMES["kof99"] = _katana_joy("KOF DREAM MATCH 1999", 1, 1, [
    (0x8C1109F2, 2, mov_imm0(4)),   # cable: mov.w @r3,r4 (PDTRA) -> mov #0,r4
    (0x8C1D28B0, 4, HOOK),          # maple: to-physical 0x8c1d3f06, result to @r8 = SB_MDSTAR
])
# The Last Blade 2 (USA). To-physical 0x8c033230 (`mov.l @r15,r0; and r3,r0`, not found by findpatch).
GAMES["lb2"] = _katana_joy("LAST BLADE 2 DC", 1, 1, [
    (0x8C014EB0, 2, mov_imm0(0)),   # cable: mov.w @r3,r0 (PDTRA) -> mov #0,r0
    (0x8C014E28, 2, mov_imm0(0)),   # cable bits the DC BIOS leaves in AICA 0xa0702c00: and #3,r0 -> mov #0,r0
    (0x8C030DE4, 4, HOOK),          # maple: literal loaded at 0x8c030d4a, then SB_MDST = 1
])
# 911 MB of data. To fit the 512 MB NetDIMM the 29 character story movies (ZSFD/NN_*.SFD) all point at the shortest
# one (25_SHIGEN2.SFD, 6 MB) and their data is left out. Left out as zeros instead, the opening hangs (Flycast).
GAMES["lb2"]["alias"] = (["ZSFD/[0-2][0-9]_*.SFD"], "ZSFD/25_SHIGEN2.SFD")
# Gekka no Kenshi 2 / The Last Blade 2 Final Edition (Japan, T3107M V1.003) with a community VGA patch (IP.BIN
# peripherals 07BBA10; the USA disc above has the VGA bit clear and always sets 480i/15 kHz, "OUT OF RANGE" on a
# 31 kHz cabinet). Videos re-encoded with tools/sfdbatch.py so the disc fits (477 -> 106 MB, no alias needed).
# findpatch's automatic cable guesses (0x8c13a47e, 0x8c15d38a) are NOT PDTRA reads and hang it after the SEGA logo.
GAMES["lb2fe"] = _katana_joy("GEKKA NO KENSHI2 FINAL EDITION", 0, 0, [
    (0x8C132B7E, 2, mov_imm0(4)),   # cable: mov.w @r3,r4 (PDTRA) -> mov #0,r4
    (0x8C15588A, 2, mov_imm0(0)),   # cable: mov.w @r0,r0 (PDTRA, the VGA patch's own check) -> mov #0,r0
    (0x8C14ADD8, 4, HOOK),          # maple: to-physical 0x8c14c426
    # Bug in the VGA patch's own mode code: it stores VO_STARTY field 1 shifted (0x00280000) in the variable the
    # game adds its vertical offset to every frame; in 320x240 mode the offset is -8 -> VO_STARTY 0x0027fff8,
    # field 1 = line 1016 and the screen stays black after the SNK logo (attract and music go on). shll16 r0 ->
    # extu.w r1,r0 stores 0x28.
    (0x8C1557D2, 2, 0x601D),
])
# Street Fighter III: 3rd Strike (USA). 1ST_READ.BIN is 14 MB (up to 0x8cdeaa00).
GAMES["sf3ts"] = _katana_joy("SF3 THIRD STRIKE DC", 1, 1, [
    (0x8CD6A7A6, 2, mov_imm0(4)),   # cable
    (0x8CD89DE8, 4, HOOK),          # maple: to-physical 0x8cd8b436
])
# Street Fighter III: Double Impact (USA).
GAMES["sf3di"] = _katana_joy("SF3 DOUBLE IMPACT DC", 1, 1, [
    (0x8C08210A, 2, mov_imm0(4)),   # cable
    (0x8C091A10, 4, HOOK),          # maple: to-physical 0x8c09305e
])
# 1ST_READ.BIN only loads the menu, GAMESEL/GAMESEL.BIN, linked at 0x8cd00000 (its literals give it away: the
# to-physical function is at file offset 0x170a1e and its literal says 0x8ce70a1e), and the menu loads one of the
# two games at 0x8c010000 (over 1ST_READ): SFNG/SF3_1ST.BIN (New Generation) or SFNG2/SF3_2ND.BIN (2nd Impact).
# Each has its own maple driver and cable read, patched like the first (the resident re-applies the groups on
# every GD-ROM call, each group gated by its check word). Same patterns as 1ST_READ (findpatch at the right base).
# Disc reads in pieces of 8 KB (4 sectors) per EXEC_SERVER call instead of 64 KB: the game reads about once a
# second while playing and each 64 KB piece cost a visible stop on the board (tried live: 32, 4, 16, 8; the user
# chose 4).
GAMES["sf3di"]["read_chunk"] = 4
GAMES["sf3di"]["groups"] += [
    {"file": "GAMESEL/GAMESEL.BIN", "base": 0x8CD00000, "patches": [
        (0x8CE5C666, 2, mov_imm0(4)),   # cable
        (0x8CE6F3D0, 4, HOOK),          # maple: to-physical 0x8ce70a1e
    ]},
    {"file": "SFNG/SF3_1ST.BIN", "base": 0x8C010000, "patches": [
        (0x8C4FBBEA, 2, mov_imm0(4)),   # cable
        (0x8C50CFEC, 4, HOOK),          # maple: to-physical 0x8c50e63a
    ]},
    {"file": "SFNG2/SF3_2ND.BIN", "base": 0x8C010000, "patches": [
        (0x8C62428A, 2, mov_imm0(4)),   # cable
        (0x8C636C6C, 4, HOOK),          # maple: to-physical 0x8c6382ba
    ]},
]
# Super Puzzle Fighter II X for Matching Service (Japan).
GAMES["spf2x"] = _katana_joy("SUPER PUZZLE FIGHTER IIX", 0, 0, [
    (0x8C1AB24E, 2, mov_imm0(4)),   # cable
    (0x8C1D0BE4, 4, HOOK),          # maple: to-physical 0x8c1d2232
])
# Super Street Fighter II X for Matching Service (Japan).
GAMES["ssf2x"] = _katana_joy("SUPER STREET FIGHTER IIX", 0, 0, [
    (0x8C2310CA, 2, mov_imm0(4)),   # cable
    (0x8C26C150, 4, HOOK),          # maple: to-physical 0x8c26d79e
])
# The King of Fighters 2002 (Japan, En/Ja) and Garou: Mark of the Wolves (USA): the SNK engine of Last Blade 2
# (same cable code at the same addresses, AICA cable read too).
GAMES["kof02"] = _katana_joy("KOF 2002 DC", 0, 1, [
    (0x8C015838, 2, mov_imm0(0)),   # cable: mov.w @r3,r0 (PDTRA) -> mov #0,r0
    (0x8C0157B0, 2, mov_imm0(0)),   # AICA cable bits: and #3,r0 -> mov #0,r0
    (0x8C032B54, 4, HOOK),          # maple: to-physical 0x8c034fa0, then SB_MDST = 1
])
GAMES["motw"] = _katana_joy("MARK OF THE WOLVES DC", 1, 1, [
    (0x8C015838, 2, mov_imm0(0)),   # cable
    (0x8C0157B0, 2, mov_imm0(0)),   # AICA cable bits
    (0x8C032B2C, 4, HOOK),          # maple: to-physical 0x8c034f78
])


# OutRun 2006 Coast 2 Coast, fan demo for Dreamcast (homebrew, KallistiOS 2.x; "OUTRUN DC DEMO", v24, 2026-11-09).
# Not a Katana game: KOS does its own hardware set-up. Same treatment as DreamShell (SYNCREAD, top of RAM below the
# resident), plus our maple hook in KOS's own maple driver. 598 MB of data: the attract movie and five songs are
# aliased to fit 512 MB.
GAMES["or2006"] = {
    "title": "OUTRUN 2006 C2C",
    "region": 2,          # Europe (the disc says JUE)
    "language": 1,        # English
    "layout": "gdi",
    "pads": "wheel",
    "flags": 0x1404,      # no user break, GD DMA reads in one call, 1ST_READ.BIN started directly (homebrew IP.BIN)
    "hook_pc": [],
    "alias": [(["MVATTR.VQV"], "MVTS.VQV"),
              (["MUS18.ADP", "MUS16.ADP", "MUS17.ADP", "MUS5.ADP", "MUS4.ADP"], "MUS3.ADP")],
    "groups": [
        {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
            (0x8C0862F4, 4, 0x8DC00000),   # arch_stack_32m 0x8e000000 -> top of RAM below the resident
            (0x8C04FBCC, 4, HOOKST),       # maple_dma_addr(): literal 0x1fffffff -> maple_hook_mdstar
            (0x8C04FBC2, 2, 0x412B),       #   and r1,r4 -> jmp @r1
            (0x8C04FBC4, 2, 0x0009),       #   mov.l (SB_MDSTAR),r1 -> nop (delay slot)
            (0x8C04B6BA, 2, 0x0018),       # cdrom_init: cmp/eq #3,r0 -> sett (skip the G1 bus unlock)
            (0x8C0581F4, 2, 0x0008),       # vid_check_cable(): tst r0,r0 -> clrt: VGA, no PCTRA write
            (0x8C058512, 2, 0x0008),       # vid_set_mode(): the same inlined check
            (0x8C0588D2, 2, 0x0008),       # vid_init(): the same
        ]},
    ],
}

# OutRun DC demo v37 (homebrew by ArkRetro, https://github.com/ArkRetro; KallistiOS 2.x; IP.BIN dated 2026-11-12):
# the same treatment as or2006 (v24) at the addresses of this build (found by the same code patterns). 846 MB of
# data (the 137 MB "0.0" file is zero filler): 28 big songs MUS0..MUS27 (~14 MB each) do not fit in 512 MB, so the
# user chose to keep the first four and the other 24 play one of them (MUS4, 8, 12... -> MUS0; 5, 9... -> MUS1...):
# 502 MB. The short music (MUS28 and up) and the videos stay. For the Crazy Taxi cabinet.
GAMES["or37"] = {
    "title": "OUTRUN DC DEMO 37",
    "region": 2,
    "language": 1,
    "layout": "gdi",
    "pads": "wheel",
    "flags": 0x1404,
    "vmu": True,
    "hook_pc": [],
    "alias": [
        (['MUS4.ADP', 'MUS8.ADP', 'MUS12.ADP', 'MUS16.ADP', 'MUS20.ADP', 'MUS24.ADP'], 'MUS0.ADP'),
        (['MUS5.ADP', 'MUS9.ADP', 'MUS13.ADP', 'MUS17.ADP', 'MUS21.ADP', 'MUS25.ADP'], 'MUS1.ADP'),
        (['MUS6.ADP', 'MUS10.ADP', 'MUS14.ADP', 'MUS18.ADP', 'MUS22.ADP', 'MUS26.ADP'], 'MUS2.ADP'),
        (['MUS7.ADP', 'MUS11.ADP', 'MUS15.ADP', 'MUS19.ADP', 'MUS23.ADP', 'MUS27.ADP'], 'MUS3.ADP'),
    ],
    "groups": [
        {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
            (0x8C0A36B0, 4, 0x8DC00000),   # arch_stack_32m 0x8e000000 -> top of RAM below the resident
            (0x8C06BD7C, 4, HOOKST),       # maple_dma_addr() (0x8c06bd70): literal 0x1fffffff -> maple_hook_mdstar
            (0x8C06BD72, 2, 0x412B),       #   and r1,r4 -> jmp @r1
            (0x8C06BD74, 2, 0x0009),       #   mov.l (SB_MDSTAR),r1 -> nop (delay slot)
            (0x8C06740A, 2, 0x0018),       # cdrom_init: cmp/eq #3,r0 -> sett (skip the G1 bus unlock)
            (0x8C074414, 2, 0x0008),       # vid_check_cable(): tst r0,r0 -> clrt: VGA, no PCTRA write
            (0x8C074732, 2, 0x0008),       # vid_set_mode(): the same inlined check
            (0x8C074AF2, 2, 0x0008),       # vid_init(): the same
        ]},
    ],
}

# OutRun 2006 Coast 2 Coast, ArkRetro's demo (https://github.com/ArkRetro/ORC2CDC, "Turbo v3", 3539fa6) built from
# its sources for the NAOMI (homebrew/orc2cdc): KallistiOS d81aa3f with the NAOMI_HOST patch does what the or2006 /
# or37 binary patches did (top of RAM below the resident, maple through the resident, G1 bus, video cable), so no
# patches here; with -D__KOS_GCC_32MB__ it uses the RAM up to the resident (28 MB). To fit the 512 MB NetDIMM without
# compressing anything (user's choice, 2026-11-18): no movies, no OutRunners, no Crazy Taxi car (the menu keeps them
# locked: -DSIN_OR_TAXI) and every long song is a copy of MUS0 (stored once). Not identified by checksum (every build
# changes it): app/dc2naomi.py --perfil orc3. For the Crazy Taxi cabinet.
GAMES["orc3"] = {
    "title": "OUTRUN 2006 C2C NAOMI",
    "region": 2,
    "language": 1,
    "layout": "gdi",
    "pads": "wheel",
    "flags": 0x1444,      # + DIMM_DMA: the NetDIMM copied by G1 DMA, not PIO (measured on the board: fewer hitches)
    "vmu": True,
    "hook_pc": [],
    "groups": [],
}

# Sega Rally 2 (USA, 1999; Sega). A Windows CE disc like mw2: IP.BIN boots 0WINCEOS.BIN. Music in 17 CDDA
# tracks (4-20; not played by the resident). Boot patches only, to start the study of Windows CE.
CETICK = 0xFFFFFFF9        # PATCH_CETICK: the resident's ce_tick_isr
CEMAPLE = 0xFFFFFFFA       # PATCH_CEMAPLE: the resident's ce_maple_isr
GAMES["sr2"] = dict(GAMES["mw2"], title="SEGA RALLY 2 DC", pads="wheel", vmu=True, groups=GAMES["mw2"]["groups"] + [
    # 0WINCEOS.BIN is a container with a 0x800-byte header (see GdiDisc.boot in build_image.py), so base =
    # 0x8c010000 - 0x800. The kernel's interrupt handler for ISTNRM & IML4NRM (0x8c02e0ac): the branch for bits
    # 12/13 (maple DMA end, SYSINTR 18) at 0x8c02e114 becomes a jump to the resident (see ce_maple_poll).
    {"file": "0WINCEOS.BIN", "base": 0x8C00F800, "patches": [
        (0x8C02E194, 4, CEMAPLE),   # literal 0xffffcfff (used only there) -> ce_maple_isr
        (0x8C02E116, 2, 0x432B),    # and r3,r2 -> jmp @r3
        (0x8C02E118, 2, 0x0009),    # mov #18,r0 -> nop
        # The timer tick handler (0x8c02e228) through the resident too (ce_tick: serves the NetDIMM peek).
        (0x8C02E24C, 4, CETICK),    # literal 0xffd80000 -> ce_tick_isr
        (0x8C02E22C, 2, 0x412B),    # mov.w @(16,r1),r0 -> jmp @r1 (delay slot: and #255,r0)
    ]},
])
# 30 FPS mode on by default. TITLE.DLL (title screen) checks four button codes every frame; the last one
# (Up, A, Down, Down, Left, Right, B, B, Up) sets bit 31 of the game's option word (**0x1000ebf0), the hidden
# "30 FPS" mode (steadier than the default variable rate). Its check (0x1000123c) is replaced by code that
# sets the bit every frame, with no sound. Bit 0 = the "60 FPS" code (…, B, B, Down), left as it is.
GAMES["sr2"]["disc_patches"] = [("TITLE.DLL", 0x63C,
    bytes.fromhex("42655367" "08477e06" "a8261689" "01755224" "09e2"),
    bytes.fromhex("48d11261" "3ed31265" "52623b22" "222519a0" "0900"))]
GAMES["sr2_diag"] = dict(GAMES["sr2"], flags=GAMES["sr2"]["flags"] | 0x0008)   # rows of bits on screen (DIMM_DIAG)

# Sega Rally 2 "DX Edition" (2026-11-25): Pitito's Spanish translation v2.0 over the Japanese v1.04 disc (IP.BIN
# "JUE", 1999-01-13), in two variants: "DX" (Escort with the Model 3 DX Repsol livery) and "DX EUROPEAN" (the
# European cars). Both: the same 0WINCEOS.BIN (the Japanese kernel) and TITLE.DLL (30 FPS already fixed: no disc
# patch). The kernel routines are the same as the USA ones, moved: the maple branch +0x2a8 (0x8c02e3bc: mov.l
# literal 0x8c02e43c, and r3,r2, mov #18,r0) and the tick handler +0x2b8 (0x8c02e4e0, literal 0x8c02e504). Each
# literal is loaded only there. The older IP.BIN has its init table at 0x8c00dfd4 / 0x8c00dfe0 (0x5ab4 / 0x5ac0
# hold zeros). The disc does not fit (510 / 513 MB of files): the four menu songs MISC/*.WAV (44.1 kHz stereo,
# 85 MB) are built at 22.05 kHz stereo with tools/wavhalf.py (the same player streams BGM/*.WAV at 22.05 kHz mono)
# and WITHFILES=FOLDER (build_image.py).
_SR2JP = [
    {"file": "IP.BIN", "base": 0x8C008000, "patches": [
        (0x8C008382, 2, mov_imm0(0)),          # bootstrap cable type -> VGA
        (0x8C00DFD4, 4, SCRATCH + 0x00),       # init table: 0xa05f7490
        (0x8C00DFE0, 4, SCRATCH + 0x10),       # init table: 0xa05f74a0
    ]},
    {"file": "0WINCEOS.BIN", "base": 0x8C00F800, "patches": [
        (0x8C02E43C, 4, CEMAPLE),   # literal 0xffffcfff -> ce_maple_isr
        (0x8C02E3BE, 2, 0x432B),    # and r3,r2 -> jmp @r3
        (0x8C02E3C0, 2, 0x0009),    # mov #18,r0 -> nop
        (0x8C02E504, 4, CETICK),    # literal 0xffd80000 -> ce_tick_isr
        (0x8C02E4E4, 2, 0x412B),    # mov.w @(16,r1),r0 -> jmp @r1 (delay slot: and #255,r0)
    ]},
]
GAMES["sr2dx"] = dict(GAMES["mw2"], title="SEGA RALLY 2 DX", pads="wheel", vmu=True, groups=_SR2JP)
GAMES["sr2eu"] = dict(GAMES["sr2dx"], title="SEGA RALLY 2 DX EUROPEAN")
# (debug) with the black box (DIMM_BLACKBOX): the last 128 VMU frames and their answers, read over the NetDIMM
GAMES["sr2dx_box"] = dict(GAMES["sr2dx"], flags=GAMES["sr2dx"]["flags"] | 0x20000)
GAMES["sr2eu_box"] = dict(GAMES["sr2eu"], flags=GAMES["sr2eu"]["flags"] | 0x20000)


# Yu Suzuki Game Works split into one image per game (2026-11-11). The menu program (YSC, in 1ST_READ.BIN) runs
# "scenes" from a table (0x8c2505c4, 12 bytes each, started by 0x8c0dc7e0(scene, arg)): 1 = boot, 4 = logos + title +
# game menu, 8 = OutRun, 9 = After Burner II, 10 = Hang-On, 11 = Space Harrier; Power Drift is a separate program
# (0x8c05e000 loads LOADER.BIN at 0x8c800000 and PD.BIN at 0x8c010000). The menu picks the game in 0x8c25cc10
# (0 Hang-On, 1 Space Harrier, 2 OutRun, 3 After Burner II, 4 Power Drift; reset to 4 by 0x8c17cbe0) and launches it
# from its info screen (0x8c17d400) through 0x8c17b720(scene, 1).
# Each image: the title takes START by itself, the menu takes its game at once, and its info screen launches it, so
# leaving a game (or its game over back to the menu) comes straight back into it. OutRun, Hang-On and Power Drift also
# boot straight into the game (the boot task 0x8c0ca060 starts its scene, or the Power Drift launcher, instead of
# scene 1: no logos). After Burner II and Space Harrier go through logos, title and menu (~45 s): started as a scene at
# boot they stayed on a grey / black screen in Flycast (in Flycast they do not run through the menu either; After
# Burner II does on the real board).
def _ysgw_one(title, pads, game, boot):
    g = _copy.deepcopy(GAMES["ysgw"])
    g["title"] = title
    g["pads"] = pads
    p = g["groups"][1]["patches"]
    p += [
        (0x8C17BD32, 2, 0x0009),                   # title: bt.s (START not pressed) -> nop: START by itself
        (0x8C17CD74, 2, 0x0009),                   # menu grid: bt.s (no START/A) -> nop: to the info screen at once
        (0x8C17D42A, 2, 0x0009),                   # info screen: bf.s (no START) -> nop: launch at once
    ]
    if game != 4:
        p += [(0x8C17CBE8, 2, 0xE100 | game)]      # menu reset: mov #4,r1 -> mov #game,r1 (the game chosen)
    if boot == "pd":
        p += [(0x8C0CA068, 2, 0xE400),             # boot task: mov #1,r4 -> mov #0,r4
              (0x8C0CA080, 4, 0x8C05E000)]         # boot task: start_scene literal -> the Power Drift launcher
    elif boot:
        p += [(0x8C0CA068, 2, 0xE400 | boot)]      # boot task: start_scene(1, 0) -> start_scene(boot, 0)
    return g


# Power Drift's music crackled on the board (2026-11-11; fixed by PDPOS above, see pd_pos in resident.c). With it
# goes this: the mixer's constant at PD.SHX+0x7a4 (mov.w literal of 0x0ca9c8a0), how far ahead of the AICA's play
# position it writes, 0x02c4 (354 samples, 8 ms) -> 0x0ac4 (23 ms more), so that a late tick is not heard before the
# mixer has caught up. (Alone it changes nothing: tested.) Only Power Drift loads this file.
GAMES["ysgw"]["disc_patches"] = [("PD.SHX", 0x7a4, bytes.fromhex("c402"), bytes.fromhex("c40a"))]

GAMES["outrun"] = _ysgw_one("OUTRUN", "wheel", 2, 8)
GAMES["hangon"] = _ysgw_one("HANG-ON", "wheel", 0, 10)
GAMES["powerdrift"] = _ysgw_one("POWER DRIFT", "wheel", 4, "pd")
GAMES["afterburner2"] = _ysgw_one("AFTER BURNER II", "ab2", 3, 0)
GAMES["spaceharrier"] = _ysgw_one("SPACE HARRIER", "plane", 1, 0)


# Mario Kart 64 for Dreamcast (jnmartin84/mk64-dc, commit 1cbad2ef, 2026/08/23), built from the N64
# decompilation against KallistiOS 680d1862. Like DreamShell above, it is a KallistiOS program on a
# rebuilt disc: SOURCE is a directory with IP.BIN (from KOS makeip and the repo's ip.txt),
# 1ST_READ.BIN = loader.bin (unscrambled: the GD-ROM path does not scramble), mk64.bin, ghost.ico,
# kart.ico and the dc_data/ folder. The loader reads /cd/dc_data/common_data.bin and /cd/mk64.bin by
# their lower-case names, so the disc needs Rock Ridge.
#
# No patches: NOIPBOOT (flag 0x1000) skips the IP.BIN bootstrap and jumps straight to 1ST_READ.BIN,
# which is what a KallistiOS program wants (it sets up the video mode itself), and it means the
# home-made makeip bootstrap never runs, so none of DreamShell's IP.BIN patch offsets apply here.
# The game is a 16 MB Dreamcast build (mk64.bin 8.45 MB + 4.74 MB of bss), so it never reaches
# 0x8dc00000 where the resident lives and needs no top-of-RAM patch.
#
# Controls (the user's choice, tried on the board 2026-11-13): pads "mk64" = gas = N64 A, brake = N64 B,
# lever forward = R (hop/drift), lever back = Z (use item), START = START (on release; START + lever =
# up/down in menus, wheel lock = left/right), wheel 2.5x faster around the centre. 2026-11-26: START + brake =
# N64 L, gas + START = stick down.
GAMES["mk64"] = {
    "title": "MARIO KART 64",
    "pads": "mk64",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "rebuild",
    "rock_ridge": True,   # lower-case and long names
    "volume": "MARIOKART64",
    "flags": 0x9404,      # no user break, GD DMA reads in one call, no IP.BIN bootstrap, emulated VMU
                          # (2026-12-03: options and records in /vmu/a1/mk64.rec, ghosts as Pak files)
    "hook_pc": [],
    "groups": [],
}

# The same with CONSOLE=1: the game's own printf drawn on the screen as text. Its loader prints the
# asset it is reading and a progress bar, and KallistiOS prints its init, so a hang says where it is.
GAMES["mk64_dbg"] = dict(GAMES["mk64"], title="MARIO KART 64 DBG", flags=0x9C0C)  # + DIAG: restores the loader's 31 kHz timings

# In Spanish: the same game built from the ROM with blade133bo's patch (ESPATCH=... homebrew/mk64/build_mk64.sh,
# the text moved into the source by homebrew/mk64/mk64_es.py).
GAMES["mk64es"] = dict(GAMES["mk64"], title="MARIO KART 64 ES")

# Diddy Kong Racing for Dreamcast (Bruceleeto/Diddy-Kong-Racing, commit c405d21d, 2026-11-24), built from the N64
# decompilation against KallistiOS 680d1862 with homebrew/mk64/kos-680d1862-naomi_host.patch by the dkr-naomi
# repository (build_dkr.sh). Same rebuilt disc as Mario Kart 64: IP.BIN from makeip, 1ST_READ.BIN = the game
# (unscrambled) and the port's cdrom/ tree (assets/, build/dc/: lower-case names, so Rock Ridge). Sound is the port's
# own AICA firmware (AICAflow). Saves go to the emulated VMU. Controls: Mario Kart 64's map for now (gas = A, brake =
# B, lever = R hop / Z item). Not tried yet, not even in Flycast.
GAMES["dkr"] = {
    "title": "DIDDY KONG RACING",
    "pads": "mk64",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "DIDDYKONGRACING",
    # NO_UBC, GD DMA reads in one call, no IP.BIN bootstrap, emulated VMU (as Mario Kart 64; the KallistiOS patch turns
    # off fs_iso9660's CD streams, whose 32-byte pieces wait for a G1 DMA end interrupt the resident does not give)
    "flags": 0x9404,
    "hook_pc": [],
    "groups": [],
}
GAMES["dkr_dbg"] = dict(GAMES["dkr"], title="DIDDY KONG RACING DBG", flags=0x9C0C)  # + DIAG and CONSOLE

# F-Zero X (US rev0) built from the N64 decompilation by fzerox-naomi (https://github.com/0skarzer0/fzerox-naomi,
# build_fzerox.sh), the same way as Mario Kart 64 and Diddy Kong Racing: KallistiOS 9926b70a + NAOMI_HOST (the
# dkr-naomi patch). The disc holds IP.BIN, 1ST_READ.BIN (code), ROM.BIN (the cartridge data) and AUDIOTBL.BIN
# (the sound samples), which the program reads into place at boot. Pads: "fzx", the user's scheme (2026-11-27,
# resident.h DIMM_PAD_FZX).
GAMES["fzerox"] = {
    "title": "F-ZERO X",
    "pads": "fzx",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "FZEROX",
    "flags": 0x9404,      # as dkr: NO_UBC, GD DMA reads in one call, no IP.BIN bootstrap, emulated VMU
    "hook_pc": [],
    "groups": [],
}
GAMES["fzerox_dbg"] = dict(GAMES["fzerox"], title="F-ZERO X DBG", flags=0x9C0C)  # + DIAG and CONSOLE

# Ridge Racer (PlayStation, J, SLPS-00001) by rr-naomi (https://github.com/0skarzer0/rr-naomi, build_rr.sh): the C of
# kazuyette's rr-decomp compiled for the SH-4, the PsyQ libraries on KallistiOS 9926b70a + NAOMI_HOST. The disc holds
# IP.BIN, 1ST_READ.BIN, PSX.EXE (the game's data is taken from it at boot) and DATA.ISO (the data track's files).
GAMES["rr"] = {
    "title": "RIDGE RACER",
    # 2026-12-03, the user's choice: lever = up/down (the neGcon's gears: down = up a gear, up = down a gear),
    # START + lever = B/A (neGcon B/A), START + brake/gas = X/Y (neGcon R / L) as in "wheel"
    "pads": "wheelud",
    "region": 1,
    "language": 1,
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "RIDGERACER",
    "flags": 0x9404,      # as fzerox: NO_UBC, GD DMA reads in one call, no IP.BIN bootstrap, emulated VMU
    "hook_pc": [],
    "groups": [],
}
GAMES["rr_dbg"] = dict(GAMES["rr"], title="RIDGE RACER DBG", flags=0x9C0C)  # + DIAG and CONSOLE

# Virtua Racing Deluxe (32X, USA) by vr32x-naomi (https://github.com/0skarzer0/vr32x-naomi, build_vr.sh): the core of
# PokaMilkTea's VirtuaRacingDeluxeEnhanced (PicoDrive + the race's 3D rewritten in C) on KallistiOS 9926b70a +
# NAOMI_HOST (the dkr-naomi patch). The disc holds IP.BIN, 1ST_READ.BIN and the user's ROM (VR.32X), which the program
# loads at boot. Pads: "wheelud" (2026-12-02, the user's scheme: a 3-button Mega Drive pad): wheel = left/right (the
# port reads it in analog), lever = up/down (gears), gas = B, brake = A (analog in the race), START + gas = C (view);
# the port turns the map's Y into C and keeps the pedals while START is held (port/main.c pad_read).
GAMES["vr32x"] = {
    "title": "VIRTUA RACING DELUXE",
    "pads": "wheelud",
    "region": 1,          # USA
    "language": 1,        # English
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "VR32X",
    "flags": 0x1404,      # NO_UBC, GD DMA reads in one call, no IP.BIN bootstrap (the game saves nothing)
    "hook_pc": [],
    "groups": [],
}
GAMES["vr32x_dbg"] = dict(GAMES["vr32x"], title="VIRTUA RACING DBG", flags=0x1C0C)  # + DIAG and CONSOLE

# RoboCop for Neo Geo CD (Teo Tormo's port of Data East's arcade game, https://teo-tormo.itch.io/robocop-neogeo) running
# in IMR Technology's DreamNeo CD 4.0 (Ian Michael), the release "[DNCD - 4.0 ROBOCOP][RELEASE]" (2026-10-21): a
# self-booting CDI, session 1 = 16 CD audio tracks (the music), session 2 = the emulator and the game's files. The
# emulator is KallistiOS (git master of 2026-07-28, a 16 MB build), closed source, so it is patched like the OutRun
# demos (or2006/or37), with the NAOMI lessons of Mario Kart 64's KallistiOS (HANDOFF "Mario Kart 64"). Addresses found
# in the descrambled 1ST_READ.BIN through KallistiOS's export table (name -> address, rc/tools/exports.py in HANDOFF).
# The music is CD audio played by the drive (cdrom_cdda_play(track, track + 1, 0, CDDA_TRACKS) from the emulator's
# CD thread, its length taken from the TOC): "cdda": True puts the audio tracks in the image and the whole TOC in the
# header, and the resident plays them (DIMM_CDDA) on AICA channels 62/63 (the emulator uses 0 and 1 for its stream,
# rings at 0x11000/0x16000) from 0x1f0000. Standard cabinet (Pi .250), 2 players.
GAMES["robocop_dncd"] = {
    "title": "ROBOCOP NEOGEO CD DNCD",   # 31 kHz: vid_check_cable says VGA (see robocop_dncd15 for 15 kHz)
    "region": 1,
    "language": 1,
    "layout": "gdi",
    "pads": "joy",
    "flags": 0x201404,     # GD DMA reads in one call, no IP.BIN bootstrap, no user break, BIOS font (DIMM_BFONT:
                           # the emulator's video-mode menu is drawn with bfont: VGA 640x480 = 31 kHz, NTSC/PAL 640x480
                           # (IL) = 15 kHz; it waits there for button 1 = A)
    "vmu": True,           # the Neo Geo CD BIOS saves go to the VMU
    "cdda": True,
    "cdda_channels": (62, 63),
    "cdda_ring": 0x1F0000,
    "hook_pc": [],
    "groups": [
        {"file": "1ST_READ.BIN", "base": 0x8C010000, "patches": [
            (0x8C09C684, 4, HOOKST),       # maple_dma_addr() (0x8c09c678): literal 0x1fffffff -> maple_hook_mdstar
            (0x8C09C67A, 2, 0x412B),       #   mov.l (SB_MDSTAR),r2 -> jmp @r1
            (0x8C09C67C, 2, 0x0009),       #   and r4,r1 -> nop (delay slot)
            (0x8C094832, 2, 0x0009),       # cdrom_init: no G1 bus unlock (mov.l r2,@(0xa05f74e4) -> nop,
            (0x8C094834, 2, 0xA004),       #   and the 2 MB read of the BIOS -> bra 0x8c094840)
            (0x8C0A6C50, 2, 0x000B),       # vid_check_cable(): rts / mov #0,r0 = VGA, no PCTRA write (it kills the
            (0x8C0A6C52, 2, 0xE000),       #   NAOMI 2's TA)
            (0x8C02766A, 2, 0xC900),       # the emulator's channel start: wait for SB_FFST bit 5 -> no wait
        ] + [(a, 2, 0xC900) for a in (     # g2_lock() in KallistiOS's g2_read/write: and #32,r0 -> and #0,r0 (SB_FFST bit 5
            0x8C0984CA, 0x8C098516, 0x8C09855E, 0x8C0985AA, 0x8C0985F2, 0x8C09863E,   # never clears on the NAOMI: the
            0x8C09868E, 0x8C0986EE, 0x8C09874E, 0x8C0987AE, 0x8C09880E, 0x8C09886E,   # wait, with the interrupts off,
            0x8C0A9ED6, 0x8C0A9FA4, 0x8C0AA080, 0x8C0AA15C, 0x8C0AA240, 0x8C0AA272,   # freezes the board: Mario Kart
            0x8C0AA330, 0x8C0AA3FC, 0x8C0AA4C8, 0x8C0AA58C, 0x8C0AA654, 0x8C0AA6A2,   # 64, point 6)
            0x8C0AA6F2, 0x8C0AA7BC, 0x8C0AA84C, 0x8C0AA95E, 0x8C0AA9AC, 0x8C0AAA5C,
            0x8C0AAB22, 0x8C0AAC44, 0x8C0AFA08)]},
    ],
}

# The same at 15 kHz (2026-11-19). KallistiOS forces VGA timing (31 kHz) whenever vid_check_cable() says VGA, whatever
# mode is asked for, and the NAOMI's monitor switch is not read by it: so the frequency is chosen by the cable we
# report. Here it says RGB (2, a Dreamcast with a SCART cable): KallistiOS and the emulator's video menu (RGB 640x480
# IL / RGB 640x480) then work as on a console at 15 kHz. One image per monitor, no switch to move.
import copy as _copy
GAMES["robocop_dncd15"] = _copy.deepcopy(GAMES["robocop_dncd"])
GAMES["robocop_dncd15"]["title"] = "ROBOCOP NEOGEO CD DNCD 15K"
GAMES["robocop_dncd15"]["groups"][0]["patches"] = [
    (a, n, 0xE002) if (a, n, v) == (0x8C0A6C52, 2, 0xE000) else (a, n, v)   # vid_check_cable: mov #2,r0 = RGB
    for a, n, v in GAMES["robocop_dncd"]["groups"][0]["patches"]] + [
    # the menu's RGB list (table entries 5 and 6) has only 480i: "RGB 640x480" is KOS mode 4 = 640x480 NTSC interlaced,
    # like "RGB 640x480 IL" (read on the board: SPG_CONTROL 0x150, 525 lines). Entry 6 becomes "RGB 320x240", KOS
    # mode 2 = 320x240 NTSC progressive (240p, near the Neo Geo's 320x224): no interlace flicker on the monitor
    (0x8C0BF240, 4, 0x8C0BF4E4), (0x8C0BF244, 4, 2)]

# NesterDC (pqrs-org/NesterDC, NES emulator for Dreamcast; core Nester GPL2), ported by us to the current
# KallistiOS (680d1862 + NAOMI_HOST patch) with a new minimal frontend. Same layout as Mario Kart 64: a
# KallistiOS program on a rebuilt disc (IP.BIN + 1ST_READ.BIN = the program itself, unscrambled). The ROM
# is linked into the program (fs_ramdisk), so the user builds one image per game with their own .nes.
GAMES["nesterdc"] = {
    "title": "NESTERDC",
    "pads": "nes",
    "region": 1,
    "language": 1,
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "NESTERDC",
    "flags": 0x1404,      # same as mk64: no user break, GD DMA reads in one call, no IP.BIN bootstrap
    "hook_pc": [],
    "groups": [],
}
# NesterDC SE (Scherzo, 2005; sources 2005-12-24 in 0skarzer0/NesterDC, NesterDCSE/), rebuilt by
# homebrew/nesterse/build_nesterse.sh against KallistiOS 680d1862 + homebrew/mk64's NAOMI_HOST patch (SE's own
# binary, KallistiOS 1.3 without that patch, gave a black screen on the board). Disc = the v1.1 release files
# (Christuserloeser, 2008: only its .js scripts differ from 1.0) with our 1ST_READ.BIN (unscrambled), the ROMs in
# NES/. Its menus and settings use the VMU: emulated VMU, as Mario Kart 64.
GAMES["nesterse"] = {
    "title": "NESTERSE",
    "pads": "nes",
    "region": 1,
    "language": 1,
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "NESTERSE",
    "flags": 0x9404,      # as mk64: no user break, GD DMA reads in one call, no IP.BIN bootstrap, emulated VMU
    "hook_pc": [],
    "groups": [],
}
GAMES["nesterse_dbg"] = dict(GAMES["nesterse"], title="NESTERSE DBG", flags=0x9C0C)  # + DIAG and CONSOLE

# 240p Test Suite 2.03+ (Artemio Urbina, Dreamcast PVR version) from homebrew/240p/build_240p.sh against KallistiOS
# 680d1862 + NAOMI_HOST: starts in 480p (VGA cable), for the 31 kHz monitor of the Crazy Taxi cabinet. Disc = our
# 1ST_READ.BIN (unscrambled) + 0GDTEX.pvr + mdf/. Crazy Taxi cabinet, NesterDC's map (wheel = left/right, lever =
# up/down, gas = A = select, brake = B = back; START held: gas = X, brake = Y, lever = L/R). Settings in the emulated VMU.
GAMES["240p"] = {
    "title": "240P TEST SUITE",
    "pads": "nes",
    "region": 1,
    "language": 1,
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "240PSUITEDC",
    "flags": 0x9404,      # as nesterse: no user break, GD DMA reads in one call, no IP.BIN bootstrap, emulated VMU
    "hook_pc": [],
    "groups": [],
}
GAMES["240p_dbg"] = dict(GAMES["240p"], title="240P TEST DBG", flags=0x9C0C)  # + DIAG and CONSOLE

# Gens4All 4.3 (TapamN, Mega Drive) from github.com/0skarzer0/gens4all-naomi (build_gens4all.sh: KallistiOS 680d1862
# + NAOMI_HOST, SDL[DH]). Disc = gamelist.bin + ROMs (.bin/.zip, e.g. the Gens4Dreams disc) + our 1ST_READ.BIN
# (unscrambled). Standard cabinet: buttons 1-6 = A B X Y L R (Genesis C = A, B = B/X, A = Y). SRAM in the emulated VMU.
GAMES["gens4all"] = {
    "title": "GENS4ALL",
    "pads": "joy",
    "region": 1,
    "language": 1,
    "layout": "rebuild",
    "rock_ridge": True,
    "volume": "GENS4ALL",
    "flags": 0x9404,      # as nesterse: no user break, GD DMA reads in one call, no IP.BIN bootstrap, emulated VMU
    "hook_pc": [],
    "groups": [],
}
GAMES["gens4all_dbg"] = dict(GAMES["gens4all"], title="GENS4ALL DBG", flags=0x9C0C)  # + DIAG and CONSOLE
# Crazy Taxi cabinet: NesterDC's map (wheel = d-pad left/right, lever = up/down, gas = A = Genesis C, brake = B =
# Genesis B; START held: brake = Y = Genesis A, lever forward = L = back to Gens4All's list)
GAMES["gens4all_ct"] = dict(GAMES["gens4all"], pads="nes")
