/* Dreamcast games on the NAOMI: what the loader and the resident part share.

   The resident part stays in the NAOMI's upper 16 MB (the Dreamcast has only
   16 MB, so the game never touches it) and stands in for the Dreamcast BIOS:
   the syscalls (GD-ROM reads served from the NetDIMM, system info, flash),
   and a maple hook that answers the game's controller requests from the
   NAOMI's JVS inputs. */
#pragma once
#include <stdint.h>

#define RES_BASE        0x8dc00000u   /* resident code and data */
#define RES_STACK       0x8dcffff0u   /* stack for boot() */
#define RES_FLASH       0x8dd00000u   /* the Dreamcast flash ROM image, 128 KB */
#define RES_MAPLE       0xadd40000u   /* maple DMA buffers (uncached) */
#define RES_SCRATCH     0xadd7f000u   /* where neutralised register writes land */
#define RES_LOG         0x8dd80000u   /* debug log ring */
#define RES_VMU         0x8de00000u   /* emulated Visual Memory, 128 KB (lost when the board is reset or reloaded) */

/* After the Visual Memory: what the netbooter needs to keep the game's .vmu file up to date over the NetDIMM
   (wipi/dc2naomi_vmu.py). Word 0 "VMUS", 1 = number of block writes since boot, 2 = 1 if the card came from the
   image's slot; from +0x40, per block (256 words): the value of word 1 at its last write (0 = not written). */
#define RES_VMU_INFO    (RES_VMU + 0x20000u)
#define VMU_INFO_MAGIC  0x53554d56u   /* "VMUS" */

#define RES_MAGIC       0x524c4344u   /* "DCLR" */

/* The archive the build script puts after the loader in the netboot image,
   at the end of the program rounded up to 64 KB. Offsets are from the start
   of the archive.

   The disc's high-density area is served from sector ranges: each range
   holds `count` 2048-byte sectors from `fad` on, at `offset` in the archive.
   Sectors outside every range read as zeros. With the original layout
   (a GDI's data tracks) every file keeps its own LBA. */
#define DIMM_MAGIC0     0x47434459u   /* "YDCG" */
#define DIMM_MAGIC1     0x32474d49u   /* "IMG2" */
#define DIMM_VERSION    2
#define DIMM_RANGES     32            /* data runs (files left out of the image split them) */
#define DIMM_TRACKS     64            /* Windows CE discs (Midway Vol. 2) have 28, KOF Dream Match 1999 41 */
#define DIMM_PATCHES    64

/* pad_map: how the cabinet (wheel, pedals, lever, START) becomes a Dreamcast pad, per game */
#define DIMM_PAD_CT     0             /* Crazy Taxi 2: DIMM_PAD_WHEEL, but two taps of the lever forward within ~1 s =
                                         Y (Crazy Hop); the first tap is drive (B) and arms it, lever back disarms */
#define DIMM_PAD_MENU   1             /* Yu Suzuki GW: START plain (sent on release); START + lever = up/down; lever = B/A;
                                         wheel lock = left/right */
#define DIMM_PAD_POLE   3             /* Namco Museum (Pole Position): as MENU, but gas = A, brake = B (digital) and the
                                         lever (either way) = R trigger (Low/High gear toggle) */
#define DIMM_PAD_JOY    2             /* standard NAOMI cabinet, 2 players (Ikaruga): stick = d-pad, START = START,
                                         buttons 1-6 = A B X Y L R; player 2 on maple port B; the stick also
                                         drives the analog stick to its ends (games that only read it) */
#define DIMM_PAD_YSGW   5             /* Yu Suzuki GW: DIMM_PAD_WHEEL, and START + wheel full right = plane controls (lever =
                                         up/down, gas = A fire, brake = B missile), START + wheel full left = back */
#define DIMM_PAD_PLANE  6             /* After Burner II / Space Harrier on their own (Yu Suzuki GW split, 2026-11-11): the
                                         DIMM_PAD_YSGW plane controls always (wheel = left/right, lever = up/down, gas = A
                                         fire, brake = B missile), START as DIMM_PAD_WHEEL */
