/* Dreamcast games on the NAOMI: the resident part, standing in for
   the Dreamcast BIOS once the game runs (see resident.h).

   Built freestanding for the SH-4 without the FPU (the game calls the
   syscalls with its own FPSCR) and without divisions (no libgcc). Runs on
   the caller's stack: the game's, or its vblank interrupt's for the maple
   hook. Behaviour follows the BIOS as Flycast's HLE BIOS (reios) models it. */
#include "resident.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;

#define REG8(a) (*(volatile u8 *)(a))
#define REG16(a) (*(volatile u16 *)(a))
#define REG32(a) (*(volatile u32 *)(a))
#define P2(a) ((void *)(((u32)(a) & 0x1fffffffu) | 0xa0000000u))
#define PHYS(a) ((u32)(a) & 0x1fffffffu)

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */

static void *mset(void *d, int c, u32 n) {
    u8 *p = d;
    while (n--) *p++ = (u8)c;
    return d;
}

static void mcpy(void *d, const void *s, u32 n) {
    u8 *o = d;
    const u8 *i = s;
    while (n--) *o++ = *i++;
}

static inline u32 irq_off(void) {
    u32 sr, n;
    __asm__ volatile("stc sr,%0" : "=r"(sr));
    n = sr | 0xf0;
    __asm__ volatile("ldc %0,sr" : : "r"(n));
    return sr;
}

static inline void irq_restore(u32 sr) {
    __asm__ volatile("ldc %0,sr" : : "r"(sr));
}

/* Write back and invalidate the operand cache lines of [a, a+n): data we
   then write through P2 is what the game sees, whatever it had cached. */
static void cache_purge(u32 a, u32 n) {
    u32 end = a + n;
    a &= ~31u;
    for (; a < end; a += 32) __asm__ volatile("ocbp @%0" : : "r"(a) : "memory");
}

/* Debug log ring (for a later look with a debugger or a dump). */
#define LOG_N 256
static u32 log_pos;
static void dlog(u32 code, u32 a, u32 b, u32 c) {
    u32 *e = (u32 *)P2(RES_LOG + (log_pos & (LOG_N - 1)) * 16);
    e[0] = code;
    e[1] = a;
    e[2] = b;
    e[3] = c;
    log_pos++;
    REG32(P2(RES_LOG - 4)) = log_pos;
}

/* ------------------------------------------------------------------ */
/* On-screen debug: rows of bits drawn into the displayed frame buffer (white
   = 1) while the game starts, so that a photo of a hang says how far it got.
   Row 0 GD-ROM calls, 1 last GD call (r7 << 8 | r4), 2 maple polls,
   3 last sector read (low 16 bits), 4 other syscalls. Stops after the game
   has polled the controls for about 10 s. */
static u32 dbg_val[5];
static u32 dbg_pc[8], dbg_samples;
u32 dbg_countdown = 1;

static void dbg_rowx(u32 sof, u32 line, u32 r, u32 v, u32 bits, u32 x0);
static void dbg_row(u32 sof, u32 line, u32 r, u32 v, u32 bits) { dbg_rowx(sof, line, r, v, bits, 24); }
/* x0 = left edge in pixels (24: the left column; 340: the right one) */
static void dbg_rowx(u32 sof, u32 line, u32 r, u32 v, u32 bits, u32 x0) {
    for (u32 b = 0; b < bits; b++) {
        u32 w = (v >> (bits - 1 - b)) & 1 ? 0xffffffffu : 0x00000000u;
        for (u32 y = 0; y < 10; y++) {
            volatile u32 *p = (volatile u32 *)(0xa5000000u + sof + (32 + r * 14 + y) * line + (x0 + b * 8 + (b >> 2) * 4) * 2);
            for (u32 x = 0; x < 3; x++) p[x] = (y == 0 || y == 9) ? 0x84108410u : w;
        }
    }
}

/* (DIMM_DIAG) a progress mark drawn at once: row 19 = n, row 20 = v. For hangs with nothing else to read. */
static u32 diag_on;
static void stage(u32 n, u32 v) {
    if (!diag_on) return;
    u32 sof = REG32(0xa05f8050) & 0x00fffffc, size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    dbg_row(sof, line, 19, n, 16);
    dbg_row(sof, line, 20, v, 32);
}

/* Every 2^20 instructions (the user break trap, head.S): the PC into a
   ring, and everything on the screen. */
static u32 patches_done, hook_hits;

void dbg_sample(u32 spc) {
    dbg_countdown = 1u << 20;
    dbg_pc[dbg_samples & 7] = spc;
    dbg_samples++;
    REG32(0xa05f8044) |= 1;            /* frame buffer read on */
    REG32(0xa05f80e8) &= ~0x8u;        /* video not blanked */
    u32 sof = REG32(0xa05f8050) & 0x00fffffc;
    u32 size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    dbg_row(sof, line, 0, dbg_samples, 16);
    for (u32 r = 0; r < 5; r++) dbg_row(sof, line, 1 + r, dbg_val[r], 16);
    for (u32 i = 0; i < 8; i++) dbg_row(sof, line, 6 + i, dbg_pc[(dbg_samples - 1 - i) & 7], 32);
    dbg_row(sof, line, 14, (patches_done & 0xff) << 8 | (hook_hits & 0xff), 16); /* patches, program starts */
}

extern u32 ce_ticks;
static void diag_draw(void);
static struct dimm_header H;
static u32 err_seen, err_last, err_first, err_firstval;
static void dbg_draw(void) {
    if (H.flags & DIMM_MASKERR) {
        u32 e = REG32(0xa05f6908);                 /* ISTERR */
        if (e) {
            if (!err_seen) { err_first = dbg_val[0]; err_firstval = e; }
            err_seen++;
            err_last = e;
        }
        REG32(0xa05f6918) = 0;                     /* IML2ERR */
        REG32(0xa05f6928) = 0;                     /* IML4ERR */
        REG32(0xa05f6938) = 0;                     /* IML6ERR */
    }
    diag_draw(); /* (DIMM_DIAG builds; the sampler draws on its own) */
}

/* ------------------------------------------------------------------ */
/* NetDIMM reads (the cartridge port, PIO)                             */

#define CART_OFFSETH 0xa05f7000u
#define CART_OFFSETL 0xa05f7004u
#define CART_DATA    0xa05f7008u


/* len bytes from NetDIMM address src (even) to dst (even), 4 KB at a time
   with interrupts off; 32-bit stores when dst is 4-aligned. */
static void cart_read(void *dst, u32 src, u32 len) {
    u8 *o = dst;
    while (len) {
        u32 n = len > 4096 ? 4096 : len;
        /* The game starts its G2 DMAs (sound banks to the AICA) and goes on reading the disc while
           they run: in Flycast the first read after the ST01 bank comes during a batch of 11 of them,
           which is exactly where the real board freezes. PIO on the G1 bus during a G2 DMA may lock
           the bus there (the NAOMI library reads by G1 DMA instead): wait for the four G2 DMA
           channels (SB_ADST, SB_E1ST, SB_E2ST, SB_DDST) to be idle first. */
        if (H.flags & DIMM_G2IDLE)
            for (u32 t = 0; t < 20000000u && ((REG32(0xa05f7818) | REG32(0xa05f7838) | REG32(0xa05f7858)
                                               | REG32(0xa05f7878)) & 1); t++) {}
        u32 sr = irq_off();
        REG16(CART_OFFSETL) = (u16)src;
        REG16(CART_OFFSETH) = (u16)(0x8000 | ((src >> 16) & 0x1fff));
        u32 i = 0;
        if (((u32)o & 3) == 0) {
            for (; i + 4 <= n; i += 4) {
                u32 lo = REG16(CART_DATA);
                u32 hi = REG16(CART_DATA);
                *(u32 *)(o + i) = lo | hi << 16;
            }
        }
        for (; i + 2 <= n; i += 2) *(u16 *)(o + i) = REG16(CART_DATA);
        if (i < n) o[i] = (u8)REG16(CART_DATA); /* (odd length: the last byte) */
        irq_restore(sr);
        o += n;
        src += n;
        len -= n;
    }
}

/* The same read the way the NAOMI library does it (Ikaruga NAOMI, 0x8c071624): the G1 bus
   DMA. 32-byte aligned source, destination and length. 0 = done, -1 = timed out (the caller
   falls back to PIO). */
#define G1_GDSTAR  0xa05f7404u
#define G1_GDLEN   0xa05f7408u
#define G1_GDDIR   0xa05f740cu
#define G1_GDEN    0xa05f7414u
#define G1_GDST    0xa05f7418u
#define G1_GDAPRO  0xa05f74b8u
#define CART_DMAH  0xa05f700cu
#define CART_DMAL  0xa05f7010u
#define CART_DMAN  0xa05f7014u
static int cart_dma(u32 dst_phys, u32 src, u32 len) {
    u32 sr = irq_off();
    int ok = 0;
    REG32(G1_GDAPRO) = 0x8843007fu;           /* the DMA range the NAOMI library sets */
    for (u32 t = 0; REG32(G1_GDST) && t < 2000000u; t++) {}
    if (!REG32(G1_GDST)) {
        REG32(CART_OFFSETL) = 0;
        REG32(CART_OFFSETH) = 0;
        REG32(CART_DMAN) = len >> 5;
        REG32(CART_DMAL) = src & 0xffffu;
        REG32(CART_DMAH) = (src >> 16) | 0xa000u;
        REG32(G1_GDSTAR) = dst_phys;
        REG32(G1_GDLEN) = len;
        REG32(G1_GDDIR) = 1;
        REG32(G1_GDEN) = 1;
        REG32(G1_GDST) = 1;
        u32 t = 0;
        while (REG32(G1_GDST) && t < 4000000u) t++;
        ok = REG32(G1_GDST) == 0;
        REG32(CART_DMAH) = 0xc000u;
    }
    irq_restore(sr);
    return ok ? 0 : -1;
}

/* The NetDIMM address of sector fad, or 0 if no range holds it. */
static u32 sector_addr(u32 fad) {
    for (u32 i = 0; i < H.nranges && i < DIMM_RANGES; i++) {
        const struct dimm_range *r = &H.ranges[i];
        if (fad >= r->fad && fad - r->fad < r->count)
            return H.archive_base + r->offset + (fad - r->fad) * 2048;
    }
    return 0;
}

/* count 2048-byte sectors from fad on to addr. dma: through P2, as the
   GD-ROM's DMA would write memory. */
static void read_sectors(u32 addr, u32 fad, u32 count, int dma) {
    while (count) {
        u8 *dst = dma ? P2(addr) : (u8 *)addr;
        u32 src = sector_addr(fad);
        if (dma) cache_purge((addr & 0x1fffffffu) | 0x80000000u, 2048);
        dbg_val[3] = fad;
        if (src) {
            if (!((H.flags & DIMM_DMA) && dma && !(PHYS(addr) & 31) && !(src & 31)
                  && cart_dma(PHYS(addr), src, 2048) == 0))
                cart_read(dst, src, 2048);
        } else
            mset(dst, 0, 2048);
        addr += 2048;
        fad++;
        count--;
    }
}

/* ------------------------------------------------------------------ */
/* GD-ROM syscalls (0x8c0000bc, and the entry at 0x8c0010f0)           */

enum {
    GDC_ERR = -1, GDC_OK, GDC_BUSY, GDC_COMPLETE, GDC_CONTINUE
};

enum {
    GDCC_PIOREAD = 0x10, GDCC_DMAREAD, GDCC_GETTOC, GDCC_GETTOC2, GDCC_PLAY, GDCC_PLAY2,
    GDCC_PAUSE, GDCC_RELEASE, GDCC_INIT, GDCC_READABORT, GDCC_OPEN, GDCC_SEEK,
    GDCC_DMA_READ_REQ, GDCC_GETQINFO, GDCC_REQ_MODE, GDCC_SET_MODE, GDCC_SCAN, GDCC_STOP,
    GDCC_GETSCD, GDCC_REQ_SES, GDCC_REQ_STAT, GDCC_PIOREADREQ, GDCC_MULTI_DMAREAD,
    GDCC_MULTI_PIOREAD, GDCC_GET_VERSION,
    GDCC_REQ_DMA_TRANS = 0x106, GDCC_REQ_PIO_TRANS = 0x10c
};

#define READ_CHUNK 32 /* sectors a DMA read copies each EXEC_SERVER call */
/* Per game (dimm_header.read_chunk, profile "read_chunk"): each call copies from the NetDIMM with the interrupts
   off, and the game's frame waits for it. SF3 Double Impact reads 64 KB about once a second while playing (music,
   stages): a short stop every second on the board; with 4 sectors (8 KB) it plays smoothly (user, 2026-11-12).
   In RAM, to try other values live over the NetDIMM; gd_reads[]: [0] DMA read calls, [1] sectors, [2] most
   sectors in one call, for measurements. */
u32 read_chunk = READ_CHUNK, gd_reads[3];

static struct {
    u32 last_id, next_id;
    s32 status;
    u32 command;
    u32 params[4];
    u32 result[4];
    u32 cur_sector;
    u32 read_fad, read_addr, read_count, read_total; /* DMA read in progress */
    u32 multi_sector, multi_offset, multi_count, multi_total;
    u32 callback, callback_arg;
    int dma_ended;
    int pio_ended;      /* a REQ_PIO_TRANS finished: call the PIO callback once out of the syscall */
    int dma_kick;       /* a REQ_DMA_TRANS finished under Windows CE: raise a G1 DMA end interrupt out of the syscall */
    int dma_cb;         /* DMAIRQ: G1_DMA_END's callback, to call once out of the syscall */
    u32 mode[4];
} gd;

static void gd_reset_state(void) {
    mset(&gd, 0, sizeof gd);
    gd.last_id = 0xffffffffu;
    gd.next_id = 2;
    gd.mode[0] = 0;      /* speed */
    gd.mode[1] = 0xb4;   /* standby */
    gd.mode[2] = 0x19;   /* read flags */
    gd.mode[3] = 0x08;   /* read retry */
}

static int gd_va;   /* inside a GD-ROM syscall */

static int in_ram(u32 a) {
    u32 p = a & 0x1fffffffu;
    if (p >= 0x0c000000u && p < 0x0e000000u) return 1;
    /* Windows CE (Sega Rally 2, 2026-11-10) runs with the MMU on and passes virtual addresses (P0/P3) to the
       GD-ROM syscalls: with MMUCR.AT set, a P0/P3 address is the caller's own mapped memory (not below 64 KB:
       REQ_CMD INIT comes with r5 = 0, and reading address 0 killed the CE driver thread). Only for the
       GD-ROM syscalls: answering the flash INFO call at a virtual address makes CE read the flash settings and
       then it never calls the GD-ROM (Flycast). */
    return gd_va && (REG32(0xff000010) & 1) && ((a >= 0x00010000u && a < 0x80000000u) || (a >= 0xc0000000u && a < 0xe0000000u));
}

static void put32(u32 addr, u32 v) {
    if (in_ram(addr)) *(volatile u32 *)addr = v;
}

static void gd_toc(u32 area, u32 dest) {
    u32 toc[102];
    for (int i = 0; i < 102; i++) toc[i] = 0xffffffffu;
    if (area == 0 && !(H.flags & DIMM_SYNCREAD)) {
        /* single density: track 1 (data) and 2 (audio). (KallistiOS programs read this area's
           TOC to find the ISO9660 session: they get the high-density one, where the data is.) */
        toc[0] = 0x41000000u | 150;
        toc[1] = 0x01000000u | 600;
        toc[99] = 0x41010000u;
        toc[100] = 0x01020000u;
        toc[101] = 0x01000000u | (600 + 44550);
    } else {
        u32 first = H.first_track, n = H.ntracks;
        if (n > DIMM_TRACKS) n = DIMM_TRACKS;
        for (u32 i = 0; i < n && first + i <= 99; i++) toc[first + i - 1] = H.tracks[i];
        toc[99] = (H.tracks[0] & 0xff000000u) | first << 16;
        toc[100] = (H.tracks[n - 1] & 0xff000000u) | (first + n - 1) << 16;
        toc[101] = (H.tracks[n - 1] & 0xff000000u) | H.leadout;
    }
    for (int i = 0; i < 102; i++) put32(dest + i * 4, toc[i]);
}

/* Copy from the multi-read position to dest, size bytes (MULTI_*READ). */
static void multi_xfer(u32 dest, u32 size, int dma) {
    static u8 sector[2048] __attribute__((aligned(32)));
    if (size > gd.multi_count) size = gd.multi_count;
    while (size) {
        read_sectors((u32)sector, gd.multi_sector, 1, 0);
        u32 left = 2048 - gd.multi_offset;
        u32 n = size < left ? size : left;
        u8 *d = dma ? P2(dest) : (u8 *)dest;
        if (dma) cache_purge((dest & 0x1fffffffu) | 0x80000000u, n);
        mcpy(d, sector + gd.multi_offset, n);
        dest += n;
        size -= n;
        gd.multi_count -= n;
        gd.multi_offset += n;
        if (gd.multi_offset >= 2048) {
            gd.multi_offset = 0;
            gd.multi_sector++;
        }
    }
}

/* ------------------------------------------------------------------ */
/* CD audio (DIMM_CDDA, 2026-11-19)                                    */
/* On a Dreamcast, PLAY makes the GD-ROM drive read the audio sectors itself and feed them, as digital audio, to the
   AICA's CD input (mixed in with EFSDL/EFPAN of outputs 16 and 17, which KallistiOS's spu_cdda_volume/pan and Katana
   set). The NAOMI has no drive and nothing on that input. Here the drive's commands are answered as the drive would
   (Flycast's HLE BIOS, gdrom_hle.cpp, is the model: PLAY = tracks first..last inclusive, PLAY2 = FADs, repeat 0 = once,
   15 = for ever) and the sectors, stored in the archive, are played on two AICA channels of our own: a looping ring of
   CDDA_RING 16-bit samples per channel in AICA RAM, kept ahead of the play position (read through MSLC/CA, the way
   KallistiOS's streams read it) from the maple hook (every frame) and from every GD-ROM syscall. The volume and pan
   of each channel follow the game's EFSDL/EFPAN for the CD input, so the game's CD volume works as on a Dreamcast.
   No divisions here (no libgcc): positions are kept as (sector, sample in sector). */
