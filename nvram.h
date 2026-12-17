/* Startup-chime volume in the NVRAM of a New World Mac.
 *
 * The NVRAM is not in the PMU: it is two 8 KB images in the boot flash
 * (firmware node "nvram": reg fff04000, compatible amd-0137 and
 * nvram,flash, as Open Firmware prints it on a Mac mini G4).  The image
 * with the higher generation is current.  A write builds the next
 * generation in memory, erases the OLDER image and programs it, so the
 * image the firmware is using is never touched.
 *
 * The flash command sequences and the update order follow Linux
 * arch/powerpc/platforms/powermac/nvram.c.  The volume byte (parameter
 * RAM byte 8, low three bits) was found by comparing the NVRAM before
 * and after a volume change in Mac OS X.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define NV_BASE   0xfff04000u
#define NV_SIZE   0x2000u
#define NV_SYNC() __asm__ volatile ("eieio; sync")
#define NV_TB_PER_MS 16000u   /* at or under any G4 timebase rate; only for timeouts */

static uint32 nv_tb(void) { uint32 t; __asm__ volatile ("mftb %0" : "=r"(t)); return t; }
static void nv_pause(void) { uint32 t = nv_tb(); while (nv_tb() - t < 200) ; }

static uint32 nv_adler(const uint8 *p, uint32 n)
{
    uint32 lo = 1, hi = 0, i;
    for (i = 0; i < n; i++) { lo = (lo + p[i]) % 65521; hi = (hi + lo) % 65521; }
    return hi << 16 | lo;
}
static uint8 nv_hdrsum(const uint8 *h)      /* header bytes 0 and 2..15 */
{
    uint32 s = h[0], i;
    for (i = 2; i < 16; i++) { s += h[i]; if (s > 0xff) s = (s & 0xff) + 1; }
    return (uint8)s;
}
static uint32 nv_be32(const uint8 *p) { return (uint32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void nv_put32(uint8 *p, uint32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static int nv_valid(const uint8 *p)
{
    return p[0] == 0x5a && nv_hdrsum(p) == p[1] && nv_adler(p + 0x14, NV_SIZE - 0x14) == nv_be32(p + 0x10);
}
/* offset of the parameter RAM inside an image, or 0 */
static uint32 nv_xpram(const uint8 *p)
{
    static const char name[] = "APL,MacOS75";
    uint32 off = 0, i;
    while (off + 16 <= NV_SIZE) {
        uint32 len = ((uint32)p[off + 2] << 8 | p[off + 3]) * 16;
        if (!len) break;
        for (i = 0; i < 11 && p[off + 4 + i] == (uint8)name[i]; i++) ;
        if (p[off] == 0xa0 && i == 11 && len >= 0x110 && off + len <= NV_SIZE) return off + 0x10;
        off += len;
    }
    return 0;
}
/* the chip answers its identity; it is back in read mode on return */
static int nv_is_amd0137(volatile uint8 *base)
{
    uint8 m, d;
    base[0x555] = 0xaa; NV_SYNC(); nv_pause();
    base[0x2aa] = 0x55; NV_SYNC(); nv_pause();
    base[0x555] = 0x90; NV_SYNC(); nv_pause();
    m = base[0]; d = base[1];
    base[0] = 0xf0; NV_SYNC(); nv_pause();
    return m == 0x01 && d == 0x37;
}
static int nv_wait(volatile uint8 *base, uint32 ms)
{
    uint32 t0 = nv_tb();
    for (;;) {
        uint8 a = base[0], b = base[0];
        if (!(a ^ b)) return 1;
        if (nv_tb() - t0 > ms * NV_TB_PER_MS) return 0;
    }
}
static int nv_erase(volatile uint8 *base)
{
    uint32 i; int ok;
    base[0x555] = 0xaa; NV_SYNC(); nv_pause();
    base[0x2aa] = 0x55; NV_SYNC(); nv_pause();
    base[0x555] = 0x80; NV_SYNC(); nv_pause();
    base[0x555] = 0xaa; NV_SYNC(); nv_pause();
    base[0x2aa] = 0x55; NV_SYNC(); nv_pause();
    base[0]     = 0x30; NV_SYNC(); nv_pause();
    ok = nv_wait(base, 15000);
    base[0] = 0xf0; NV_SYNC(); nv_pause();
    if (!ok) return 0;
    for (i = 0; i < NV_SIZE; i++) if (base[i] != 0xff) return 0;
    return 1;
}
static int nv_program(volatile uint8 *base, const uint8 *d)
{
    uint32 i; int ok = 1;
    for (i = 0; i < NV_SIZE && ok; i++) {
        base[0x555] = 0xaa; NV_SYNC(); nv_pause();
        base[0x2aa] = 0x55; NV_SYNC(); nv_pause();
        base[0x555] = 0xa0; NV_SYNC(); nv_pause();
        base[i] = d[i]; NV_SYNC();
        ok = nv_wait(base, 50);
    }
    base[0] = 0xf0; NV_SYNC(); nv_pause();
    if (!ok) return 0;
    for (i = 0; i < NV_SIZE; i++) if (base[i] != d[i]) return 0;
    return 1;
}

/* set < 0: show only.  dry: build and check the new image, write nothing. */
static int chime_cmd(int32 set, int dry)
{
    volatile uint8 *nv = (volatile uint8 *)NV_BASE;
    static uint8 img[2][NV_SIZE], out[NV_SIZE];
    uint32 i, b, cur, xp, diff;
    int v[2], ok;

    if (set > 7) { IDOS->Printf("PMU: SETCHIME takes 0 to 7\n"); return RETURN_ERROR; }
    for (b = 0; b < 2; b++) {
        for (i = 0; i < NV_SIZE; i++) img[b][i] = nv[b * NV_SIZE + i];
        v[b] = nv_valid(img[b]);
    }
    if (!v[0] && !v[1]) { IDOS->Printf("PMU: no valid NVRAM image found; nothing done\n"); return RETURN_FAIL; }
    cur = (v[1] && (!v[0] || nv_be32(img[1] + 0x14) > nv_be32(img[0] + 0x14))) ? 1 : 0;
    if (!(xp = nv_xpram(img[cur]))) { IDOS->Printf("PMU: no parameter RAM in the NVRAM; nothing done\n"); return RETURN_FAIL; }
    IDOS->Printf("startup chime volume: %ld of 7 (NVRAM image %ld, generation %ld)\n",
                 (LONG)(img[cur][xp + 8] & 7), (LONG)cur, (LONG)nv_be32(img[cur] + 0x14));
    if (set < 0) return RETURN_OK;
    if ((img[cur][xp + 8] & 7) == set) { IDOS->Printf("already %ld; nothing written\n", (LONG)set); return RETURN_OK; }

    for (i = 0; i < NV_SIZE; i++) out[i] = img[cur][i];
    out[xp + 8] = (out[xp + 8] & ~7) | (uint8)set;
    nv_put32(out + 0x14, nv_be32(out + 0x14) + 1);
    out[1] = nv_hdrsum(out);
    nv_put32(out + 0x10, nv_adler(out + 0x14, NV_SIZE - 0x14));
    for (i = 0, diff = 0; i < NV_SIZE; i++) if (out[i] != img[cur][i]) diff++;
    if (!nv_valid(out) || nv_xpram(out) != xp || diff > 9) { IDOS->Printf("PMU: the new image failed its own check; nothing written\n"); return RETURN_FAIL; }
    b = cur ^ 1;
    if (dry) {
        IDOS->Printf("dry run: generation %ld, %ld bytes changed, checks pass; would erase and program image %ld; nothing written\n",
                     (LONG)nv_be32(out + 0x14), (LONG)diff, (LONG)b);
        return RETURN_OK;
    }
    IExec->Forbid();
    ok = nv_is_amd0137(nv + b * NV_SIZE) ? 1 : 0;
    if (ok && nv_erase(nv + b * NV_SIZE)) ok = 2;
    if (ok == 2 && nv_program(nv + b * NV_SIZE, out)) ok = 3;
    IExec->Permit();
    if (ok == 0) { IDOS->Printf("PMU: the flash chip is not the AMD part this code knows; nothing written\n"); return RETURN_FAIL; }
    if (ok < 3) {
        IDOS->Printf("PMU: %s NVRAM image %ld failed; image %ld is untouched and still current\n",
                     ok == 1 ? "erasing" : "programming", (LONG)b, (LONG)cur);
        return RETURN_FAIL;
    }
    IDOS->Printf("written and read back: startup chime volume %ld (NVRAM image %ld, generation %ld)\n",
                 (LONG)set, (LONG)b, (LONG)nv_be32(out + 0x14));
    return RETURN_OK;
}