#define DIMM_PAD_MK64   8             /* Mario Kart 64 (mk64-dc, 2026-11-13, the user's choice): as MENU (START sent on
                                         release, START + lever = up/down, wheel lock = left/right), gas = A (N64 A),
                                         brake = B (N64 B; was X = N64 C-right until 2026-11-26), lever forward = R trigger (N64 R, hop/drift), lever back =
                                         L trigger (N64 Z, use item); wheel 2.5x faster around the centre.
                                         2026-11-26: START + brake = C (N64 L, homebrew/mk64/mk64-dc-naomi.patch),
                                         gas + START = stick down; both
                                         keep START from being sent */
#define DIMM_PAD_NES    10            /* NesterDC (2026-11-20, the user's scheme): START = START while held (but not when it
                                         is used as a shift), wheel = d-pad left/right at the ends (and the analog stick),
                                         gas = A, brake = B, lever forward/back = d-pad up/down; with START held: gas = X,
                                         brake = Y, lever forward = L trigger, lever back = R trigger. START held on its
                                         own for ~1 s: sent while held, no pulse on release (2026-12-02) */
#define DIMM_PAD_FZX    11            /* F-Zero X (fzerox-naomi, 2026-11-27, the user's scheme; the port turns the Dreamcast pad
                                         into the N64 one: A = A, B = B, X = C-down, Y = C-up, C = C-right, L/R triggers =
                                         Z/R): START sent on release, only if nothing else was used while held; lever back
                                         = A, lever forward = A+B; brake = L trigger, gas = R trigger; wheel = analog stick X
                                         (2.5x around the centre, as MK64). Held START: lever forward/back = stick up/down,
                                         brake = X, gas = both triggers (N64 Z+R), wheel right/left (half its travel) = C/Y */
#define DIMM_PAD_SWR    12            /* Star Wars Episode I Racer (2026-12-10, the user's scheme): wheel = analog stick X
                                         (no d-pad), gas = A (accelerate), brake = X (brakes), lever back = R trigger
                                         (slide), lever forward = L trigger (repair); START sent on release, only if
                                         nothing else was used while held. Held START: wheel at its ends = d-pad
                                         left/right (stick centred), lever = d-pad up/down, gas = B, brake = Y */
#define DIMM_PAD_AB2    7            /* After Burner II on its own: DIMM_PAD_PLANE with its own buttons and throttle (resident.c) */
#define DIMM_PAD_WHEELUD 9            /* DIMM_PAD_WHEEL with the lever's two uses swapped: lever = up/down, START + lever =
                                         B/A (Test Drive 6, gears on the d-pad: the user's choice, 2026-11-19) */
#define DIMM_PAD_WHEEL  4             /* Crazy Taxi cabinet default (games not tuned yet): START sent on release, only
                                         if nothing else was used while held; held START: lever = up/down, brake = X,
                                         gas = Y; otherwise lever = B/A, gas/brake = R/L triggers; wheel = analog
                                         stick X, plus d-pad left/right at the ends of its travel */

/* flags */
#define DIMM_SAMPLER    0x0001u       /* diagnostics: sample the PC every 2^20 instructions */
#define DIMM_NO_HOOK    0x0002u       /* no program-start hook (patches at boot only) */
#define DIMM_NO_UBC     0x0004u       /* no user break: patches on GD-ROM calls and trampolines only */
#define DIMM_DIAG       0x0008u       /* rows of bits on screen from the syscalls and the maple hook,
                                         and back to the loader's VGA timings if the game leaves them */
#define DIMM_MASKERR    0x0010u       /* keep the ASIC error interrupts masked (IML2/4/6ERR = 0) */
#define DIMM_CH2TEST    0x0020u       /* before the game: test DMA channel 2 to the texture paths, rows on screen */
#define DIMM_PCSAMPLE   0x0200u       /* PC sampler on TMU2 through the game dispatcher, rows 16-25 */
#define DIMM_G2IDLE     0x0100u       /* NetDIMM PIO only while no G2 DMA runs */
#define DIMM_READTEST   0x0080u       /* before the game: read the whole image twice by PIO and compare, rows on screen */
#define DIMM_SYNCREAD   0x0400u       /* KallistiOS programs: GD DMA reads finish in one EXEC_SERVER call (KOS
                                         waits for a G1 DMA interrupt we never give when a read is still busy),
                                         and the single-density TOC is the high-density one */