#define AICA_CHR(ch, r)  (0xa0700000u + ((ch) << 7) + (r))
#define AICA_RAMW(a)     (0xa0800000u + (a))
#define CDDA_RING        16384u              /* samples per channel (32 KB); the play position (CA) is 16 bits */
#define CDDA_SPS         588u                /* stereo samples in a 2352-byte sector */
#define CDDA_GUARD       512u                /* samples kept between the write position and the play position */
#define CDDA_BUDGET      (3 * CDDA_SPS)      /* most samples written per call (a frame plays ~735) */

static struct {
    int state;              /* 0 stopped, 1 playing, 2 paused, 3 finished */
    u32 start, end;         /* FADs [start, end) */
    u32 repeat;             /* times left to start again (15 = for ever) */
    u32 fad, sub;           /* the next sample to write: sector, sample in it */
    int armed;              /* channels keyed on */
    int ending;             /* the end was reached: the rest of the ring is silence */
    u32 end_at;             /* value of `written` where the sound ended */
    u32 written, played;    /* samples written to / played from the rings (they wrap) */
    u32 last_ca;
    u32 chl, chr, ring;
    u32 buf_fad;            /* sector in buf (0xffffffff = none) */
    u32 stats[6];           /* plays, pumps, sectors read, rings re-armed, underruns, finished */
} cd = { .buf_fad = 0xffffffffu };
static u32 cdda_buf[2352 / 4];
static volatile int cdda_busy;

static void g2_idle(void) {
    for (u32 t = 0; t < 100000u && (REG32(0xa05f688c) & 0x11); t++) {}
}

/* n / d and n % d by shifts (no libgcc). */
static u32 udivmod(u32 n, u32 d, u32 *rem) {
    u32 q = 0, r = 0;
    for (int i = 31; i >= 0; i--) {
        r = r << 1 | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1u << i; }
    }
    if (rem) *rem = r;
    return q;
}

static u32 cdda_track_fad(u32 track, int end) {
    u32 first = H.first_track, n = H.ntracks > DIMM_TRACKS ? DIMM_TRACKS : H.ntracks;
    if (track < first) track = first;
    if (track >= first + n) track = first + n - 1;
    u32 i = track - first;
    if (!end) return H.tracks[i] & 0xffffff;
    return i + 1 < n ? H.tracks[i + 1] & 0xffffff : H.leadout;
}

static u32 cdda_track_of(u32 fad) {
    u32 first = H.first_track, n = H.ntracks > DIMM_TRACKS ? DIMM_TRACKS : H.ntracks, t = first;
    for (u32 i = 0; i < n; i++)
        if ((H.tracks[i] & 0xffffff) <= fad) t = first + i;
    return t;
}

/* The game's CD input level and pan (outputs 16/17 of the AICA's direct mixer), for our two channels. */
static u32 cdda_mix(int right) {
    u32 v = REG32(0xa0702040u + (right ? 4 : 0));
    return (v & 0x0f00u) | (v & 0x1fu);          /* EFSDL (11-8) -> DISDL, EFPAN (4-0) -> DIPAN */
}

static void cdda_keyoff(void) {
    g2_idle();
    REG32(AICA_CHR(cd.chl, 0)) = REG32(AICA_CHR(cd.chl, 0)) & 0x3fffu;
    REG32(AICA_CHR(cd.chr, 0)) = (REG32(AICA_CHR(cd.chr, 0)) & 0x3fffu) | 0x8000u;   /* KYONEX: both off */
    cd.armed = 0;
}

static void cdda_channel(u32 ch, u32 sa, u32 mix) {
    g2_idle();
    REG32(AICA_CHR(ch, 0x00)) = 1u << 9 | ((sa >> 16) & 0x7f);  /* key off, loop, 16-bit PCM, SA high */
    REG32(AICA_CHR(ch, 0x04)) = sa & 0xffff;
    REG32(AICA_CHR(ch, 0x08)) = 0;                              /* LSA */
    REG32(AICA_CHR(ch, 0x0c)) = CDDA_RING;                      /* LEA */
    REG32(AICA_CHR(ch, 0x10)) = 0x1f;                           /* AR fastest, no decay */
    REG32(AICA_CHR(ch, 0x14)) = 0x1f;                           /* RR fastest, DL 0 */
    REG32(AICA_CHR(ch, 0x18)) = 0;                              /* OCT 0, FNS 0: 44100 Hz */
    g2_idle();
    REG32(AICA_CHR(ch, 0x1c)) = 0;                              /* no LFO */
    REG32(AICA_CHR(ch, 0x20)) = 0;                              /* nothing to the DSP */
    REG32(AICA_CHR(ch, 0x24)) = mix;                            /* DISDL, DIPAN */
    REG32(AICA_CHR(ch, 0x28)) = 0x24;                           /* TL 0, filter off (LPOFF), Q 4 */
    g2_idle();
}

/* The play position of the left channel, 0..CDDA_RING-1. MSLC is the program's too (KallistiOS reads its stream
   positions the same way): put back what it had, so that a read of the program's we interrupted is not upset. */
static u32 cdda_ca(void) {
    g2_idle();
    u32 r = REG32(0xa070280c);
    REG32(0xa070280c) = (r & 0xffff00ffu) | cd.chl << 8;
    g2_idle();
    u32 ca = REG32(0xa0702814) & 0xffff;
    REG32(0xa070280c) = r;
    return ca;
}

/* The next two stereo samples: left pair in *l, right pair in *r (low half = first). */
static void cdda_next2(u32 *l, u32 *r) {
    if (!cd.ending && cd.fad >= cd.end) {
        if (cd.repeat) {
            if (cd.repeat != 15) cd.repeat--;
            cd.fad = cd.start;
            cd.sub = 0;
        } else {
            cd.ending = 1;
            cd.end_at = cd.written;
        }
    }
    if (cd.ending) { *l = *r = 0; return; }
    if (cd.buf_fad != cd.fad) {
        u32 i = cd.fad - H.cdda_fad;
        if (cd.fad >= H.cdda_fad && i < H.cdda_count) {
            cart_read(cdda_buf, H.archive_base + H.cdda_offset + i * 2352, 2352);
            cd.stats[2]++;
        } else
            mset(cdda_buf, 0, sizeof cdda_buf);
        cd.buf_fad = cd.fad;
    }
    u32 a = cdda_buf[cd.sub], b = cdda_buf[cd.sub + 1];   /* L0 R0, L1 R1 */
    *l = (a & 0xffff) | b << 16;
    *r = a >> 16 | (b & 0xffff0000u);
    cd.sub += 2;
    if (cd.sub >= CDDA_SPS) { cd.sub = 0; cd.fad++; }
}

static void cdda_write(u32 n) {
    u32 rl = cd.ring, rr = cd.ring + CDDA_RING * 2, k = 0;
    for (; n >= 2; n -= 2) {
        u32 l, r, o = (cd.written & (CDDA_RING - 1)) * 2;
        cdda_next2(&l, &r);
        if ((k++ & 3) == 0) g2_idle();
        REG32(AICA_RAMW(rl + o)) = l;
        REG32(AICA_RAMW(rr + o)) = r;
        cd.written += 2;
    }
}

static void cdda_pump(void) {
    if (!(H.flags & DIMM_CDDA) || cd.state != 1) return;
    u32 sr = irq_off();
    if (cdda_busy) { irq_restore(sr); return; }
    cdda_busy = 1;
    irq_restore(sr);
    cd.stats[1]++;
    if (cd.armed && !(REG32(AICA_CHR(cd.chl, 0)) & 0x4000u)) {    /* keyed off by the program (all channels reset) */
        cd.armed = 0;
        cd.stats[3]++;
    }
    if (!cd.armed) {
        /* silence in both rings, the first sectors, then both channels on together (KYONEX) */
        g2_idle();
        for (u32 o = 0; o < CDDA_RING * 4; o += 4) {
            if ((o & 15) == 0) g2_idle();
            REG32(AICA_RAMW(cd.ring + o)) = 0;
        }
        cd.written = cd.played = cd.last_ca = 0;
        cdda_write(CDDA_BUDGET);
        cdda_channel(cd.chl, cd.ring, cdda_mix(0));
        cdda_channel(cd.chr, cd.ring + CDDA_RING * 2, cdda_mix(1));
        REG32(AICA_CHR(cd.chr, 0)) = REG32(AICA_CHR(cd.chr, 0)) | 0x4000u;
        REG32(AICA_CHR(cd.chl, 0)) = REG32(AICA_CHR(cd.chl, 0)) | 0xc000u;
        cd.armed = 1;
    } else {
        u32 ca = cdda_ca();
        cd.played += ca >= cd.last_ca ? ca - cd.last_ca : ca + CDDA_RING - cd.last_ca;
        cd.last_ca = ca;
        if ((s32)(cd.played - cd.written) > 0) {      /* fell a whole ring behind: go on from where it plays */
            cd.written = cd.played & ~1u;
            cd.stats[4]++;
        }
        u32 ahead = cd.written - cd.played, room = CDDA_RING - CDDA_GUARD;
        if (ahead < room) {
            u32 n = room - ahead;
            cdda_write(n > CDDA_BUDGET ? CDDA_BUDGET : n);
        }
        g2_idle();
        REG32(AICA_CHR(cd.chl, 0x24)) = cdda_mix(0);
        REG32(AICA_CHR(cd.chr, 0x24)) = cdda_mix(1);
        if (cd.ending && (s32)(cd.played - cd.end_at) >= 0) {
            cdda_keyoff();
            cd.state = 3;
            cd.stats[5]++;
        }
    }
    cdda_busy = 0;
}

static void cdda_start(u32 start, u32 end, u32 repeat) {
    if (!(H.flags & DIMM_CDDA)) return;
    if (cd.armed) cdda_keyoff();
    cd.chl = H.cdda_cfg ? H.cdda_cfg & 0x3f : 62;
    cd.chr = H.cdda_cfg ? (H.cdda_cfg >> 8) & 0x3f : 63;
    cd.ring = H.cdda_ring ? H.cdda_ring : 0x1f0000u;
    cd.start = start;
    cd.end = end > start ? end : start + 1;
    cd.repeat = repeat > 15 ? 15 : repeat;
    cd.fad = start;
    cd.sub = 0;
    cd.ending = 0;
    cd.state = 1;
    cd.stats[0]++;
    dlog(0x43444441u, start, end, repeat);  /* "CDDA" */
    cdda_pump();
}

static void cdda_stop(int pause) {
    if (cd.armed) cdda_keyoff();
    if (cd.state == 1 || cd.state == 2) cd.state = pause ? 2 : 0;
    else if (!pause) cd.state = 0;
}

/* Subcode Q (GETSCD), as Flycast's HLE BIOS: [1] audio status, [3] length, then Q: control/adr, track, index,
   relative and absolute MSF of the position. */
static void cdda_bcd_msf(u8 *d, u32 frames) {
    u32 f, s, m = udivmod(frames, 75 * 60, &f);
    s = udivmod(f, 75, &f);
    d[0] = (u8)m; d[1] = (u8)s; d[2] = (u8)f;
}

static void cdda_subcode(u32 format, u32 size, u32 dest) {
    u8 q[100];
    mset(q, 0, sizeof q);
    q[1] = cd.state == 1 ? 0x11 : cd.state == 2 ? 0x12 : cd.state == 3 ? 0x13 : 0x15;
    q[3] = format == 0 ? 100 : 0x0e;
    u32 pos = cd.state ? cd.fad : gd.cur_sector, t = cdda_track_of(pos);
    u8 *e = format == 0 ? q + 4 : q + 4;
    e[0] = cd.state ? 0x01 : 0x41;
    e[1] = (u8)t;
    e[2] = 1;
    u32 ts = cdda_track_fad(t, 0);
    cdda_bcd_msf(e + 3, pos > ts ? pos - ts : 0);
    cdda_bcd_msf(e + 7, pos);
    if (!in_ram(dest)) return;
    if (size > 100) size = 100;
    for (u32 i = 0; i < size; i++) ((volatile u8 *)dest)[i] = q[i];
}

static void gd_command(void) {
    u32 *p = gd.params;
    switch (gd.command) {
    case GDCC_GETTOC2:
        gd_toc(p[0], p[1]);
        break;
    case GDCC_INIT:
        gd.callback = 0;
        gd.multi_count = 0;
        if (H.flags & DIMM_CDDA) cdda_stop(0);   /* (a real drive stops its audio too) */
        break;
    case GDCC_PIOREAD:
        read_sectors(p[2], p[0] & 0xffffff, p[1], 0);
        gd.cur_sector = (p[0] & 0xffffff) + p[1] - 1;
        gd.result[2] = p[1] * 2048;
        gd.result[3] = 0;
        break;
    case GDCC_DMAREAD:
        if (gd.read_total == 0) { /* first call: set up */
            gd.read_fad = p[0] & 0xffffff;
            gd.read_count = p[1];
            gd.read_total = p[1];
            gd.read_addr = p[2];
            gd.result[2] = gd.result[3] = 0;
        }
        {
            u32 ch = read_chunk ? read_chunk : 1;
            u32 n = (H.flags & DIMM_SYNCREAD) || gd.read_count < ch ? gd.read_count : ch;
            read_sectors(gd.read_addr, gd.read_fad, n, 1);
            gd_reads[0]++; gd_reads[1] += n; if (n > gd_reads[2]) gd_reads[2] = n;
            gd.read_fad += n;
            gd.read_addr += n * 2048;
            gd.read_count -= n;
            gd.cur_sector = gd.read_fad - 1;
            gd.result[2] = (gd.read_total - gd.read_count) * 2048;
        }
        if (gd.read_count) return; /* still busy; more on the next call */
        gd.read_total = 0;
        break;
    case GDCC_DMA_READ_REQ:
    case GDCC_MULTI_DMAREAD:
    case GDCC_MULTI_PIOREAD:
        gd.status = GDC_CONTINUE;
        gd.multi_sector = p[0] & 0xffffff;
        gd.multi_count = p[1] * 2048;
        gd.multi_total = gd.multi_count;
        gd.multi_offset = 0;
        gd.result[2] = gd.command == GDCC_DMA_READ_REQ ? 2048 : 0;
        gd.result[3] = gd.command == GDCC_DMA_READ_REQ && p[1] ? 1 : 0;
        break;
    case GDCC_REQ_MODE:
        for (int i = 0; i < 4; i++) put32(p[0] + i * 4, gd.mode[i]);
        gd.result[2] = 0xa;
        break;
    case GDCC_SET_MODE:
        for (int i = 0; i < 4; i++) gd.mode[i] = p[i];
        gd.result[2] = 0xa;
        break;
    case GDCC_GET_VERSION: {
        static const char ver[] = "GDC Version 1.10 1999-03-31 ";
        u8 *d = (u8 *)p[0];
        if (in_ram(p[0])) {
            for (int i = 0; ver[i]; i++) d[i] = (u8)ver[i];
            d[sizeof ver - 2] = 0x02;
        }
        break;
    }
    case GDCC_REQ_STAT:
        if ((H.flags & DIMM_CDDA) && (cd.state == 1 || cd.state == 2)) {
            put32(p[0], cd.state == 1 ? 3 : 1);  /* playing / paused */
            put32(p[1], cdda_track_of(cd.fad));
            put32(p[2], 0x01000000u | cd.fad);   /* fad, adr/control of an audio track */
        } else {
        put32(p[0], 1);                          /* paused */
        put32(p[1], 3);                          /* track */
        put32(p[2], 0x41000000u | gd.cur_sector); /* fad, adr/control */
        }
        put32(p[3], 1);                          /* index */
        gd.result[2] = 0xa;
        break;
    case GDCC_REQ_PIO_TRANS:
        multi_xfer(gd.params[0], gd.params[1], 0);
        gd.result[2] = gd.multi_total - gd.multi_count;
        gd.result[3] = 0;
        gd.pio_ended = 1;
        break;
    case GDCC_PLAY:                               /* tracks p[0]..p[1], p[2] repeats */
        if (!(H.flags & DIMM_CDDA)) goto other;
        cdda_start(cdda_track_fad(p[0], 0), cdda_track_fad(p[1], 1), p[2]);
        break;
    case GDCC_PLAY2:                              /* FADs p[0]..p[1] */
        if (!(H.flags & DIMM_CDDA)) goto other;
        cdda_start(p[0] & 0xffffff, p[1] & 0xffffff, p[2]);
        break;
    case GDCC_PAUSE:
        if (!(H.flags & DIMM_CDDA)) goto other;
        cdda_stop(1);
        break;
    case GDCC_RELEASE:                            /* go on from where it was paused */
        if (!(H.flags & DIMM_CDDA)) goto other;
        if (cd.state == 2) { cd.state = 1; cdda_pump(); }
        break;
    case GDCC_STOP:
    case GDCC_SEEK:
        if (!(H.flags & DIMM_CDDA)) goto other;
        cdda_stop(gd.command == GDCC_SEEK);
        break;
    case GDCC_GETSCD:
        if (!(H.flags & DIMM_CDDA)) goto other;
        cdda_subcode(p[0], p[1], p[2]);
        gd.result[2] = 0;
        break;
    default:
    other:
        /* PLAY, PAUSE, SEEK, STOP, GETSCD, REQ_SES...: nothing to do (without DIMM_CDDA) */
        dlog(0x47430000u | gd.command, p[0], p[1], p[2]);
        break;
    }
    if (gd.status == GDC_BUSY) gd.status = GDC_COMPLETE;
    if (gd.status != GDC_CONTINUE) gd.command = 0;
}