#define DIMM_CONSOLE    0x0800u       /* KallistiOS programs: play dcload (magic 0xdeadbeef at 0x8c004004, syscall at
                                         0x8c004008) so their dbglog/printf is drawn on the screen as text */
#define DIMM_NOIPBOOT   0x1000u       /* start 1ST_READ.BIN at 0x8c010000 directly, without the IP.BIN bootstrap */
#define DIMM_NOPCTRA    0x2000u       /* (test) DO write PCTRA = 0x000a03f0 as the Dreamcast BIOS: kills the NAOMI 2 TA */
#define DIMM_NOBIOSHW   0x4000u       /* skip the "as the Dreamcast BIOS leaves it" writes (AICA SCI*, DMAOR, PCTRA) */
#define DIMM_VMU        0x8000u       /* a Visual Memory (128 KB, in RAM at RES_VMU) in slot 1 of the port A controller */
#define DIMM_AUTOSTART  0x10000u      /* (test) the pad presses START by itself for 30 polls every 300 polls */
#define DIMM_DMAIRQ     0x80000u      /* every REQ_DMA_TRANS ends with a G1 DMA end interrupt (as the real drive's DMA): Sofdec
                                         stream reads (DMA_READ_REQ + REQ_DMA_TRANS) that wait for it, MSR's MSR.BIN */
#define DIMM_WINCE      0x40000u      /* Windows CE: boot_fad is the 2nd sector of 0WINCEOS.BIN; its first (the header) goes to
                                         0x8ce01000, as Flycast's HLE BIOS does (reios.cpp) */
#define DIMM_BLACKBOX   0x20000u      /* (debug) black box at 0x8dda0000: exceptions (through VBR + 0x100), maple and
                                         VMU counters, sampled PCs; read over the NetDIMM after a crash */
#define DIMM_DMA        0x0040u      /* game reads from the NetDIMM by G1 DMA (as the NAOMI library does), not PIO */
#define DIMM_BFONT      0x200000u     /* FONTROM_ADDRESS gives a font with the BIOS's narrow characters (KallistiOS bfont) */
#define DIMM_CDDA       0x100000u     /* CD audio (2026-11-19): the drive's PLAY / PAUSE / RELEASE / STOP commands play the
                                         disc's audio tracks, stored in the archive (cdda_*), on two AICA channels (a ring
                                         per channel in AICA RAM, refilled from the maple hook and the GD-ROM syscalls).
                                         On a Dreamcast the drive itself plays them into the AICA's CD input; the NAOMI has
                                         neither (see "CD-DA" in HANDOFF.md) */

/* Patch kinds. The list is read in order every time a program starts (and
   once at boot). A CHECK opens a group: if the word at addr is not `value`
   the rest of the group (up to the next CHECK) is skipped, so each group only
   touches the program it was written for. A write happens only if the
   current contents equal `expect`, unless the kind has PATCH_ALWAYS. */
#define PATCH_END       0
#define PATCH_CHECK     1
#define PATCH_W16       2
#define PATCH_W32       4
#define PATCH_ALWAYS    0x80
#define PATCH_TRAMP     8             /* W32 on a jump literal: through the resident, which
                                         patches the next program, then on to `expect` */
#define PATCH_R4FIX     16            /* W32 on a call literal: through a stub that turns an r4 of
                                         0x11xxxxxx into 0x13xxxxxx, then on to `expect` */