typedef s32 (*callback_t)(u32);

static s32 gd_syscall_body(u32 r4, u32 r5, u32 r6, u32 r7);
static inline u32 r15_now(void) { u32 v; __asm__ volatile("mov r15,%0" : "=r"(v)); return v; }

/* The game calls in from its main loop and from interrupts: a call that
   comes in while another is copying sectors gets "busy" (as the BIOS's
   semaphore does) instead of running into it. */
/* ------------------------------------------------------------------ */
/* NetDIMM host commands (peek/poke over the network, 2026-11-09)      */
/* The NetDIMM asks the NAOMI to read or write its memory (netboot tools: peek/poke on TCP 10703) through
   the DIMM communication registers and the external interrupt bit 3 (ISTEXT 0x8, "always pending" in our
   board tests: nobody answered). The NAOMI BIOS answers them; with a Dreamcast game running nobody did, and
   every peek timed out with garbage. Protocol as libnaomi's dimmcomms.c (DragonMinded): command word
   0x8000 = pending, bits 14-9 = id (3 base address, 4/5/6 peek 8/16/32, 8/9/10 poke 8/16/32), bits 8-0 +
   OFFSETL = address - base; answer in PARAMETERL/H, id | 1 = done. Polled (no interrupt of our own) from
   the maple hook, every GD-ROM syscall and the TMU2 tick when it runs. */
#define DIMM_COMMAND 0xa05f703cu
#define DIMM_OFFSETL 0xa05f7040u
#define DIMM_PARAML  0xa05f7044u
#define DIMM_PARAMH  0xa05f7048u
#define DIMM_STATUS  0xa05f704cu
#define ISTEXT       0xa05f6904u
#define DIMM_WINDOW  0x01fffffcu           /* offset: the last word of RAM (inside the resident's own area) */
static u32 dimm_base, dimm_cmds, dimm_last, dimm_raw, dimm_bases;
static volatile int dimm_busy;

/* The address to use for a peek/poke, or 0: only memory that cannot raise an exception. */
static u32 dimm_addr(u32 a) {
    u32 phys = a & 0x1fffffffu;
    if (a >= 0xff000000u) return a;                                      /* SH4 registers */
    if (phys >= 0x0c000000u && phys < 0x0e000000u)                       /* RAM: as the program sees it */
        return ((a >> 29) == 5 ? 0xa0000000u : 0x80000000u) | phys;
    if ((phys >= 0x005f6800u && phys < 0x005fa000u) ||                   /* Holly */
        (phys >= 0x00700000u && phys < 0x00711000u) ||                   /* AICA registers, RTC */
        (phys >= 0x00800000u && phys < 0x00a00000u) ||                   /* AICA RAM */
        (phys >= 0x04000000u && phys < 0x05800000u))                     /* VRAM */
        return 0xa0000000u | phys;
    return 0;
}

static void dimm_service(void) {
    if (dimm_busy) return;
    if (!(REG32(ISTEXT) & 8)) return;
    u32 cmd = REG16(DIMM_COMMAND);
    if (cmd == 0xffff || !(cmd & 0x8000)) return;
    dimm_busy = 1;
    u32 id = (cmd >> 9) & 0x3f, ret = 1, pl = 0, ph = 0;
    /* Seen on the board (firmware 3.17, DragonMinded's netdimm.py): only the low 25 bits of the address arrive
       (peek 0x8dc00000 -> command 0x8dc0, OFFSETL 0) and command 3 is never sent. So an address is an offset
       into the 32 MB of RAM, unless a window was set: a 32-bit poke at offset DIMM_WINDOW sets the base for
       what follows (0xa0000000 for Holly/AICA/VRAM, 0xff000000 for SH4 registers; 0 = RAM again). */
    u32 off = ((cmd & 0x1ff) << 16) | REG16(DIMM_OFFSETL);
    u32 a = off + (dimm_base ? dimm_base : 0x0c000000u);
    u32 val = (u32)REG16(DIMM_PARAMH) << 16 | REG16(DIMM_PARAML);
    u32 t = dimm_addr(a);
    if (off == DIMM_WINDOW && id == 10) { dimm_base = val; dimm_bases++; id = 0; }
    if (off == DIMM_WINDOW && id == 6) { pl = dimm_base & 0xffff; ph = dimm_base >> 16; id = 0; }
    switch (id) {
    case 0: case 1: break;
    case 3: dimm_base = val; dimm_bases++; break;
    case 4: pl = t ? REG8(t) : 0xad; break;
    case 5: if (a & 1) ret = 0; else pl = t ? REG16(t) : 0xbadd; break;
    case 6:
        if (a & 3) { ret = 0; break; }
        { u32 v = t ? REG32(t) : 0xbadadd00u; pl = v & 0xffff; ph = v >> 16; }
        break;
    case 8: if (t) REG8(t) = (u8)val; break;
    case 9: if (a & 1) ret = 0; else if (t) REG16(t) = (u16)val; break;
    case 10: if (a & 3) ret = 0; else if (t) REG32(t) = val; break;
    default: ret = 0xff; break;
    }
    dimm_cmds++;
    dimm_last = a;
    dimm_raw = cmd << 16 | (off & 0xffff);
    REG16(DIMM_COMMAND) = (u16)((cmd & 0x7e00) | ret);
    REG16(DIMM_OFFSETL) = 0;
    REG16(DIMM_PARAML) = (u16)pl;
    REG16(DIMM_PARAMH) = (u16)ph;
    REG16(DIMM_STATUS) = (u16)(REG16(DIMM_STATUS) | 0x100);              /* acknowledge its interrupt */
    for (u32 i = 0; i < 200000 && (REG32(ISTEXT) & 8); i++) {}
    REG16(DIMM_STATUS) = (u16)(REG16(DIMM_STATUS) & 0xfffe);             /* interrupt to the DIMM: answer ready */
    dimm_busy = 0;
}

static volatile int gd_inside;
static int pio_cb_running;

static void patch_poll(void);

/* who called the last GD-ROM syscall: its return address and stack pointer (for peeks, tools/board/pk.py) */
u32 gd_caller[2];

static s32 gd_syscall(u32 r4, u32 r5, u32 r6, u32 r7) {
    s32 r0;
    gd_caller[0] = (u32)__builtin_return_address(0);
    { u32 sp; __asm__ volatile("mov r15,%0" : "=r"(sp)); gd_caller[1] = sp; }
    stage(1, r7 << 8 | (r4 & 0xff));
    dimm_service();
    stage(2, r5);
    dbg_val[0]++;
    dbg_val[1] = r7 << 8 | (r4 & 0xff);
    dbg_draw();
    stage(3, dbg_val[0]);
    if (gd_inside) {
        dlog(0x4e455354u, r7, r4, 0);
        if (r6 == 0 && r7 == 5 && (H.flags & DIMM_DMAIRQ)) { /* G1_DMA_END from the DMA end interrupt */
            REG32(0xa05f6900) = 1u << 14;                       /* ISTNRM: the GD DMA end, as the BIOS clears it */
            gd.callback = r4;
            gd.callback_arg = r5;
            if (gd.dma_ended) { gd.dma_ended = 0; gd.dma_cb = 1; }   /* called when the outer call ends */
            return 0;
        }
        if (r6 == 0 && r7 == 1) { /* GET_CMD_STAT */
            for (int i = 0; i < 4; i++) put32(r5 + i * 4, gd.result[i]);
            return GDC_BUSY;
        }
        return 0;
    }
    gd_inside = 1;
    gd_va = 1;
    cdda_pump();
#ifdef GDTRACE
    if (dbg_val[0] < 200) dlog(dbg_val[0], r7 << 8 | (r4 & 0xff), r5, r15_now());
#endif
    patch_poll();
    stage(4, r6);
    r0 = gd_syscall_body(r4, r5, r6, r7);
    stage(5, r0);
    gd_va = 0;
    gd_inside = 0;
    /* The BIOS calls the PIO callback (SET_PIO_CALLBACK) when a REQ_PIO_TRANS transfer ends. Windows CE's CD
       driver (WSEGACD.DLL) asks for the next piece from that callback. Called here, when the EXEC_SERVER call
       that moved the data ends (as Flycast's HLE BIOS does), out of the syscall: the callback calls it again. */
    if (gd.dma_kick) {
        /* Windows CE (MMU on): its CD driver waits for the G1 DMA end interrupt (ASIC ISTNRM bit 14) in an
           interrupt thread before it asks for the next piece. Our copy raises none, so a real 32-byte G1 DMA from
           the NetDIMM to a scratch buffer gives it one; here, out of the syscall, as the interrupt thread runs
           the syscalls again. */
        gd.dma_kick = 0;
        cart_dma(PHYS(RES_SCRATCH) + 0x800, H.archive_base & ~31u, 32);
    }
    if (gd.dma_cb) {
        gd.dma_cb = 0;
        if (gd.callback) ((callback_t)gd.callback)(gd.callback_arg);
    }
    if (!pio_cb_running) {          /* (the callback's own syscalls leave the next call to this loop) */
        pio_cb_running = 1;
        while (gd.pio_ended) {
            gd.pio_ended = 0;
            if (gd.callback) ((callback_t)gd.callback)(gd.callback_arg);
        }
        pio_cb_running = 0;
    }
    stage(6, dbg_val[0]);
    return r0;
}

static s32 gd_syscall_body(u32 r4, u32 r5, u32 r6, u32 r7) {
    if (r6 != 0) { /* the MISC superfunction: INIT, SETVECTOR */
        dlog(0x4d495343u, r4, r5, r7);
        return 0;
    }
    switch (r7) {
    case 0: /* REQ_CMD */
        if (gd.status != GDC_OK) return 0;
        for (int i = 0; i < 4; i++) gd.params[i] = in_ram(r5) ? ((volatile u32 *)r5)[i] : 0;
        mset(gd.result, 0, sizeof gd.result);
        if (gd.next_id == 0xffffffffu || gd.next_id == 0) gd.next_id = 1;
        gd.last_id = gd.next_id++;
        gd.status = GDC_BUSY;
        gd.command = r4;
        gd.multi_count = 0;
        gd.read_total = 0;
        dlog(0x52510000u | r4, gd.params[0], gd.params[1], r5);
        return (s32)gd.last_id;
    case 1: { /* GET_CMD_STAT */
        s32 r0;
        for (int i = 0; i < 4; i++) put32(r5 + i * 4, gd.result[i]);
        if (gd.status == GDC_OK || gd.status == GDC_BUSY) return gd.status;
        if (r4 != gd.last_id) return GDC_OK;
        r0 = gd.status;
        /* As Flycast's HLE BIOS: a stream read waiting for its next REQ_PIO_TRANS to be served reads "busy".
           Windows CE's driver (MMU on) then polls again; with "continue" it waited for the drive's interrupt. */
        if (gd.status == GDC_CONTINUE && gd.command == GDCC_REQ_PIO_TRANS && (REG32(0xff000010) & 1)) r0 = GDC_BUSY;
        if (gd.status == GDC_CONTINUE && gd.multi_count == 0) {
            gd.status = GDC_COMPLETE;
            gd.result[3] = 0;
        } else if (gd.status != GDC_CONTINUE) {
            gd.status = GDC_OK;
            gd.last_id = 0xffffffffu;
        }
        return r0;
    }
    case 2: /* EXEC_SERVER */
        if (gd.status == GDC_BUSY || (gd.status == GDC_CONTINUE && gd.command == GDCC_REQ_PIO_TRANS))
            gd_command();
        return 0;
    case 3: /* INIT_SYSTEM */
        gd_reset_state();
        return 0;
    case 4: /* GET_DRV_STAT */
        put32(r4, gd.status == GDC_CONTINUE || cd.state == 1 ? 3 : 1); /* play / pause (CD audio playing: play) */
        /* GD-ROM; a CD (DIMM_CDDA with the whole TOC of a CD image from track 1): CD-ROM XA, as the drive says of a
           self-booting CD-R */
        put32(r4 + 4, (H.flags & DIMM_CDDA) && H.first_track == 1 ? 0x20 : 0x80);
        return 0;
    case 5: /* G1_DMA_END */
        if (H.flags & DIMM_DMAIRQ) REG32(0xa05f6900) = 1u << 14;  /* ISTNRM GD DMA end (Flycast's HLE cancels it here) */
        gd.callback = r4;
        gd.callback_arg = r5;
        if (gd.callback && gd.dma_ended) {
            gd.dma_ended = 0;
            /* DMAIRQ: called from inside, the callback's own GET_CMD_STAT calls come back "busy" (nested) for
               ever (MSR.BIN); out of the syscall they get the real status */
            if (H.flags & DIMM_DMAIRQ) { gd.dma_cb = 1; return 0; }
            return ((callback_t)gd.callback)(gd.callback_arg);
        }
        return 0;
    case 6: /* REQ_DMA_TRANS */
        gd.params[0] = ((volatile u32 *)r5)[0];
        gd.params[1] = ((volatile u32 *)r5)[1];
        if (gd.status != GDC_CONTINUE || gd.params[1] > gd.multi_count || gd.params[1] == 0) return GDC_ERR;
        multi_xfer(gd.params[0], gd.params[1], 1);
        gd.result[2] = 2048;
        gd.result[3] = gd.multi_count ? 1 : 0;
        gd.dma_ended = 1;
        if ((REG32(0xff000010) & 1) || (H.flags & DIMM_DMAIRQ)) gd.dma_kick = 1; /* Windows CE, DMAIRQ: see gd_syscall */
        if (gd.multi_count == 0) gd.status = GDC_COMPLETE;
        dlog(0x444d4154u, gd.params[0], gd.params[1], gd.multi_count); /* (no DMA interrupt to give) */
        return 0;
    case 7: /* CHECK_DMA_TRANS */
        put32(r5, gd.multi_count);
        return gd.status == GDC_CONTINUE ? GDC_OK : GDC_BUSY;
    case 8: /* READ_ABORT */
        if (r4 == gd.last_id && (gd.status == GDC_CONTINUE || gd.status == GDC_BUSY || gd.status == GDC_COMPLETE)) {
            gd.multi_count = 0;
            gd.read_total = 0;
            gd.read_count = 0;
            return GDC_OK;
        }
        return GDC_ERR;
    case 9: /* RESET */
        gd.last_id = 0xffffffffu;
        gd.status = GDC_OK;
        return 0;
    case 10: /* CHANGE_DATA_TYPE */
        return 0;
    case 11: /* SET_PIO_CALLBACK */
        gd.callback = r4;
        gd.callback_arg = r5;
        return 0;
    case 12: /* REQ_PIO_TRANS */
        gd.params[0] = ((volatile u32 *)r5)[0];
        gd.params[1] = ((volatile u32 *)r5)[1];
        if (gd.status != GDC_CONTINUE || gd.params[1] > gd.multi_count) return GDC_ERR;
        /* (The transfer is done by the next EXEC_SERVER, and then the PIO callback is called: see gd_syscall.
           Doing both here was wrong: Windows CE's driver moves on in its buffer list only after this call
           returns, so a callback called from inside asked for the same piece again and the file data came out
           scrambled: Sega Rally 2 died with a wild pointer while loading CEMM.DLL.) */
        gd.command = GDCC_REQ_PIO_TRANS;
        return 0;
    case 13: /* CHECK_PIO_TRANS */
        if (gd.status != GDC_CONTINUE) return GDC_ERR;
        put32(r5, gd.multi_count);
        return GDC_OK;
    }
    dlog(0x47447878u, r4, r5, r7);
    return 0;
}

/* ------------------------------------------------------------------ */
/* System, font, flash and misc syscalls                               */

static u8 *const flash = (u8 *)RES_FLASH;

static s32 sys_syscall(u32 r4, u32 r5, u32 r6, u32 r7) {
    stage(16, r7 << 8 | (r4 & 0xff));
    dbg_val[4]++;
#ifdef GDTRACE
    dlog(0x53590000u | r7, r4, r5, r6); /* "SY" */
#endif
    dbg_draw();
    (void)r5;
    (void)r6;
    switch (r7) {
    case 0: { /* SYSINFO_INIT */
        u8 *d = (u8 *)0x8c000068;
        mset(d, 0, 24);
        mcpy(d, flash + 0x1a056, 8);
        mcpy(d + 8, flash + 0x1a000, 5);
        return 0;
    }
    case 2: /* SYSINFO_ICON */
        return r4 > 9 ? -1 : 704;
    case 3: /* SYSINFO_ID */
        return 0x8c000068;
    }
    return -1;
}

static u8 font_dummy[64];
#include "biosfont12x24.h"
/* DIMM_BFONT (2026-11-19): a font in the BIOS's layout for the narrow characters, so that KallistiOS's bfont (DreamNeo
   CD's video-mode menu) draws text. 288 * 36 bytes: index 288, where bfont maps unknown characters and the space, is
   the first wide character, blank here; wide (Japanese) characters beyond it are not there. */
static u8 font_bios[289 * 36] __attribute__((aligned(4)));

s32 font_syscall(u32 r1) {
    switch (r1) {
    case 0:                         /* FONTROM_ADDRESS */
        if (H.flags & DIMM_BFONT) {
            static int ready;
            if (!ready) {
                for (u32 i = 0; i < sizeof bios_font_narrow; i++) font_bios[i] = bios_font_narrow[i];
                ready = 1;
            }
            return (s32)font_bios;
        }
        return (s32)font_dummy;     /* no font: the game draws none */
    case 1: return 0;               /* LOCK */
    case 2: return 0;               /* UNLOCK */
    }
    return -1;
}

static const u32 part_offset[5] = {0x1a000, 0x18000, 0x1c000, 0x10000, 0x00000};
static const u32 part_size[5] = {0x2000, 0x2000, 0x4000, 0x8000, 0x10000};

static s32 flash_syscall(u32 r4, u32 r5, u32 r6, u32 r7) {
    stage(32, r7 << 8 | (r4 & 0xff));
    dbg_val[4]++;
#ifdef GDTRACE
    dlog(0x464c0000u | r7, r4, r5, r6); /* "FL" */
#endif
    dbg_draw();
    switch (r7) {
    case 0: /* INFO */
        if (r4 >= 5) return -1;
        put32(r5, part_offset[r4]);
        put32(r5 + 4, part_size[r4]);
        return 0;
    case 1: /* READ */
        if (r4 + r6 > 0x20000) return -1;
        mcpy((void *)r5, flash + r4, r6);
        return 0;
    case 2: /* WRITE (flash: bits only clear) */
        if (r4 + r6 > 0x20000) return -1;
        for (u32 i = 0; i < r6; i++) flash[r4 + i] &= ((u8 *)r5)[i];
        return (s32)r6;
    case 3: /* DELETE */
        for (int i = 0; i < 5; i++)
            if (part_offset[i] == r4) {
                mset(flash + r4, 0xff, part_size[i]);
                return 0;
            }
        return -1;
    }
    return -1;
}

static u32 boot_sectors;

static s32 misc_syscall(u32 r4, u32 r5, u32 r6, u32 r7) {
    stage(48, r7 << 8 | (r4 & 0xff));
    dbg_val[4]++;
    dbg_draw();
    (void)r5;
    (void)r6;
    (void)r7;
    switch (r4) {
    case 0: /* init */
        REG32(0xa05f7404) = 0x0c010000u + boot_sectors * 2048; /* SB_GDSTARD */
        REG32(0xa05f6910) = 0;                                  /* SB_IML2NRM */
        REG32(0xa05f8040) = 0x00c0bebcu;                        /* border colour */
        return 0x00c0bebc;
    case 2: /* check disc: reload part of IP.BIN */
        read_sectors(0x8c008100, H.ip_fad, 7, 0);
        return 0;
    }
    dlog(0x4d697363u, r4, r5, r6); /* exit to the BIOS menu etc.: ignored */
    return 0;
}

/* ------------------------------------------------------------------ */
/* Maple: the game's controller requests answered from the JVS inputs  */

/* Inputs from the last JVS fetch. */
static struct {
    u16 p1;        /* JVS player 1 switches (START 0x8000, UP 0x2000, DOWN 0x1000...) */
    u16 p2;        /* JVS player 2 switches (same bits) */
    u16 analog[3]; /* wheel, accelerator, brake */
    u8 test;
    int valid;
} jvs;

/* Calibration that widens as the controls move (from the cabinet's
   measured ranges: wheel 8448..60160, centre 33792; pedals as below). */
static struct {
    s32 lo, hi;
} cal[3] = {{8448, 60160}, {11776, 47104}, {14080, 47360}};

/* num * range / den without a division instruction */
static u32 div_scale(u32 num, u32 range, u32 den) {
    u32 n = num * range, q = 0;
    for (int b = 31; b >= 0; b--) {
        if ((n >> b) >= den) {
            n -= den << b;
            q |= 1u << b;
        }
    }
    return q > range ? range : q;
}

static u32 scale(int ch, u32 v, u32 range) {
    s32 x = (s32)v;
    if (x < cal[ch].lo) cal[ch].lo = x;
    if (x > cal[ch].hi) cal[ch].hi = x;
    s32 span = cal[ch].hi - cal[ch].lo;
    if (span < 256) return 0;
    /* (x - lo) * range / span without a division: span >> 8 steps */
    u32 num = (u32)(x - cal[ch].lo) * range;
    u32 den = (u32)span;
    u32 q = 0;
    for (int b = 31; b >= 0; b--) {
        if ((num >> b) >= den) {
            num -= den << b;
            q |= 1u << b;
        }
    }
    return q > range ? range : q;
}

/* The wheel either side of its centre (the cabinet's measured 33792). */
#define WHEEL_CENTRE 33792
static u32 wheel(u32 v) {
    static const s32 c = WHEEL_CENTRE;
    if ((s32)v < cal[0].lo) cal[0].lo = (s32)v;
    if ((s32)v > cal[0].hi) cal[0].hi = (s32)v;
    if ((s32)v <= c) {
        u32 span = (u32)(c - cal[0].lo), off = (u32)((s32)v - cal[0].lo);
        return span < 256 ? 128 : div_scale(off, 128, span);
    }
    u32 span = (u32)(cal[0].hi - c), off = (u32)((s32)v - c);
    u32 r = 128 + (span < 256 ? 0 : div_scale(off, 127, span));
    return r > 255 ? 255 : r;
}

#define DC_A_ 0x0004
#define DC_B_ 0x0002
#define DC_C 0x0001
#define DC_B 0x0002
#define DC_A 0x0004
#define DC_START 0x0008
#define DC_UP 0x0010
#define DC_DOWN 0x0020
#define DC_LEFT 0x0040
#define DC_RIGHT 0x0080
#define DC_Y 0x0200
#define DC_X 0x0400

static u32 start_frames, start_used, start_pulse;
#define HOP_WINDOW 60                                    /* polls (one per frame: ~1 s) */
static u32 lever_prev_fwd, lever_hop, hop_window;
/* plane controls (DIMM_PAD_PLANE, and DIMM_PAD_YSGW in plane mode): what gas, brake, START + lever forward and START
   + lever back send, [4] the L trigger otherwise, [5] what is sent always (autofire), [6] 1 = the gas pedal is an
   analog throttle on the L trigger (released = [4], floored = full) and START + gas = L released. Low 16 bits =
   Dreamcast buttons, 0x10000 = R trigger full, 0x20000 = L trigger full, 0x40000 = L trigger released. In RAM so
   that it can be tried live over the NetDIMM (pokes). */
extern u32 jvs_lamp[4];
u32 plane_cfg[9] = { DC_A_, DC_B_, 0, 0, 0, 0, 0, 255, 3 };   /* [7] = how far the R trigger goes for 0x10000;
   [8] = rapid fire on the gas pedal: [0] on for [8] polls and off for [8] (one poll per frame: 2 = 15 shots a
   second, 3 = 10, chosen by the user for Space Harrier on the board, 2026-11-12; 0 = held, the game's own slow
   autofire). */
static u32 rapid_count;
#define PLANE_PADS (H.pad_map == DIMM_PAD_PLANE || H.pad_map == DIMM_PAD_AB2)
static u32 plane_cfg_set, autofire_off, brk_prev;
static u32 plane_mode;                                  /* DIMM_PAD_YSGW: 0 driving, 1 plane */       /* DIMM_PAD_CT: double tap forward = Crazy Hop */

static void pad_state(u32 port, u16 *buttons, u8 *rtrig, u8 *ltrig, u8 *joyx, u8 *joyy) {
    u32 b = 0;
    u32 x = 128, y = 128, acc = 0, brk = 0;
    if (jvs.valid && H.pad_map == DIMM_PAD_JOY) {
        /* Standard NAOMI cabinet (Ikaruga, 2026-11-09): JVS stick and START as they are, buttons 1-6 = A B X Y L R
           (L/R fully pressed), player 1 on port A and player 2 on port B. */
        u32 p = port ? jvs.p2 : jvs.p1;
        if (p & 0x8000) b |= DC_START;
        if (p & 0x2000) b |= DC_UP;
        if (p & 0x1000) b |= DC_DOWN;
        if (p & 0x0800) b |= DC_LEFT;
        if (p & 0x0400) b |= DC_RIGHT;
        if (p & 0x0200) b |= DC_A;
        if (p & 0x0100) b |= DC_B;
        if (p & 0x0080) b |= DC_X;
        if (p & 0x0040) b |= DC_Y;
        if (p & 0x0020) brk = 255;
        if (p & 0x0010) acc = 255;
        /* the digital stick on the analog stick too (3D games read only that one) */
        x = (p & 0x0800) ? 0 : (p & 0x0400) ? 255 : 128;
        y = (p & 0x2000) ? 0 : (p & 0x1000) ? 255 : 128;
    } else if (jvs.valid && (H.pad_map == DIMM_PAD_WHEEL || H.pad_map == DIMM_PAD_CT || H.pad_map == DIMM_PAD_YSGW ||
                             H.pad_map == DIMM_PAD_WHEELUD || H.pad_map == DIMM_PAD_NES ||
                             PLANE_PADS)) {
        /* Crazy Taxi cabinet default for games not tuned yet (2026-11-09). START is sent on release, and only if
           nothing else was used while it was held; while held it shifts the controls: lever = up/down, brake = X,
           gas = Y. Otherwise lever forward = B, back = A, gas = R trigger, brake = L trigger. The wheel is the
           analog stick X always, and the d-pad left/right at the ends of its travel (menus). */
        x = wheel(jvs.analog[0]);
        acc = scale(1, jvs.analog[1], 255);
        brk = scale(2, jvs.analog[2], 255);
        acc = acc < 15 ? 0 : acc;
        brk = brk < 15 ? 0 : brk;
        u32 start = jvs.p1 & 0x8000, fwd = jvs.p1 & 0x2000, back = jvs.p1 & 0x1000, brk_raw = brk;
        if (H.pad_map == DIMM_PAD_NES) {
            /* NesterDC (2026-11-20, the user's scheme): START is sent when it is released, and only if nothing else
               was used while it was held. Held, it shifts: gas = X, brake = Y, lever forward = L trigger, back =
               R trigger, wheel at its right end = START+RIGHT held (the program's ROM menu). */
            if (start) {
                u32 ltr = fwd ? 255 : 0, rtr = back ? 255 : 0;
                /* a new press ends the previous tap's pulse (2026-12-02): fast taps no longer join into one long
                   START (Gens4All took them for START held and went back to the game list) */
                if (!start_frames) start_pulse = 0;
                if (acc > 64) { b |= DC_X; start_used = 1; }
                if (brk > 64) { b |= DC_Y; start_used = 1; }
                if (fwd || back) start_used = 1;
                if (x > 140) { b |= DC_START | DC_RIGHT; start_used = 1; }   /* the program's ROM-menu combo */
                if (x < 116) start_used = 1;
                /* START held on its own for ~1 s (2026-12-02): sent from then on while held, and no pulse on release
                   (Gens4All: START held goes back to the game list) */
                if (++start_frames > HOP_WINDOW && !start_used) b |= DC_START;
                acc = rtr; brk = ltr;
            } else {
                if (start_frames && start_frames <= HOP_WINDOW && !start_used) start_pulse = 30;
                start_frames = 0;
                start_used = 0;
                if (acc > 64) b |= DC_A;
                if (brk > 64) b |= DC_B;
                if (fwd) b |= DC_UP;
                if (back) b |= DC_DOWN;
                acc = brk = 0;
            }
            if (start_pulse) { start_pulse--; b |= DC_START; }
            if (!start) {
                if (x < 116) b |= DC_LEFT;
                if (x > 140) b |= DC_RIGHT;
            }
            goto nes_done;
        }
        if (PLANE_PADS) plane_mode = 1;     /* After Burner II / Space Harrier on their own */
        if (H.pad_map == DIMM_PAD_AB2 && !plane_cfg_set) {
            /* After Burner II (tried live on the board with the user, 2026-11-11): R = vulcan, A = missile, and the
               L trigger is the arcade's analog throttle: released = slowest, full = afterburner, half = cruise (as
               MAME's default). First "gas = vulcan, brake = missile, START + lever = throttle"; the user then chose:
               vulcan always on, gas pedal = throttle (released = cruise, floored = afterburner), brake = missile,
               START + gas = slow down, START + brake = autofire off/on (START + lever not used any more). */
            plane_cfg[0] = 0; plane_cfg[1] = DC_A_; plane_cfg[2] = 0; plane_cfg[3] = 0;
            plane_cfg[4] = 0x80; plane_cfg[5] = 0x10000; plane_cfg[6] = 2;
            /* the arcade's lamps on the START button: the game is the arcade program on a 68000 emulator
               (BURNER/AB2.BIN), whose I/O chip at 0x140000 is plain memory at 0x8ca40000; output port D
               (0x140007) is the byte at 0x8ca40006 */
            jvs_lamp[0] = 1; jvs_lamp[2] = 0x8ca40006; jvs_lamp[3] = 0x70;
        }
        plane_cfg_set = 1;
        u32 trig = 0, gas = acc;
        if (PLANE_PADS && !autofire_off) trig = plane_cfg[5];
        if (start && PLANE_PADS) {
            if (fwd) trig |= plane_cfg[2];
            if (back) trig |= plane_cfg[3];
            if (plane_cfg[6] && acc > 64) trig |= 0x40000;
            /* START + brake = autofire off / on (held, it skipped After Burner II's continue countdown) */
            if (plane_cfg[5] && brk > 64 && !brk_prev) { autofire_off ^= 1; trig &= ~plane_cfg[5]; }
            if (fwd || back || (plane_cfg[6] && acc > 64) || brk > 64) start_used = 1;
            gas = 0;
            start_frames = 1;
            acc = brk = 0;
        } else if (start) {
            u32 ud = H.pad_map != DIMM_PAD_WHEELUD;     /* WHEELUD: START + lever = B/A */
            if (fwd) b |= ud ? DC_UP : DC_B;
            if (back) b |= ud ? DC_DOWN : DC_A;
            if (brk > 64) b |= DC_X;
            if (acc > 64) b |= DC_Y;
            if (fwd || back || brk > 64 || acc > 64) start_used = 1;
            start_frames = 1;
            hop_window = 0;
            acc = brk = 0;
            if (H.pad_map == DIMM_PAD_YSGW) {
                /* Yu Suzuki Game Works (2026-11-09): START + wheel full left = driving controls,
                   START + wheel full right = plane controls (After Burner II, Space Harrier) */
                if (x < 16) { plane_mode = 0; start_used = 1; }
                if (x > 239) { plane_mode = 1; start_used = 1; }
            }
        } else {
            if (start_frames && !start_used) start_pulse = 30;
            start_frames = 0;
            start_used = 0;
            if (H.pad_map == DIMM_PAD_CT) {
                /* Crazy Taxi 2 (2026-11-09, v6): a tap of the lever forward = drive (B) and arms the Crazy Hop for
                   HOP_WINDOW polls (~1 s); a second tap forward inside that window = Crazy Hop (Y). Lever back =
                   reverse (A) and disarms it (the Crazy Dash/Drift go through R, so they never double-tap D). */
                if (fwd && !lever_prev_fwd) {
                    lever_hop = hop_window != 0;
                    hop_window = lever_hop ? 0 : HOP_WINDOW;
                }
                if (fwd) b |= lever_hop ? DC_Y : DC_B;
                if (back) { b |= DC_A; hop_window = 0; }
                if (hop_window) hop_window--;
            } else if ((H.pad_map == DIMM_PAD_YSGW || PLANE_PADS) && plane_mode) {
                /* plane: lever forward = up (as the arcade stick pushed forward), back = down, on the d-pad and
                   the analog stick; gas = A (fire), brake = B (missile); no triggers */
                if (fwd) { b |= DC_UP; y = 0; }
                if (back) { b |= DC_DOWN; y = 255; }
                if (acc > 64) {
                    u32 r = plane_cfg[8];
                    if (!r || rapid_count < r) trig |= plane_cfg[0];
                    if (r && ++rapid_count >= 2 * r) rapid_count = 0;
                } else rapid_count = 0;
                if (brk > 64) trig |= plane_cfg[1];
                acc = brk = 0;
            } else if (H.pad_map == DIMM_PAD_WHEELUD) {
                if (fwd) b |= DC_UP;                /* lever = up/down (Test Drive 6: gear up / down) */
                if (back) b |= DC_DOWN;
            } else {
                if (fwd) b |= DC_B;
                if (back) b |= DC_A;
            }
        }
        lever_prev_fwd = fwd;
        brk_prev = brk_raw > 64;
        b |= trig & 0xffff;
        if (trig & 0x10000) acc = plane_cfg[7];
        if (PLANE_PADS) {
            brk = plane_cfg[4];
            /* [6] = 1: the pedal moves the throttle; 2: all or nothing, as START + lever did (with the pedal the
               afterburner did not always come on, on the board; with START + lever it did) */
            if (plane_cfg[6] == 1) brk += (255 - brk) * (gas >= 192 ? 256 : gas + (gas >> 2) + (gas >> 4) + (gas >> 6)) >> 8;
            if (plane_cfg[6] == 2 && gas > 64) brk = 255;
        }
        if (trig & 0x20000) brk = 255;
        if (trig & 0x40000) brk = 0;
        if (start_pulse) { start_pulse--; b |= DC_START; }
        if (H.pad_map == DIMM_PAD_YSGW && start) {
            /* (START + wheel at the end = change of controls: no d-pad) */
        } else if ((H.pad_map == DIMM_PAD_YSGW || PLANE_PADS) && plane_mode) {
            if (x < 64) b |= DC_LEFT;                /* plane: the d-pad from half the wheel's travel */
            if (x > 191) b |= DC_RIGHT;
        } else {
            if (x < 16) b |= DC_LEFT;
            if (x > 239) b |= DC_RIGHT;
        }
nes_done:;
    } else if (jvs.valid) {
        x = wheel(jvs.analog[0]);
        acc = scale(1, jvs.analog[1], 255);
        brk = scale(2, jvs.analog[2], 255);
        /* small dead zones on the pedals */
        acc = acc < 15 ? 0 : acc;
        brk = brk < 15 ? 0 : brk;
        u32 start = jvs.p1 & 0x8000, fwd = jvs.p1 & 0x2000, back = jvs.p1 & 0x1000;
        if (H.pad_map == DIMM_PAD_FZX) {
            /* F-Zero X (fzerox-naomi, 2026-11-27, the user's scheme in N64 terms; the port reads DC A/B/X/Y/C and the
               triggers as N64 A/B/C-down/C-up/C-right and Z/R): START = START on release (if nothing else was used),
               lever back = A, lever forward = B+A, brake = Z, gas = R; with START held: lever = stick up/down,
               brake = C-down, gas = Z+R, wheel right = C-right, wheel left = C-up. */
            u32 wx = x;
            if (start) {
                if (fwd) y = 0;
                if (back) y = 255;
                if (brk > 64) b |= DC_X;
                if (acc > 64) { acc = 255; brk = 255; } else { acc = 0; brk = 0; }
                if (wx > 191) b |= DC_C;
                if (wx < 64) b |= DC_Y;
                if (fwd || back || (b & (DC_X | DC_C | DC_Y)) || acc) start_used = 1;
                start_frames = 1;
            } else {
                if (start_frames && !start_used) start_pulse = 30;
                start_frames = 0;
                start_used = 0;
                if (back) b |= DC_A;
                if (fwd) b |= DC_A | DC_B;
            }
            if (start_pulse) { start_pulse--; b |= DC_START; }
            {
                int sx = 128 + ((int)x - 128) * 5 / 2;
                x = sx < 0 ? 0 : sx > 255 ? 255 : sx;
            }
        } else if (H.pad_map == DIMM_PAD_SWR) {
            /* Star Wars Episode I Racer (2026-12-10, the user's scheme; the game: A accelerate, X brakes, R slide,
               L repair, B/Y roll right/left and back in menus, d-pad up camera, down look back, left map) */
            if (start) {
                u32 used = fwd || back || acc > 64 || brk > 64 || x < 16 || x > 239;
                if (fwd) b |= DC_UP;
                if (back) b |= DC_DOWN;
                if (x < 16) b |= DC_LEFT;
                if (x > 239) b |= DC_RIGHT;
                if (acc > 64) b |= DC_B;
                if (brk > 64) b |= DC_Y;
                if (used) start_used = 1;
                start_frames = 1;
                x = 128;                          /* the wheel is the d-pad now, not the stick */
                acc = brk = 0;
            } else {
                if (start_frames && !start_used) start_pulse = 30;
                start_frames = 0;
                start_used = 0;
                if (acc > 64) b |= DC_A;
                if (brk > 64) b |= DC_X;
                acc = back ? 255 : 0;             /* lever back = R trigger (slide) */
                brk = fwd ? 255 : 0;              /* lever forward = L trigger (repair) */
            }
            if (start_pulse) { start_pulse--; b |= DC_START; }
        } else if (H.pad_map == DIMM_PAD_MENU || H.pad_map == DIMM_PAD_POLE || H.pad_map == DIMM_PAD_MK64) {
            /* Yu Suzuki Game Works (2026-11-08): START is a plain START, but it is sent when released, and only if
               the lever was not used while it was held: START + lever forward = up, START + lever back = down
               (the menu needs clean up/down). Lever alone = B/A; wheel at the end of its travel = left/right. */
            if (start) {
                if (fwd) b |= DC_UP;
                if (back) b |= DC_DOWN;
                if (fwd || back) start_used = 1;
                start_frames = 1;
            } else {
                if (start_frames && !start_used) start_pulse = 30;  /* START for 30 polls after a clean tap (8 was too short?) */
                start_frames = 0;
                start_used = 0;
                if (fwd) b |= DC_B;
                if (back) b |= DC_A;
            }
            if (start_pulse) { start_pulse--; b |= DC_START; }
            if (x < 16) b |= DC_LEFT;
            if (x > 239) b |= DC_RIGHT;
            if (H.pad_map == DIMM_PAD_POLE) {
                /* Pole Position (Namco Museum, 2026-11-09): A accelerates, B brakes, R toggles Low/High */
                b &= ~(u32)(DC_A | DC_B);
                if (acc > 64) b |= DC_A;
                if (brk > 64) b |= DC_B;
                acc = (!start && (fwd || back)) ? 255 : 0;
                brk = 0;
            }
            if (H.pad_map == DIMM_PAD_MK64) {
                /* Mario Kart 64 (mk64-dc, BUTTON_SWAP_X: DC A = N64 A, B = B, X = C-right, L trigger = Z in a race
                   and L in menus, R trigger = R) */
                /* The user's scheme (2026-11-26): brake = N64 B; START + brake = N64 L (DC C: our mk64-dc patch
                   makes it N64 L, as the port has no DC button for L in a race); gas + START = stick down (2026-11-26,
                   at first with N64 Z too). Either way START is not sent on release. */
                u32 throwb = start && acc > 64;
                b &= ~(u32)(DC_A | DC_B);
                if (acc > 64) b |= DC_A;
                if (start && brk > 64) {
                    b |= DC_C;
                    start_used = 1;
                } else if (brk > 64) b |= DC_B;     /* DC B = N64 B (mk64-dc is built with BUTTON_SWAP_X: DC X = C-right) */
                if (throwb) {
                    start_used = 1;
                    y = 255;                         /* stick down */
                }
                acc = (!start && fwd) ? 255 : 0;     /* lever forward = R trigger = N64 R: hop / drift */
                brk = (!start && back) ? 255 : 0;    /* lever back = L trigger = N64 Z: use item */
                /* the user asked for much less wheel travel (2026-11-13): 2.5x around the centre, so the
                   stick is at its end at 40 % of the wheel's travel (the d-pad above still needs the lock) */
                {
                    int sx = 128 + ((int)x - 128) * 5 / 2;
                    x = sx < 0 ? 0 : sx > 255 ? 255 : sx;
                }
            }
        } else {
            /* Crazy Taxi cabinet mapping (tuned on Crazy Taxi 2, 2026-11-08):
               START          -> Y at once (Crazy Hop); held for a second it becomes START (title, pause)
               lever forward  -> B (drive gear; "back" in menus), lever back -> A (reverse gear; "accept")
               wheel at the end of its travel -> d-pad left+up / right+down (menu cursor) */
            if (start) {
                if (start_frames < 1000) start_frames++;
                b |= start_frames < 60 ? DC_Y : DC_START;
            } else {
                start_frames = 0;
            }
            if (fwd) b |= DC_B;
            if (back) b |= DC_A;
            if (x < 16) b |= DC_LEFT | DC_UP;
            if (x > 239) b |= DC_RIGHT | DC_DOWN;
        }
        if (jvs.p1 & 0x0800) b |= DC_LEFT;
        if (jvs.p1 & 0x0400) b |= DC_RIGHT;
        if (jvs.p1 & 0x0200) b |= DC_X;
    }
    if (H.flags & DIMM_AUTOSTART) {              /* test: does this program read our pad at all? */
        static u32 auto_n;
        if (++auto_n % 300 < 30) b |= DC_START;
    }
    *buttons = (u16)~b;
    *rtrig = (u8)acc;
    *ltrig = (u8)brk;
    *joyx = (u8)x;
    *joyy = (u8)y;
}