#define PATCH_HOOK      0xffffffffu   /* value for W32: the resident maple hook */
#define PATCH_G2CHK0    0xfffffffeu   /* value for W32: g2chk0, a G2 FIFO check (SB_FFST bit 0) with a timeout */
#define PATCH_G2CHK4    0xfffffffdu   /* value for W32: g2chk4, the same for bit 4 */
#define PATCH_G2CPU     0xfffffffcu   /* value for W32: g2cpu, a G2 DMA start done by the CPU (Ikaruga) */
#define PATCH_PDPOS     0xfffffff7u   /* value for W32: pd_pos, Power Drift's stream position for its mixer (resident.c) */
#define PATCH_PDMON     0xfffffff8u   /* value for W32: pd_mon (debug): Power Drift's TMU2 handler with measurements */
#define PATCH_CETICK    0xfffffff9u   /* value for W32: ce_tick_isr (head.S), Windows CE's timer tick: serves the NetDIMM (peek) */
#define PATCH_CEMAPLE   0xfffffffau   /* value for W32: ce_maple_isr (head.S), Windows CE's maple interrupt (see ce_maple_poll) */
#define PATCH_HOOKST    0xfffffffbu   /* value for W32: maple_hook_mdstar = maple_hook, and the result written to SB_MDSTAR
                                         (KallistiOS's maple_dma_addr(), which writes SB_MDSTAR itself) */
#define TRAMPS          4

struct dimm_patch {
    uint32_t addr;
    uint32_t kind;
    uint32_t value;
    uint32_t expect;
};

struct dimm_range {
    uint32_t fad;
    uint32_t count;
    uint32_t offset;
};

struct dimm_header {
    uint32_t magic[2];
    uint32_t version;
    uint32_t archive_base;            /* filled in by the loader: NetDIMM address */
    uint32_t flags;
    uint32_t flash_offset;            /* 128 KB flash ROM image */
    uint32_t boot_fad;                /* 1ST_READ.BIN */
    uint32_t boot_size;
    uint32_t ip_fad;                  /* IP.BIN (16 sectors) */
    uint32_t nranges;
    struct dimm_range ranges[DIMM_RANGES];
    /* high-density TOC: tracks first_track.. (entry = ctrl/adr << 24 | fad) */
    uint32_t first_track, ntracks, leadout;
    uint32_t tracks[DIMM_TRACKS];
    uint32_t hook_pc[2];              /* program entry points that re-apply the patches */
    uint32_t pad_map;                 /* cabinet controls: DIMM_PAD_* */
    uint32_t vmu_offset;              /* 128 KB in the archive: the Visual Memory to start with (0 = no slot; a slot
                                         that does not hold a formatted card is ignored). The netbooter fills it
                                         from the game's .vmu file while sending (wipi/dc2naomi_send.py) */
    uint32_t read_chunk;              /* sectors a DMA read copies per GD-ROM EXEC_SERVER call (0 = 32) */
    /* DIMM_CDDA: the disc's CD audio as 2352-byte sectors (16-bit stereo, 44.1 kHz) from FAD cdda_fad on, cdda_count
       of them, at cdda_offset in the archive (sectors not there play as silence). cdda_cfg: AICA channel of the left
       (bits 0-5) and right (8-13) side, 0 = 62 and 63. cdda_ring: AICA RAM offset of the two rings (2 x 32 KB, left
       first), 0 = 0x1f0000 (the top of the 2 MB a Dreamcast program knows about) */
    uint32_t cdda_offset, cdda_fad, cdda_count, cdda_cfg, cdda_ring;
    struct dimm_patch patches[DIMM_PATCHES];
};

/* The table at RES_BASE (see head.S). */
typedef struct {
    uint32_t magic;
    void (*boot)(const struct dimm_header *);
    uint32_t maple_hook;              /* address the game's maple driver calls */
    uint32_t bss_start, bss_end;
} res_table_t;