/* Standard controller DEVINFO (functions, function data, area, direction,
   name, licence, power). */
static void devinfo(u32 *w) {
    static const char name[30] = "Dreamcast Controller          ";
    static const char lic[60] = "Produced By or Under License From SEGA ENTERPRISES,LTD.     ";
    u8 *b = (u8 *)w;
    w[0] = 0x01000000u;
    w[1] = 0xfe060f00u;
    w[2] = 0;
    w[3] = 0;
    b[16] = 0xff;
    b[17] = 0;
    mcpy(b + 18, name, 30);
    mcpy(b + 48, lic, 60);
    b[108] = 0xae;
    b[109] = 0x01;
    b[110] = 0xf4;
    b[111] = 0x01;
}

/* Our own DMA list: the MIE poll (request, then fetch, as KOS's driver). */
#define MIE_REQ   0x17
#define MIE_FETCH 0x15
#define MIE_RESP  0x16
#define MIE_EMPTY 0x32
#define MIE_RESP_IO 0x87

/* The cabinet's lamps. [0] != 0: send [1] to the JVS board's outputs with every poll (0x80 = the START button's
   lamp on the Crazy Taxi cabinet, as Cannonball's output 0). [2] != 0: [1] follows a byte of the game's memory:
   0x80 while (byte at [2]) & [3] is not zero. In RAM: can be tried over the NetDIMM. */
u32 jvs_lamp[4];
static int mie_state; /* 0 idle (send a request), 1 request sent, 2 fetch sent */
static u32 *const my_list = (u32 *)RES_MAPLE;
static u32 *const my_recv = (u32 *)(RES_MAPLE + 0x400);

static u32 read_be16(const u8 *p) {
    return (u32)p[0] << 8 | p[1];
}

static void mie_parse(void) {
    u32 hdr = my_recv[0];
    if (mie_state == 0) return;
    /* (no log: one entry per frame would flush the GD-ROM ones out of the ring) */
    if (hdr == 0xffffffffu || (hdr & 0xff) != MIE_RESP_IO) {
        mie_state = 0;
        return;
    }
    if (mie_state == 1) { /* request accepted: fetch next */
        mie_state = 2;
        return;
    }
    const u8 *d = (const u8 *)&my_recv[1];
    u32 words = hdr >> 24;
    { /* (debug: the last fetch answer) */
        u32 *keep = (u32 *)(RES_MAPLE + 0x800);
        for (u32 i = 0; i < 32; i++) keep[i] = my_recv[i];
    }
    /* Not ready (MIE_EMPTY): fetch again, but not for ever. A short answer that is not MIE_EMPTY is NOT "not
       ready": on the board (Sega Rally 2 DX under Windows CE, 2026-11-26) the MIE once gave a 5-word MIE_RESP and
       then the same 5 words to every fetch; we kept fetching and the cabinet's inputs stayed at rest (the game
       running, music playing) until a lucky answer. Setting mie_state to 0 over the NetDIMM brought them back at
       once: so a short answer, or 30 fetches in a row, mean a new request. */
    static u32 fetches;
    if (d[0] == MIE_EMPTY && words >= 1 && ++fetches < 30) return;
    fetches = 0;
    if (words < 8) {
        mie_state = 0;
        return;
    }
    if (words * 4 >= 54 && d[0] == MIE_RESP && (d[18] & 0x80) && d[26] == 1) {
        jvs.p1 = (u16)read_be16(d + 28);
        jvs.p2 = (u16)read_be16(d + 30);
        for (int i = 0; i < 3; i++) jvs.analog[i] = (u16)read_be16(d + 38 + i * 2);
        jvs.test = (d[6] & 0x10) == 0;
        jvs.valid = 1;
    }
    mie_state = 0;
}

static u32 mie_build(void) {
    u32 *w = my_list;
    u8 *data = (u8 *)&w[3];
    u32 len;
    if (mie_state == 2) {
        len = 1;
        mset(data, 0, 4);
        data[0] = MIE_FETCH;
    } else {
        /* SWINP 2 players x 2 bytes, COININP 2 slots, ANLINP 8 channels */
        static const u8 req[15] = {MIE_REQ, 0x77, 0, 0, 0, 0, 1, 7, 0x20, 2, 2, 0x21, 2, 0x22, 8};
        len = 4;
        mset(data, 0, 20);
        mcpy(data, req, sizeof req);
        if (jvs_lamp[0] && jvs_lamp[2]) jvs_lamp[1] = (*(volatile u8 *)jvs_lamp[2] & jvs_lamp[3]) ? 0x80 : 0;
        if (jvs_lamp[0]) {
            /* the cabinet's lamps: JVS general purpose output (OUTPUT1, 1 byte) after the inputs; its report byte
               comes after theirs, so nothing moves in the answer */
            data[7] = 10;
            data[15] = 0x32; data[16] = 1; data[17] = (u8)jvs_lamp[1];
            len = 5;
        }
        mie_state = 1;
    }
    w[0] = 0x80000000u | len;                         /* last, port A */
    w[1] = PHYS(my_recv);
    w[2] = 0x86u | 0x20u << 8 | 0x00u << 16 | len << 24; /* MIE IO, to A main unit */
    my_recv[0] = 0xffffffffu;
    return PHYS(my_list);
}

/* ------------------------------------------------------------------ */
/* Emulated Visual Memory (DIMM_VMU): 256 blocks of 512 bytes in RAM at RES_VMU, behind the port A controller.
   Answers as Flycast's VMU does (DEVINFO, GETMEMINFO, BLOCKREAD/WRITE, GETLASTERROR; LCD and clock accepted). */

#define VMU ((u8 *)RES_VMU)
#define VMU_INFO ((volatile u32 *)RES_VMU_INFO)

static void vmu_format(void) {
    u8 *v = VMU;
    if (v[255 * 512] == 0x55 && v[255 * 512 + 15] == 0x55 && v[255 * 512 + 0x46] == 0xfe) return; /* already formatted */
    mset(v, 0, 128 * 1024);
    u8 *root = v + 255 * 512;
    for (int i = 0; i < 16; i++) root[i] = 0x55;
    static const u8 tstamp[8] = {0x20, 0x26, 0x11, 0x09, 0x00, 0x00, 0x00, 0x00};   /* BCD 2026-11-09 */
    mcpy(root + 0x30, tstamp, 8);
    /* media info (also the GETMEMINFO answer): max block, min block, info, FAT at 254 (1 block),
       directory at 253 (13 blocks), icon 0, 200 user blocks, 0x1f */
    static const u8 colour[5] = {0x01, 0xff, 0xff, 0xff, 0x64};
    mcpy(root + 0x10, colour, 5);
    /* icon 5 and 0x80 at +0x56, as a card formatted by a real VMU: without them Windows CE (Sega Rally 2 DX)
       reads the card and refuses to save in it; Katana games did not mind (2026-11-26) */
    static const u16 info[12] = {0xff, 0, 0xff, 0xfe, 1, 0xfd, 13, 5, 200, 0x1f, 0, 0x80};
    for (int i = 0; i < 12; i++) { root[0x40 + i * 2] = (u8)info[i]; root[0x41 + i * 2] = (u8)(info[i] >> 8); }
    u8 *fat = v + 254 * 512;
    for (int b = 0; b < 256; b++) {
        u32 e = 0xfffc;                                   /* free */
        if (b >= 242 && b <= 253) e = b - 1;              /* directory chain 253 -> 241 */
        if (b == 241 || b == 254 || b == 255) e = 0xfffa; /* end of chain */
        fat[b * 2] = (u8)e;
        fat[b * 2 + 1] = (u8)(e >> 8);
    }
}

static void vmu_devinfo(u32 *w) {
    static const char name[30] = "Visual Memory                 ";
    static const char lic[60] = "Produced By or Under License From SEGA ENTERPRISES,LTD.     ";
    u8 *b = (u8 *)w;
    w[0] = 0x0e000000u;   /* storage | LCD | clock */
    w[1] = 0x403f7e7eu;   /* clock */
    w[2] = 0x00100500u;   /* LCD */
    w[3] = 0x00410f00u;   /* storage */
    b[16] = 0xff;
    b[17] = 0;
    mcpy(b + 18, name, 30);
    mcpy(b + 48, lic, 60);
    b[108] = 0x7c;
    b[109] = 0x00;
    b[110] = 0x82;
    b[111] = 0x00;
}

static u32 vmu_block(u32 loc) {          /* location word: partition, phase, block (big-endian 16 bits) */
    return ((loc >> 16) & 0xff) << 8 | loc >> 24;
}

/* One frame for the VMU: data = the frame's words after the header, n of them. Returns the reply length in
   words (header included) written to out. */
static u32 vmu_frame(u32 cmd, u32 dst, const u32 *data, u32 n, u32 *out) {
    u32 rcmd = 7, olen = 0;
    u32 func = n ? data[0] : 0;
    if (cmd == 1 || cmd == 2) {                                   /* DEVINFO / ALLINFO */
        rcmd = 5;
        olen = 28;
        vmu_devinfo(&out[1]);
    } else if (cmd == 10 && func == 0x02000000u) {                /* GETMEMINFO, storage */
        rcmd = 8;
        olen = 7;
        out[1] = 0x02000000u;
        mcpy(&out[2], VMU + 255 * 512 + 0x40, 24);
    } else if (cmd == 10 && func == 0x04000000u) {                /* GETMEMINFO, LCD */
        rcmd = 8;
        olen = 2;
        out[1] = 0x04000000u;
        out[2] = 47 | 31 << 8 | 0x10 << 16 | 2 << 24;
    } else if (cmd == 11 && func == 0x02000000u && n >= 2) {      /* BLOCKREAD */
        u32 blk = vmu_block(data[1]) & 0xff;
        rcmd = 8;
        olen = 2 + 128;
        out[1] = 0x02000000u;
        out[2] = data[1];
        mcpy(&out[3], VMU + blk * 512, 512);
    } else if (cmd == 11 && func == 0x08000000u) {                /* BLOCKREAD, clock: 2026-11-09 00:00 */
        rcmd = 8;
        olen = 3;
        out[1] = 0x08000000u;
        out[2] = (2026 & 0xff) | (2026 >> 8) << 8 | 11 << 16 | 9u << 24;
        out[3] = 0;
    } else if (cmd == 12 && func == 0x02000000u && n >= 2) {      /* BLOCKWRITE: phase = 128-byte quarter */
        u32 blk = vmu_block(data[1]), phase = (data[1] >> 8) & 0xff;
        u32 adr = blk * 512 + phase * 128, bytes = (n - 2) * 4;
        if (adr + bytes <= 128 * 1024) {
            mcpy(VMU + adr, &data[2], bytes);
            VMU_INFO[1]++;                                        /* for the netbooter: this block changed */
            VMU_INFO[16 + (blk & 0xff)] = VMU_INFO[1];
        } else rcmd = 0xfb;                                       /* file error */
    } else if (cmd == 12 || cmd == 13 || cmd == 14) {             /* LCD / clock writes, GETLASTERROR, SETCOND */
        rcmd = 7;
    } else if (cmd == 9) {                                        /* GETCOND: nothing to report */
        rcmd = 8;
        olen = 2;
        out[1] = func;
        out[2] = 0;
    } else {
        rcmd = 0xfe;                                              /* unknown function */
    }
    out[0] = rcmd | (dst & 0xc0) << 8 | dst << 16 | olen << 24;
    return olen + 1;
}

/* Called by the game's maple driver with its frame list, just before it
   starts the DMA: answer every frame into its receive buffer, and hand the
   hardware our MIE poll instead (its end interrupt is the game's). */
static u32 hook_calls, cond_calls;
static u32 vmu_trace_n, hook_bad;
static u32 hook_out;

/* (debug, DIMM_BLACKBOX) Black box at 0x8dda0000, written through P2 and above everything boot() clears: it
   survives the board resetting itself and another image being loaded (one WITHOUT the flag, which would clear
   it), which then reads it over the NetDIMM. This is how the VMU's address error was found.
   [0] "BOX!" [1] exceptions [2] maple hooks entered [3] left [4] VMU frames [5] bad lists [6] TMU2 samples
   [8..] 16 exceptions x 8 words: EXPEVT, SPC, SSR, TEA, r15, PR at the time, hooks, 0
   [0x100..] the first 32 VMU frames x 4 words; [0x200..0x20f] the last 16 sampled PCs;
   [0x400..0x5ff] the last 128 VMU frames (frame n at 0x400 + (n & 127) * 4, n < [4]): header, first two data
   words (function, location), the answer's header */
#define BOX ((volatile u32 *)0xadda0000u)
static int box_on;
void exc_record(void) {
    u32 n = BOX[1], spc, ssr, pr, sp;
    __asm__ volatile("stc spc,%0" : "=r"(spc));
    __asm__ volatile("stc ssr,%0" : "=r"(ssr));
    __asm__ volatile("sts pr,%0" : "=r"(pr));
    __asm__ volatile("mov r15,%0" : "=r"(sp));
    if (n < 16) {
        volatile u32 *e = &BOX[8 + n * 8];
        e[0] = REG32(0xff000024);
        e[1] = spc;
        e[2] = ssr;
        e[3] = REG32(0xff00000c);
        e[4] = sp;
        e[5] = REG32(sp);              /* the PR the stub pushed */
        e[6] = BOX[2];
        (void)pr;
    }
    BOX[1] = n + 1;
}
/* General exceptions (VBR + 0x100) pass through exc_record: the Katana entry starts with five nops and has
   free room at +0x140. */
static int exc_armed;
extern void icache_inval(void);
static void exc_arm(void) {
    u32 vbr;
    if (exc_armed) return;
    __asm__ volatile("stc vbr,%0" : "=r"(vbr));
    if (vbr != 0x8c00f400u) return;
    volatile u16 *c = (volatile u16 *)0xac00f500u;
    for (int i = 0; i < 5; i++) if (c[i] != 0x0009) return;
    for (int i = 0x20; i < 0x2c; i++) if (c[i] != 0x0009 && c[i] != 0) return;
    static const u16 stub[10] = {0x2f06, 0x4f22, 0xd003, 0x400b, 0x0009, 0x4f26, 0x60f6, 0xafd9, 0x0009, 0x0009};
    cache_purge(0x8c00f500u, 0x60);
    for (int i = 0; i < 10; i++) c[0x20 + i] = stub[i];
    *(volatile u32 *)0xac00f554u = (u32)exc_record;
    c[0] = 0xa01e;
    icache_inval();
    exc_armed = 1;
}

/* The game's frame list, read uncached after a purge: whatever way the game wrote it (through P2 as Daytona
   does, or through the cache), we see what is in RAM now and not lines cached on an earlier call. (Written as
   a suspect for the VMU crash on the board; the cause was the pattern word below. Kept: it is the safe way.) */
static const u32 *frame_at(u32 a, u32 words) {
    cache_purge((a & 0x1fffffffu) | 0x80000000u, words * 4);
    return (const u32 *)P2(a);
}

u32 maple_hook(u32 list) {
    const u32 *in = frame_at(list, 3);
    if (box_on) {
        exc_arm();
        BOX[2]++;
    }
    /* SB_MDAPRO: maple DMA allowed range. Some Katana games (Namco Museum, Power Drift, F355) set 0x6155404f =
       0x0c000000-0x0cffffff only, which blocks the hardware DMA of our MIE poll in RES_MAPLE (0x0dd40000): no JVS
       inputs at all on the board (Flycast does not check it). 0x6155407f = 0x0c000000-0x0fffffff, as Ikaruga. */
    REG32(0xa05f6c8c) = 0x6155407fu;
    dimm_service();
    cdda_pump();
    hook_calls++;
    dbg_val[2]++;
    dbg_draw();
    mie_parse();
    for (int guard = 0; guard < 64; guard++) {
        u32 w0 = in[0];
        u32 len = w0 & 0xff;
        u32 recv = in[1] | 0x80000000u;
        u32 hdr = in[2];
        u32 cmd = hdr & 0xff, dst = (hdr >> 8) & 0xff;
        u32 port = (dst >> 6) & 3;
        if ((w0 >> 8 & 7) == 0) frame_at((u32)in + 12, len);
        static u32 out[2 + 2 + 128];
        u32 olen = 0;
        if ((w0 >> 8 & 7) == 0 && (len > 0x90 || (recv & 0x1fffffffu) < 0x0c000000u || (recv & 0x1fffffffu) >= 0x0e000000u)) {
            hook_bad++;                                           /* not a frame list: touch nothing */
            break;
        }
        int answer = (port == 0 || (port == 1 && H.pad_map == DIMM_PAD_JOY)) && (dst & 0x20) && (w0 >> 8 & 7) == 0;
        int vmu = (H.flags & DIMM_VMU) && port == 0 && (dst & 0x3f) == 0x01 && (w0 >> 8 & 7) == 0;
        if (vmu) {
            if (box_on && vmu_trace_n < 32) {
                volatile u32 *e = &BOX[0x100 + vmu_trace_n * 4];
                e[0] = hdr;
                e[1] = len ? in[3] : 0;
                e[2] = recv;
                e[3] = hook_calls | (len > 1 ? in[4] & 0xffff0000u : 0);
            }
            if (box_on) BOX[4] = vmu_trace_n + 1;
            olen = vmu_frame(cmd, dst, in + 3, len, out);
            if (box_on) {                                 /* ring of the last 128: frame header, 2 data words, answer */
                volatile u32 *e = &BOX[0x400 + (vmu_trace_n & 127) * 4];
                e[0] = hdr;
                e[1] = len ? in[3] : 0;
                e[2] = len > 1 ? in[4] : 0;
                e[3] = out[0];
            }
            vmu_trace_n++;
        } else if (answer) {
            u32 rcmd = 7; /* ACK */
            if (cmd == 1 || cmd == 2) { /* DEVINFO / ALLINFO */
                rcmd = 5;
                olen = 28;
                devinfo(&out[1]);
            } else if (cmd == 9) { /* GETCOND */
                cond_calls++;
                u8 *b = (u8 *)&out[2];
                rcmd = 8;
                olen = 3;
                out[1] = 0x01000000u;
                pad_state(port, (u16 *)b, b + 2, b + 3, b + 4, b + 5);
                b[6] = b[7] = 128;
            }
            u32 subs = (H.flags & DIMM_VMU) && port == 0 ? 0x01 : 0;    /* sub-unit present: the VMU in slot 1 */
            out[0] = rcmd | (port << 6) << 8 | (0x20u | (port << 6) | subs) << 16 | olen << 24;
            olen++;
        } else {
            out[0] = 0xffffffffu; /* nothing connected */
            olen = 1;
        }
        /* Only a frame with a receive buffer gets an answer. A pattern word (reset, NOP, light gun: bits 8-10)
           stands alone: the word after it is the next frame, not an address. We used to store "nothing
           connected" through it: with a VMU the Katana driver sends such a word, the next frame began with
           0x00000001, and the store to 0xa0000001 was an address error (EXPEVT 0x100 at hook 42 on the real
           board, read from the black box; Flycast lets the store go, so there it always worked). */
        if ((w0 >> 8 & 7) == 0 && !(recv & 3)) {
            cache_purge(recv, olen * 4);
            u32 *r = P2(recv);
            for (u32 i = 0; i < olen; i++) r[i] = out[i];
        }
        if (w0 & 0x80000000u) break;
        in = frame_at((u32)in + ((w0 >> 8 & 7) != 0 ? 4 : (3 + len) * 4), 3);
    }
    hook_out++;
    if (box_on) {
        BOX[3]++;
        BOX[5] = hook_bad;
    }
    return mie_build();
}

/* KallistiOS: maple_dma_addr(list) writes SB_MDSTAR itself; its body becomes a jump here (PATCH_HOOKST). */
/* Windows CE (Sega Rally 2, 2026-11-10). MAPLE.DLL writes SB_MDSTAR once (its frame list, a common buffer) and
   lets the hardware start the DMA at every vblank (SB_MDTSEL = 1); its interrupt thread reads the answers after
   the DMA end interrupt and writes the next frames in the same list. The driver runs in user mode with the MMU
   on, so its code cannot call us; the kernel's interrupt handler can: the branch for ISTNRM bits 12/13 (SYSINTR
   18) jumps to ce_maple_isr (head.S, PATCH_CEMAPLE), which calls this and returns as the original code.
   Here: the list CE gave is answered as for any game (maple_hook) and SB_MDSTAR is pointed to our MIE poll for
   the next vblank. */
extern void ce_maple_isr(void);
/* Windows CE's timer tick (every 25 ms), from ce_tick_isr (head.S, PATCH_CETICK): the NetDIMM is served from here
   too, so the board can be read over the network (peek) while CE runs, whatever the game is doing. */
extern void ce_tick_isr(void);
/* (debug) Power Drift's sound tick (TMU2, 125 Hz, handler 0x8c010540) with measurements, read over the NetDIMM:
   [0] ticks, [1] ticks in which the mixer wrote nothing, [2] worst lateness of a tick, [3] worst duration (TCNT2
   units: 12500 = 1 ms), [4] last position, [5] last write offset, [8..23] play position advance between two ticks
   in steps of 64 samples (353 = on time), [24..39] lateness in steps of 0.5 ms, [40..47] bytes written per tick /128 */
u32 pdmon[48];
/* Power Drift's music (2026-11-11). Its mixer (module PD.SHX at 0x8ca9c1e0, run from the 125 Hz TMU2 handler) asks
   this function (the game's 0x8c013f3c, through a pointer the game gives the module) for the play position of its
   stream on the AICA, a ring of 0x4000 bytes per channel, and writes up to 0x38c bytes so that its write offset
   stays between the target (position * 2 + the constant at 0x8ca9c984) and target + 0x38c. If a tick comes more than
   ~2.3 ms late the target is already past the write offset; the mixer takes that for "a whole turn ahead" and writes
   NOTHING until the play position comes round again: 170 ms of old sound. On the NAOMI every read of the music from
   the "disc" (32 KB pieces, interrupts off while we copy from the NetDIMM) delays a tick like that, several times
   a second. Here, when the write offset is behind the target, the mixer gets the position that makes its target
   equal to the write offset: it writes its maximum and catches up in a few ticks, with no gap. */
u32 pd_resync;
u32 pd_pos(u32 stream) {
    u32 pos = ((u32 (*)(u32))0x8c013f3cu)(stream);
    u32 lead = *(volatile u16 *)0x8ca9c984u;
    if (stream != 0 || *(volatile u16 *)0x8ca9c988u != 0x038c || lead >= 0x1000) return pos;
    u32 wr = *(volatile u32 *)0x8cd45c28u;
    if (((wr - ((pos << 1) + lead)) & 0x3ffeu) < 0x2000u) return pos;
    pd_resync++;
    return ((wr - lead) & 0x3ffeu) >> 1;
}
int pd_mon(void) {
    static u32 lastpos, lastwr;
    u32 t0 = REG32(0xffd80024);
    ((int (*)(void))0x8c010540)();
    u32 t1 = REG32(0xffd80024);
    if (*(volatile u32 *)0x8cd45c20u != 0xa09e7f80u) return 0;
    u32 late = 100000 - t0, dur = t0 >= t1 ? t0 - t1 : t0 + 100000 - t1;
    u32 pos = REG32(0xa0800114) & 0x1fff, wr = *(volatile u32 *)0x8cd45c28u & 0x3ffc;
    u32 d = (pos - lastpos) & 0x1fff, w = (wr - lastwr) & 0x3ffc;
    pdmon[0]++;
    if (!w) pdmon[1]++;
    if (late > pdmon[2]) pdmon[2] = late;
    if (dur > pdmon[3]) pdmon[3] = dur;
    pdmon[4] = pos; pdmon[5] = wr;
    pdmon[8 + (d >> 6 > 15 ? 15 : d >> 6)]++;
    pdmon[24 + (late / 6250 > 15 ? 15 : late / 6250)]++;
    pdmon[40 + (w >> 7 > 7 ? 7 : w >> 7)]++;
    lastpos = pos; lastwr = wr;
    return 0;
}
u32 ce_ticks;
static int ce_tick_busy;
void ce_tick(void) {
    ce_ticks++;
    dbg_draw();
    if (diag_on) {      /* row 21: where the tick interrupted (SPC), row 22: SSR */
        u32 spc, ssr, sof = REG32(0xa05f8050) & 0x00fffffc, size = REG32(0xa05f805c);
        u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
        if (line < 640 || line > 4096) line = 1280;
        __asm__ volatile("stc spc,%0" : "=r"(spc));
        __asm__ volatile("stc ssr,%0" : "=r"(ssr));
        dbg_row(sof, line, 21, spc, 32);
        dbg_row(sof, line, 22, ssr, 32);
    }
    if (ce_tick_busy) return;
    ce_tick_busy = 1;
    dimm_service();
    ce_tick_busy = 0;
}
static u32 ce_list, ce_ours;
void ce_maple_poll(void) {
    u32 cur = REG32(0xa05f6c04) & 0x1fffffe0u;
    if (cur && cur != ce_ours) ce_list = cur;       /* CE's own list (written at its init) */
    if (!ce_list) return;
    ce_ours = maple_hook(ce_list) & 0x1fffffe0u;
    REG32(0xa05f6c04) = ce_ours;
}

u32 maple_hook_mdstar(u32 list) {
    u32 phys = maple_hook(list);
    REG32(0xa05f6c04) = phys;
    return phys;
}

/* ------------------------------------------------------------------ */
/* Boot                                                                */

extern void font_stub(void);
extern void enter_game(u32 pc, u32 sp);

extern void icache_inval(void);

/* The patch list (see resident.h): at boot, and each time a program starts. */
extern void tramp0(void), tramp1(void), tramp2(void), tramp3(void);
extern void r4fix0(void), r4fix1(void), r4fix2(void), r4fix3(void);
extern u32 r4fix_target[4];
u32 tramp_target[TRAMPS];

/* Diagnostics for the real board (DIMM_DIAG): every 16 calls into the
   resident (syscalls, maple hook), rows of bits into the displayed frame
   buffer, and if the game has left 31 kHz (VGA clock off, or interlace /
   NTSC / PAL sync), the VGA timings the loader had, so that a 31 kHz monitor
   shows something. Rows (white = 1, MSB first):
   0 heartbeat, 1 GD-ROM calls, 2 last GD call (r7 << 8 | r4), 3 maple polls,
   4 last sector (low 16), 5 other syscalls, 6 patches << 8 | trampolines,
   7 SPG_CONTROL, 8 FB_R_CTRL (32), 9 times back to VGA, 10 SPG_LOAD (32). */
static const u16 vga_reg_off[8] = {0xd0, 0xd4, 0xd8, 0xdc, 0xe0, 0xe8, 0xec, 0xf0};
static u32 vga_reg[8], vga_saved, vga_restores, diag_calls;

static void vga_save(void) {
    for (int i = 0; i < 8; i++) vga_reg[i] = REG32(0xa05f8000u + vga_reg_off[i]);
    vga_saved = (REG32(0xa05f8044) & 0x800000u) != 0;
}

static void diag_draw(void) {
    diag_on = H.flags & DIMM_DIAG;
    if (!(H.flags & DIMM_DIAG) || ((++diag_calls & 3) && !(REG32(0xff000010) & 1))) return;
    u32 spg = REG32(0xa05f80d0), fbr = REG32(0xa05f8044), load = REG32(0xa05f80d8);
    if (vga_saved && (!(fbr & 0x800000u) || (spg & 0xd0u))) {
        for (int i = 0; i < 8; i++) REG32(0xa05f8000u + vga_reg_off[i]) = vga_reg[i];
        REG32(0xa05f8044) = fbr | 0x800001u;   /* VGA clock, frame buffer read on */
        vga_restores++;
    }
    REG32(0xa05f80e8) &= ~0x8u;                /* video not blanked */
    u32 sof = REG32(0xa05f8050) & 0x00fffffc;
    u32 size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    dbg_row(sof, line, 0, diag_calls >> 2, 16);
    dbg_row(sof, line, 1, dbg_val[0], 16);
    dbg_row(sof, line, 2, dbg_val[1], 16);
    dbg_row(sof, line, 3, dbg_val[2], 16);
    dbg_row(sof, line, 4, dbg_val[3], 16);
    dbg_row(sof, line, 5, dbg_val[4], 16);
    dbg_row(sof, line, 6, (patches_done & 0xff) << 8 | (hook_hits & 0xff), 16);
    dbg_row(sof, line, 7, (H.flags & DIMM_MASKERR) ? REG32(0xa05f688c) : spg, 16); /* SB_FFST (FIFO status) */
    dbg_row(sof, line, 8, fbr, 32);
    dbg_row(sof, line, 9, (H.flags & DIMM_MASKERR) ? err_first : vga_restores, 16); /* GD call of the first ASIC error */
    dbg_row(sof, line, 10, (H.flags & DIMM_MASKERR) ? err_firstval : load, 32); /* ISTERR at the first error */
    dbg_row(sof, line, 11, (H.flags & DIMM_MASKERR) ? err_last : REG32(0xa05f6908), 32); /* ISTERR last / now */
    dbg_row(sof, line, 12, err_last, 32);           /* ISTERR last seen non-zero (MASKERR) */
    dbg_row(sof, line, 13, err_seen, 16);           /* times seen */
    dbg_row(sof, line, 14, REG32(0xa05f6900), 32);  /* ISTNRM */
    dbg_row(sof, line, 15, REG32(0xa05f6904), 16);  /* ISTEXT */
    dbg_row(sof, line, 16, ce_ticks, 16);           /* Windows CE: timer ticks (ce_tick) */
    dbg_row(sof, line, 17, hook_calls, 16);         /* maple hook calls */
    dbg_row(sof, line, 18, REG32(0xff000010), 16);  /* MMUCR (bit 0: MMU on) */
}

/* G2 FIFO watch: a Shinobi "is the G2 FIFO empty" check (SB_FFST bit 0 or 4; called in a loop,
   often with interrupts masked, with r4 = the loop's frame: [0] result, [1] the loop caller's PR)
   that gives up after ~3M tries, counts that and draws rows 16-19 (white = 1, MSB first):
   16 give-ups on bit 0, 17 on bit 4, 18 SB_FFST then (32), 19 the PR of the waiting function (32). */
static u32 g2_stuck[2], g2_spin[2], g2_ffst, g2_pr;
static void g2_draw(void) {
    u32 sof = REG32(0xa05f8050) & 0x00fffffc;
    u32 size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    REG32(0xa05f8044) |= 1;            /* frame buffer read on */
    REG32(0xa05f80e8) &= ~0x8u;        /* video not blanked */
    dbg_row(sof, line, 16, g2_stuck[0], 16);
    dbg_row(sof, line, 17, g2_stuck[1], 16);
    dbg_row(sof, line, 18, g2_ffst, 32);
    dbg_row(sof, line, 19, g2_pr, 32);
}
static u32 g2chk(u32 *frame, u32 bit, int i) {
    u32 v = REG32(0xa05f688c);
    if (!(v & bit)) {
        g2_spin[i] = 0;
        frame[0] = 1;
        return 0;
    }
    if (++g2_spin[i] >= 3000000u) {
        g2_spin[i] = 0;
        g2_stuck[i]++;
        g2_ffst = v;
        g2_pr = frame[1];
        g2_draw();
        frame[0] = 1;                  /* give up: go on as if the FIFO were empty */
        return 0;
    }
    frame[0] = 0;
    return 0;
}
u32 g2chk0(u32 *frame) { return g2chk(frame, 0x01, 0); }
u32 g2chk4(u32 *frame) { return g2chk(frame, 0x10, 1); }

/* Stand-in for a Shinobi-style G2 DMA start (Ikaruga 0x8c04522c, r4 = descriptor, r5 = flag),
   for boards where the AICA G2 DMA never ends (ADST stays 1). The CPU copies the data (the source
   is read through the cache: the game skips its own cache purge here) and the game's end-of-DMA
   handler (0x8c044cbc: clears the channel, counts, calls the descriptor's callback) runs later
   from TMU2, as the real interrupt would. Not at once: the caller (0x8c04f8de) books the transfer
   in its queue after the start returns, and the callback undoes that booking.
   Descriptor: [0] channel, [1] G2 address, [2] SH4 address, [3] length (bit 31 = end),
   [4] direction, [7] callback, [8] its argument, [11] busy. */
static u32 g2cpu_n, g2cpu_len, g2cpu_dst, g2cpu_done;
static u32 *g2cpu_q[8];
static u32 g2cpu_qh, g2cpu_qt;
static void tmr_arm(void);
static u32 g2cpu_ticks, g2cpu_stage;
static void g2cpu_draw(void);
u32 g2cpu(u32 *desc, u32 flag) {
    (void)flag;
    u32 sr;
    __asm__ volatile("stc sr,%0" : "=r"(sr));
    __asm__ volatile("ldc %0,sr" : : "r"(sr | 0xf0));
    g2cpu_stage = 3;
    u32 ctx = REG32(0x8c0cf2f0);
    u32 chan = desc[0] & 3;
    u32 len = desc[3] & 0x7fffffe0u;
    volatile u32 *g2 = (volatile u32 *)(0xa0000000u | (desc[1] & 0x1fffffffu));
    volatile u32 *sh = (volatile u32 *)(0x80000000u | (desc[2] & 0x1fffffffu));
    for (u32 i = 0; i < len / 4; i++) {
        if ((i & 7) == 0) {
            u32 t = 0;
            while ((REG32(0xa05f688c) & 0x11) && ++t < 100000u) {}
        }
        if (desc[4] & 1) sh[i] = g2[i];
        else g2[i] = sh[i];
    }
    desc[11] = 1;                                  /* busy, as the real start leaves it */
    REG32(ctx + 0xdc + chan * 4) += 1;             /* started */
    g2cpu_q[g2cpu_qt & 7] = desc;
    g2cpu_qt++;
    g2cpu_n++;
    g2cpu_len = desc[3];
    g2cpu_dst = desc[1];
    tmr_arm();
    g2cpu_stage = 4;
    g2cpu_draw();
    __asm__ volatile("ldc %0,sr" : : "r"(sr));
    return 0;
}
/* from tmu2_isr: finish one queued transfer per tick */
/* right column: 20 = started | finished << 16, 21 = last length, 22 = last G2 address,
   23 = stage (1 in the game's end handler, 2 back from it, 3 in g2cpu, 4 back to the game)
   | queued << 8 | TMU2 ticks << 16. Drawn at every step, so a frozen screen shows the last one. */
static void g2cpu_draw(void) {
    if (!(H.flags & DIMM_DIAG)) return;
    u32 sof = REG32(0xa05f8050) & 0x00fffffc;
    u32 size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    dbg_rowx(sof, line, 20, g2cpu_n | g2cpu_done << 16, 32, 340);
    dbg_rowx(sof, line, 21, g2cpu_len, 32, 340);
    dbg_rowx(sof, line, 22, g2cpu_dst, 32, 340);
    dbg_rowx(sof, line, 23, g2cpu_stage | ((g2cpu_qt - g2cpu_qh) & 0xff) << 8 | g2cpu_ticks << 16, 32, 340);
}
static void g2cpu_tick(void) {
    if (!(++g2cpu_ticks & 31)) g2cpu_draw();
    if (g2cpu_qh == g2cpu_qt) return;
    u32 *desc = g2cpu_q[g2cpu_qh & 7];
    g2cpu_qh++;
    g2cpu_done++;
    g2cpu_stage = 1;
    g2cpu_draw();
    ((void (*)(u32 *))0x8c044cbcu)(desc);          /* the game's end-of-DMA handler */
    g2cpu_stage = 2;
    g2cpu_draw();
}

static void apply_patches(void) {
    static void (*const tramp[TRAMPS])(void) = {tramp0, tramp1, tramp2, tramp3};
    static void (*const r4fix[4])(void) = {r4fix0, r4fix1, r4fix2, r4fix3};
    int skip = 0, ntramp = 0, nfix = 0;
    for (int i = 0; i < DIMM_PATCHES && H.patches[i].kind != PATCH_END; i++) {
        const struct dimm_patch *p = &H.patches[i];
        u32 kind = p->kind & 0x7f, always = p->kind & PATCH_ALWAYS;
        if (kind == PATCH_CHECK) {
            skip = *(volatile u32 *)p->addr != p->value;
            continue;
        }
        int t = kind == PATCH_TRAMP ? ntramp++ : 0; /* (fixed per entry, groups skipped or not) */
        int fx = 0;
        if (kind == PATCH_R4FIX) {        /* one stub per target function, in list order */
            for (fx = 0; fx < nfix && r4fix_target[fx] != p->expect; fx++) {}
            if (fx == nfix && nfix < 4) r4fix_target[nfix++] = p->expect;
        }
        if (skip) continue;
        u32 v = p->value == PATCH_HOOK ? (u32)maple_hook
              : p->value == PATCH_G2CHK0 ? (u32)g2chk0
              : p->value == PATCH_G2CHK4 ? (u32)g2chk4
              : p->value == PATCH_G2CPU ? (u32)g2cpu
              : p->value == PATCH_HOOKST ? (u32)maple_hook_mdstar
              : p->value == PATCH_PDMON ? (u32)pd_mon
              : p->value == PATCH_PDPOS ? (u32)pd_pos
              : p->value == PATCH_CEMAPLE ? (u32)ce_maple_isr
              : p->value == PATCH_CETICK ? (u32)ce_tick_isr : p->value;
        if (kind == PATCH_R4FIX) {
            if (fx >= nfix) continue;
            volatile u32 *a = (volatile u32 *)p->addr;
            if (*a != p->expect) continue;
            *a = (u32)r4fix[fx];
        } else if (kind == PATCH_TRAMP) {
            /* (numbered in list order, the same every time) */
            if (t >= TRAMPS) continue;
            tramp_target[t] = p->expect;
            volatile u32 *a = (volatile u32 *)p->addr;
            if (*a != p->expect) continue;
            *a = (u32)tramp[t];
        } else if (kind == PATCH_W16) {
            volatile u16 *a = (volatile u16 *)p->addr;
            if (!always && *a != (u16)p->expect) continue;
            *a = (u16)v;
        } else if (kind == PATCH_W32) {
            volatile u32 *a = (volatile u32 *)p->addr;
            if (!always && *a != p->expect) continue;
            *a = v;
        } else {
            continue;
        }
        __asm__ volatile("ocbwb @%0" : : "r"(p->addr & ~31u) : "memory");
        patches_done++;
    }
}

/* The user break controller stops right after the first instruction of a
   program at one of hook_pc[] (DBR, head.S): the program the game has just
   loaded is all in memory, so patch it before it runs. */
#define BARA  0xff200000u
#define BAMRA 0xff200004u
#define BBRA  0xff200008u
#define BARB  0xff20000cu
#define BAMRB 0xff200010u
#define BBRB  0xff200014u
#define BRCR  0xff200020u


/* The second way in: every GD-ROM syscall checks the list too (a program
   always loads its files right after it starts). For emulators without the
   user break controller (Flycast), and in case the break is missed. */
/* PC sampler without the UBC (DIMM_PCSAMPLE): TMU2 at priority 15, ~250 Hz, through the game's own
   interrupt dispatcher. The Katana IP.BIN puts VBR at 0x8c00f400; its VBR+0x600 code hands every
   interrupt to Shinobi's dispatcher (0x8c043d64 in Ikaruga), which saves everything, masks the
   interrupts (IMASK 15, BL 0) and calls the handler in the slot VBR + 0x200 + (INTEVT - 0x200) / 8:
   TMU2 (INTEVT 0x440) -> VBR + 0x248. SPC and SSR still hold the interrupted PC and SR there.
   Rows (white = 1, MSB first): 16 samples, 17-24 the last 8 PCs (newest first), 25 SSR of the
   newest one. Only interrupted code with IMASK < 15 is seen. */
static u32 pcs_ring[8], pcs_n, pcs_ssr, dmac_fix, br_wait, br_calls, br_last;
void tmu2_isr(void) {
    REG16(0xffd80028) &= (u16)~0x0100u;           /* TCR2.UNF */
    dimm_service();
    g2cpu_tick();
    if (!(H.flags & DIMM_PCSAMPLE)) return;
    u32 spc, ssr;
    __asm__ volatile("stc spc,%0" : "=r"(spc));
    __asm__ volatile("stc ssr,%0" : "=r"(ssr));
    if (box_on) {
        BOX[0x200 + (pcs_n & 15)] = spc;
        BOX[6] = pcs_n + 1;
    }
    pcs_ring[pcs_n & 7] = spc;
    pcs_ssr = ssr;
    pcs_n++;
    /* Interrupt bridge: a normal ASIC event (ISTNRM) unmasked at level 6/4/2 (IRL 9/11/13, INTEVT
       0x320/0x360/0x3a0) that stays pending while the interrupted code runs with a lower IMASK was
       not delivered (seen on the board: "AICA DMA end" pending and unmasked at level 4, the game
       waiting for it). After ~4 samples, call the game's handler for that level ourselves, the way
       the Katana dispatcher would: slot VBR + 0x200 + (INTEVT - 0x200) / 8, with the INTEVT in the
       variable whose address is the literal at VBR + 0x64c (IP.BIN's VBR+0x600 code). */
    {
        u32 ist = REG32(0xa05f6900) & 0x3fffffffu, intevt = 0, prio = 0;
        if (ist & REG32(0xa05f6930)) { intevt = 0x320; prio = 6; }
        else if (ist & REG32(0xa05f6920)) { intevt = 0x360; prio = 4; }
        else if (ist & REG32(0xa05f6910)) { intevt = 0x3a0; prio = 2; }
        if (intevt && ((ssr >> 4) & 15) < prio) {
            if (++br_wait >= 4) {
                br_wait = 0;
                u32 vbr;
                __asm__ volatile("stc vbr,%0" : "=r"(vbr));
                u32 h = REG32(vbr + 0x200 + ((intevt - 0x200) >> 3));
                u32 *ivar = (u32 *)REG32(vbr + 0x64c);
                if (h && ((u32)ivar >> 24) == 0x8c) {
                    u32 old = *ivar;
                    *ivar = intevt;
                    ((void (*)(void))h)();
                    *ivar = old;
                    br_calls++;
                    br_last = intevt;
                }
            }
        } else {
            br_wait = 0;
        }
    }
    if (pcs_n & 15) return;
    u32 sof = REG32(0xa05f8050) & 0x00fffffc;
    u32 size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    dbg_row(sof, line, 16, pcs_n, 16);
    for (u32 i = 0; i < 8; i++) dbg_row(sof, line, 17 + i, pcs_ring[(pcs_n - 1 - i) & 7], 32);
    dbg_row(sof, line, 25, pcs_ssr, 32);
    /* SH4 DMAC: Holly's DMAs from system RAM (G2, PVR channel 2) go through it (DDT). An address error
       or an NMI sets DMAOR.AE / DMAOR.NMIF and stops every transfer until software clears them; a
       Dreamcast game never expects an NMI. Clear them (count in the top half) and show DMAOR. */
    u32 dmaor = REG32(0xffa00040);
    if (dmaor & 6) {
        dmac_fix++;
        REG32(0xffa00040) = (dmaor & ~6u) | 0x8201u;
    }
    dbg_row(sof, line, 31, (dmaor & 0xffff) | dmac_fix << 16, 32);
    /* the AICA G2 DMA channel: 26 = ADST | ADEN << 8 | ADSUSP << 16 | ADTSEL << 24, and bit 28/29/30
       = "AICA DMA end" (bit 15) unmasked at level 2/4/6, bit 31 = that event pending in ISTNRM;
       27 ADSTAR, 28 ADSTAG, 29 ADLEN, 30 ISTNRM */
    u32 b15 = ((REG32(0xa05f6910) >> 15) & 1) << 28 | ((REG32(0xa05f6920) >> 15) & 1) << 29
            | ((REG32(0xa05f6930) >> 15) & 1) << 30 | ((REG32(0xa05f6900) >> 15) & 1) << 31;
    dbg_row(sof, line, 26, (REG32(0xa05f7818) & 0xff) | (REG32(0xa05f7814) & 0xff) << 8
            | (REG32(0xa05f781c) & 0xff) << 16 | (REG32(0xa05f7810) & 0xf) << 24 | b15, 32);
    /* 27 = ICR | IPRA << 16, 28 = ISTNRM, 29 = IML4NRM, 30 = bridged interrupts | last INTEVT << 16 */
    dbg_row(sof, line, 27, REG16(0xffd00000) | (u32)REG16(0xffd00004) << 16, 32);
    dbg_row(sof, line, 28, REG32(0xa05f6900), 32);
    dbg_row(sof, line, 29, REG32(0xa05f6920), 32);
    dbg_row(sof, line, 30, br_calls | br_last << 16, 32);
}
static void pcs_arm(void) {
    if (!(H.flags & DIMM_PCSAMPLE)) return;
    tmr_arm();
}
/* TMU2 interrupt through the game's dispatcher (sampler and g2cpu completions) */
static void tmr_arm(void) {
    u32 vbr;
    __asm__ volatile("stc vbr,%0" : "=r"(vbr));
    if (vbr != 0x8c00f400u) return;                /* the Katana dispatcher is not there yet */
    REG32(vbr + 0x248) = (u32)tmu2_isr;
    REG16(0xffd00004) = (u16)((REG16(0xffd00004) & ~0x00f0u) | 0x00f0u); /* IPRA: TMU2 priority 15 */
    if (!(REG8(0xffd80004) & 4)) {                 /* TSTR: TMU2 not running */
        REG16(0xffd80028) = 0x0024;                /* TCR2: UNIE, Pphi/1024 */
        REG32(0xffd80020) = 195;                   /* TCOR2: ~250 Hz */
        REG32(0xffd80024) = 195;                   /* TCNT2 */
        REG8(0xffd80004) |= 4;
    } else if (!(REG16(0xffd80028) & 0x0020)) {
        REG16(0xffd80028) |= 0x0020;               /* the game may have rewritten TCR2 */
    }
}

static void patch_poll(void) {
    pcs_arm();
    if (H.flags & DIMM_NO_HOOK) return;
    u32 before = patches_done;
    apply_patches();
    if (patches_done != before) {
        dlog(0x504f4c4cu, patches_done - before, patches_done, 0); /* "POLL" */
        icache_inval();
    }
}

/* A program jumping to the next one through a trampoline (head.S): patch
   it before its first instruction, as the user break would. */
u32 tramp_go(u32 t) {
    hook_hits++;
    dlog(0x5452414du, t, tramp_target[t], patches_done); /* "TRAM" */
    apply_patches();
    icache_inval();
    return tramp_target[t];
}

void program_start(u32 spc) {
    hook_hits++;
    dlog(0x50524f47u, spc, hook_hits, patches_done); /* "PROG" */
    REG16(BRCR) &= (u16)~0xc000u;      /* CMFA, CMFB */
    apply_patches();
    icache_inval();
    dlog(0x50415443u, spc, hook_hits, patches_done); /* "PATC" */
}

static void ubc_setup(void) {
    extern void dbr_handler(void), dbr_hook(void);
    if (H.flags & DIMM_SAMPLER) {
        /* every instruction, after it runs: the sampler */
        u32 h = (u32)dbr_handler;
        __asm__ volatile("ldc %0,dbr" : : "r"(h));
        REG32(BARA) = 0;
        *(volatile u8 *)BAMRA = 0x07;     /* all address bits masked, ASID too */
        REG16(BBRA) = 0x0010;             /* instruction access */
        REG16(BRCR) = 0x0401;             /* channel A after execution, via DBR */
        return;
    }
    if (H.flags & (DIMM_NO_HOOK | DIMM_NO_UBC)) return;
    u32 h = (u32)dbr_hook;
    __asm__ volatile("ldc %0,dbr" : : "r"(h));
    REG32(BARA) = H.hook_pc[0];
    *(volatile u8 *)BAMRA = 0x04;         /* all address bits, no ASID */
    REG16(BBRA) = H.hook_pc[0] ? 0x0010 : 0;
    REG32(BARB) = H.hook_pc[1];
    *(volatile u8 *)BAMRB = 0x04;
    REG16(BBRB) = H.hook_pc[1] ? 0x0010 : 0;
    REG16(BRCR) = 0x0441;                 /* A and B after execution, via DBR */
}

/* DMA channel 2 test (DIMM_CH2TEST), run once before the game with the
   loader's frame buffer still on screen: 64 bytes of a known pattern from
   RAM to a texture path, the way Katana programs it, then what arrived in
   VRAM. Three rows per test, from the top:
     status: bit 31 timed out, bit 30 SB_C2DST still 1, bit 29 CHCR2.TE,
             bit 28 ISTNRM ch2-end (bit 19), bits 23-16 DMAOR low byte,
             bits 4-0 words that arrived (of 16)
     ISTERR after the transfer
     first word read back from VRAM
   Tests: A 0x11600000 LMMODE0=0, B 0x13600000 (mirror) LMMODE0=0,
   C 0x11600000 LMMODE0=1 (32-bit path). Then about 15 s to take a photo. */
#define SAR2    0xffa00020u
#define DAR2    0xffa00024u
#define DMATCR2 0xffa00028u
#define CHCR2   0xffa0002cu
#define DMAOR   0xffa00040u
static void ch2_one(u32 dst, u32 lmmode, u32 vram, u32 out[3]) {
    volatile u32 *src = (volatile u32 *)0xadd7e000u;   /* (RES_SCRATCH - 4 KB, uncached) */
    volatile u32 *v = (volatile u32 *)vram;
    for (u32 i = 0; i < 16; i++) {
        src[i] = 0x5a000000u | (dst >> 16 & 0xff) << 16 | lmmode << 8 | i;
        v[i] = 0;
    }
    REG32(0xa05f6808) = 0;                  /* SB_C2DST: stop */
    REG32(CHCR2) = 0;
    REG32(DMAOR) = 0x8201;
    REG32(0xa05f6900) = 1u << 19;           /* ISTNRM: clear ch2 end */
    REG32(0xa05f6908) = 0xffffffffu;        /* ISTERR: clear */
    REG32(0xa05f6884) = lmmode;             /* SB_LMMODE0 */
    REG32(0xa05f6888) = lmmode;             /* SB_LMMODE1 */
    REG32(SAR2) = 0x0dd7e000u;
    REG32(DMATCR2) = 64 / 32;
    REG32(CHCR2) = 0x12c1;
    REG32(0xa05f6800) = dst;                /* SB_C2DSTAT */
    REG32(0xa05f6804) = 64;                 /* SB_C2DLEN */
    REG32(0xa05f6808) = 1;                  /* SB_C2DST: go */
    u32 t = 0;
    while ((REG32(0xa05f6808) & 1) && t < 2000000) t++;
    u32 ok = 0;
    for (u32 i = 0; i < 16; i++) ok += v[i] == src[i];
    out[0] = (t >= 2000000) << 31 | (REG32(0xa05f6808) & 1) << 30 | ((REG32(CHCR2) >> 1) & 1) << 29 |
             ((REG32(0xa05f6900) >> 19) & 1) << 28 | (REG32(DMAOR) & 0xff) << 16 | ok;
    out[1] = REG32(0xa05f6908);
    out[2] = v[0];
    /* put things back: stop, clear, TA reset */
    REG32(0xa05f6808) = 0;
    REG32(CHCR2) = 0;
    REG32(DMAOR) = 0x8201;
    REG32(0xa05f6884) = 0;
    REG32(0xa05f6888) = 0;
    REG32(0xa05f6908) = 0xffffffffu;
    REG32(0xa05f6900) = 1u << 19;
    REG32(0xa05f8008) = 1;                  /* SOFTRESET: TA */
    REG32(0xa05f8008) = 0;
}

static void ch2_test(void) {
    u32 sof = REG32(0xa05f8050) & 0x00fffffc;
    u32 size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    for (u32 i = 0; i < 640 * 480 * 2 / 4; i++) REG32(0xa5000000u + sof + i * 4) = 0;
    u32 r[3];
    /* 64-bit texture path (LMMODE 0) lands in the 64-bit view (0xa4000000) of VRAM, 32-bit path in 0xa5000000 */
    ch2_one(0x11600000u, 0, 0xa4600000u, r);
    dbg_row(sof, line, 0, r[0], 32); dbg_row(sof, line, 1, r[1], 32); dbg_row(sof, line, 2, r[2], 32);
    /* second run of A: ch2_one ends with a TA soft reset, so A1 = TA as the BIOS/loader left it, A2 = TA reset
       (Crazy Taxi for NAOMI uses 0x11000000 with LMMODE0 = 0, so A should work) */
    ch2_one(0x11600000u, 0, 0xa4600000u, r);
    dbg_row(sof, line, 4, r[0], 32); dbg_row(sof, line, 5, r[1], 32); dbg_row(sof, line, 6, r[2], 32);
    ch2_one(0x13600000u, 0, 0xa4600000u, r);
    dbg_row(sof, line, 8, r[0], 32); dbg_row(sof, line, 9, r[1], 32); dbg_row(sof, line, 10, r[2], 32);
    for (u32 n = 0; n < 15; n++) {           /* ~15 s: a countdown row, one tick a second */
        dbg_row(sof, line, 12, 15 - n, 8);
        for (u32 f = 0; f < 60; f++) {        /* vertical blank in, out (SPG_STATUS bit 13) */
            while (!(REG32(0xa05f810c) & 0x2000)) {}
            while (REG32(0xa05f810c) & 0x2000) {}
        }
    }
}

/* NetDIMM read test (DIMM_READTEST), before the game: every sector of the image is read twice
   through the same PIO path the game uses, and compared. A hang freezes the progress row where
   the bus stalls. Rows (white = 1, MSB first): 0 sector number (every 16), 1 reads that differ,
   2 sectors all 0xff or all 0, 3 pass number, 4 / 5 checksum of pass 1 / pass 2 (32 bits). */
static u8 rt_a[2048] __attribute__((aligned(32)));
static u8 rt_b[2048] __attribute__((aligned(32)));
static void read_test(void) {
    u32 sof = REG32(0xa05f8050) & 0x00fffffc;
    u32 size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    if (line < 640 || line > 4096) line = 1280;
    for (u32 i = 0; i < 640 * 480 * 2 / 4; i++) REG32(0xa5000000u + sof + i * 4) = 0;
    u32 bad = 0, flat = 0, sum[2] = {0, 0}, n = 0;
    for (u32 pass = 0; pass < 2; pass++) {
        u32 acc = 0;
        n = 0;
        for (u32 i = 0; i < H.nranges && i < DIMM_RANGES; i++) {
            const struct dimm_range *r = &H.ranges[i];
            for (u32 s = 0; s < r->count; s++, n++) {
                u32 src = H.archive_base + r->offset + s * 2048;
                cart_read(rt_a, src, 2048);
                cart_read(rt_b, src, 2048);
                u32 same = 1, ff = 1, z = 1;
                for (u32 k = 0; k < 2048; k += 4) {
                    u32 a = *(u32 *)(rt_a + k);
                    if (a != *(u32 *)(rt_b + k)) same = 0;
                    if (a != 0xffffffffu) ff = 0;
                    if (a) z = 0;
                    acc = (acc << 1 | acc >> 31) ^ a;
                }
                if (!same) bad++;
                if (ff || z) flat++;
                if (!(n & 15)) {
                    dbg_row(sof, line, 0, n, 16);
                    dbg_row(sof, line, 1, bad, 16);
                    dbg_row(sof, line, 2, flat, 16);
                }
            }
        }
        sum[pass] = acc;
        dbg_row(sof, line, 0, n, 16);
        dbg_row(sof, line, 1, bad, 16);
        dbg_row(sof, line, 2, flat, 16);
        dbg_row(sof, line, 3, pass + 1, 16);
        dbg_row(sof, line, 4 + pass, acc, 32);
    }
    for (u32 t = 0; t < 15; t++) {           /* ~15 s on the screen, then the game starts */
        for (u32 f = 0; f < 60; f++) {
            while (!(REG32(0xa05f810c) & 0x2000)) {}
            while (REG32(0xa05f810c) & 0x2000) {}
        }
    }
}


/* ------------------------------------------------------------------ */
/* DIMM_CONSOLE: a fake dcload for KallistiOS programs. KallistiOS sends its dbglog and stdout to
   dcload when it finds 0xdeadbeef at 0x8c004004, through the function at 0x8c004008; here every
   write is drawn as text (8x16 font) on the frame buffer being shown, wrapping from the bottom
   back to the top. The other dcload calls fail, so /pc never finds anything. */
#include "font8x16.h"
static u32 con_x, con_y;
static void con_char(u32 sof, u32 line, u32 bpp4, u32 col, u32 row, u32 c) {
    if (c < 32 || c > 126) c = '?';
    const unsigned char *g = font8x16[c - 32];
    for (u32 y = 0; y < 16; y++) {
        u32 a = 0xa5000000u + sof + (row * 16 + y) * line;
        for (u32 x = 0; x < 8; x++) {
            u32 on = g[y] & (0x80 >> x);
            if (bpp4) *(volatile u32 *)(a + (col * 8 + x) * 4) = on ? 0x00ffff60u : 0;
            else *(volatile u16 *)(a + (col * 8 + x) * 2) = on ? 0xffecu : 0;
        }
    }
}
static void con_write(const u8 *p, u32 n) {
    u32 ctrl = REG32(0xa05f8044), depth = (ctrl >> 2) & 3;
    u32 bpp4 = depth == 3, bpp = depth == 3 ? 4 : depth == 2 ? 3 : 2;
    u32 sof = REG32(0xa05f8050) & 0x00fffffc, size = REG32(0xa05f805c);
    u32 line = (((size & 0x3ff) + 1) + (((size >> 20) & 0x3ff) - 1)) * 4;
    u32 cols = line >> (bpp4 ? 5 : 4), rows = (((size >> 10) & 0x3ff) + 1) >> 4;
    if (bpp == 3 || cols == 0 || rows == 0) return;          /* (24 bpp: not drawn) */
    if (cols > 100) cols = 100;
    for (u32 i = 0; i < n; i++) {
        u32 c = p[i];
        if (c == '\r') continue;
        if (c == '\n' || con_x >= cols) {
            con_x = 0;
            if (++con_y >= rows) con_y = 0;
            for (u32 x = 0; x < cols; x++) con_char(sof, line, bpp4, x, con_y, ' ');
            if (c == '\n') continue;
        }
        con_char(sof, line, bpp4, con_x++, con_y, c);
    }
}
s32 dcl_syscall(u32 cmd, u32 a, u32 b, u32 c) {
    (void)c;
    switch (cmd) {
    case 1: /* WRITE */
        if (a == 1 || a == 2) { con_write((const u8 *)b, c); return (s32)c; }
        return -1;
    case 11: /* TIME */
        return 0;
    case 16: /* OPENDIR */
    case 18: /* READDIR */
        return 0;
    default:  /* ASSIGNWRKMEM (-1 = "dcload-ip"), OPEN, STAT...: fail */
        return -1;
    }
}

void boot(const struct dimm_header *h) {
    mcpy(&H, h, sizeof H);
    vga_save();                 /* the loader's 31 kHz timings (DIMM_DIAG) */
    if (H.flags & DIMM_READTEST) read_test();
    if (H.flags & DIMM_CH2TEST) ch2_test();
    gd_reset_state();
    log_pos = 0;

    /* The BIOS area: 0xff, the syscall vectors, the GD-ROM entry */
    mset((void *)0x8c000000, 0xff, 0x8000);
    REG32(0x8c0000b0) = (u32)sys_syscall;
    REG32(0x8c0000b4) = (u32)font_stub;
    REG32(0x8c0000b8) = (u32)flash_syscall;
    REG32(0x8c0000bc) = (u32)gd_syscall;
    REG32(0x8c0000e0) = (u32)misc_syscall;
    if (H.flags & DIMM_VMU) {
        vmu_format();                                 /* (the loader has put the image's card there, if any) */
        u32 from_image = VMU_INFO[2] == 0x494d4731u;  /* "1GMI": left by the loader */
        for (u32 i = 0; i < 16 + 256; i++) VMU_INFO[i] = 0;
        VMU_INFO[2] = from_image;
        VMU_INFO[0] = VMU_INFO_MAGIC;
    }
    box_on = (H.flags & DIMM_BLACKBOX) != 0;
    if (box_on) {
        for (u32 i = 0; i < 0x600; i++) BOX[i] = 0;
        BOX[0] = 0x21584f42u;
    }
    if (H.flags & DIMM_CONSOLE) {
        REG32(0x8c004004) = 0xdeadbeefu;
        REG32(0x8c004008) = (u32)dcl_syscall;
    }
    REG16(0x8c0010f0) = 0xd001; /* mov.l @(4,pc),r0 */
    REG16(0x8c0010f2) = 0x402b; /* jmp @r0 */
    REG16(0x8c0010f4) = 0x0009;
    REG16(0x8c0010f6) = 0x0009;
    REG32(0x8c0010f8) = (u32)gd_syscall;

    /* An endless loop for the sound CPU until the game loads its driver */
    REG32(0xa0800000) = 0xeafffffe;

    /* The video cable type the Dreamcast BIOS leaves in the AICA register 0x2c00 (bits 9:8; bit 0
       is the ARM reset). Ikaruga, and Windows CE (IP.BIN, DDHAL.DLL, 0WINCEOS.BIN) read it there.
       On the NAOMI it reads 3 (composite, 15 kHz); 0 = VGA. */
    {
        u32 t = 0;
        while ((REG32(0xa05f688c) & 0x11) && ++t < 100000u) {}
        REG32(0xa0702c00) = REG32(0xa0702c00) & ~0x300u;
    }

    /* The game's RAM cleared, as Flycast starts it. On the board it holds what the loader and earlier games left,
       and a game that reads its work RAM before writing it takes that for data: Super Street Fighter II X (the
       English translation) read a table index of 0xbbbb from 0x8c600380 and stopped on an address error right
       after the SEGA logo (black box, 2026-11-12). Up to the resident part, line by line through the cache, each
       line then purged (written back and dropped) so that no line the loader left dirty is written over it later. */
    for (u32 *p = (u32 *)0x8c008000u; p < (u32 *)RES_BASE; p += 8) {
        p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0; p[4] = 0; p[5] = 0; p[6] = 0; p[7] = 0;
        __asm__ volatile("ocbp @%0" : : "r"(p) : "memory");
    }

    if (H.read_chunk) read_chunk = H.read_chunk;

    /* IP.BIN and 1ST_READ.BIN */
    read_sectors(0x8c008000, H.ip_fad, 16, 0);
    boot_sectors = (H.boot_size + 2047) >> 11;
    read_sectors(0x8c010000, H.boot_fad, boot_sectors, 0);
    if (H.flags & DIMM_WINCE) read_sectors(0x8ce01000, H.boot_fad - 1, 1, 0);
    apply_patches();

    /* system id for SYSINFO (0x8c000068) */
    sys_syscall(0, 0, 0, 0);

    /* hardware as the BIOS leaves it */
    if (!(H.flags & DIMM_NOBIOSHW)) {
        REG32(0xa070289c) = 0x48;      /* AICA SCIEB */
        REG32(0xa07028a8) = 0x18;      /* SCILV0 */
        REG32(0xa07028ac) = 0x50;      /* SCILV1 */
        REG32(0xa07028b0) = 0x08;      /* SCILV2 */
        REG32(0xffa00040) = 0x8201;    /* DMAC DMAOR */
        /* PCTRA (SH4 port A control) is NOT written any more: the Dreamcast BIOS value 0x000a03f0 leaves the
           NAOMI 2's TA dead (TA_LIST_INIT ignored, no polygons, no render; pvrtest_np vs _nopctra, 2026-11-08).
           DIMM_NOPCTRA (0x2000) now means the opposite: write it, for tests. */
        if (H.flags & DIMM_NOPCTRA) REG32(0xff80002c) = 0x000a03f0; /* PCTRA */
    }

    /* flush everything we wrote to the program area (enter_game then
       invalidates the instruction cache) */
    for (u32 a = 0x8c000000; a < 0x8c010000 + boot_sectors * 2048; a += 32)
        __asm__ volatile("ocbwb @%0" : : "r"(a) : "memory");
    /* and our own data: the IP.BIN bootstrap invalidates the operand cache
       (CCR.OCI), which would drop anything of ours still only in it */
    for (u32 a = RES_BASE; a < RES_FLASH + 0x20000; a += 32)
        __asm__ volatile("ocbwb @%0" : : "r"(a) : "memory");

    ubc_setup();
    enter_game((H.flags & DIMM_NOIPBOOT) ? 0xac010000 : 0xac008300, 0x8d000000);
}
