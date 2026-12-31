/* Startup-chime volume and Open Firmware variables in the NVRAM of a
 * New World Mac.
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
/* where the two images are seen: on a G4 at their own address; a Power
 * Mac G5's kernel doesn't map them, so nv_open() does it for the time */
static volatile uint8 *nv_at = (volatile uint8 *)NV_BASE;
#define NV_SYNC() __asm__ volatile ("eieio; sync")
#define NV_TB_PER_MS 16000u   /* at or under any G4 timebase rate (a G5 has 33 MHz); only for timeouts */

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

static uint8 nv_img[2][NV_SIZE], nv_out[NV_SIZE];

/* read both images; return the current one, or -1 */
static int nv_load(void)
{
    volatile uint8 *nv = nv_at;
    uint32 i, b;
    int v[2];
    for (b = 0; b < 2; b++) {
        for (i = 0; i < NV_SIZE; i++) nv_img[b][i] = nv[b * NV_SIZE + i];
        v[b] = nv_valid(nv_img[b]);
    }
    if (!v[0] && !v[1]) { IDOS->Printf("PMU: no valid NVRAM image found; nothing done\n"); return -1; }
    return (v[1] && (!v[0] || nv_be32(nv_img[1] + 0x14) > nv_be32(nv_img[0] + 0x14))) ? 1 : 0;
}
/* nv_out holds image cur with its content changed: give it the next
 * generation and its checksums */
static void nv_seal(void)
{
    nv_put32(nv_out + 0x14, nv_be32(nv_out + 0x14) + 1);
    nv_out[1] = nv_hdrsum(nv_out);
    nv_put32(nv_out + 0x10, nv_adler(nv_out + 0x14, NV_SIZE - 0x14));
}
/* write nv_out into the image that is not cur; the caller has checked it */
static int nv_commit(int cur, int dry, uint32 diff)
{
    volatile uint8 *nv = nv_at;
    uint32 b = cur ^ 1;
    int ok;
    if (dry) {
        IDOS->Printf("dry run: generation %ld, %ld bytes changed, checks pass; would erase and program image %ld; nothing written\n",
                     (LONG)nv_be32(nv_out + 0x14), (LONG)diff, (LONG)b);
        return RETURN_OK;
    }
    IExec->Forbid();
    ok = nv_is_amd0137(nv + b * NV_SIZE) ? 1 : 0;
    if (ok && nv_erase(nv + b * NV_SIZE)) ok = 2;
    if (ok == 2 && nv_program(nv + b * NV_SIZE, nv_out)) ok = 3;
    IExec->Permit();
    if (ok == 0) { IDOS->Printf("PMU: the flash chip is not the AMD part this code knows; nothing written\n"); return RETURN_FAIL; }
    if (ok < 3) {
        IDOS->Printf("PMU: %s NVRAM image %ld failed; image %ld is untouched and still current\n",
                     ok == 1 ? "erasing" : "programming", (LONG)b, (LONG)cur);
        return RETURN_FAIL;
    }
    IDOS->Printf("written and read back: NVRAM image %ld, generation %ld\n", (LONG)b, (LONG)nv_be32(nv_out + 0x14));
    return RETURN_OK;
}

/* set < 0: show only.  dry: build and check the new image, write nothing. */
static int chime_cmd(int32 set, int dry)
{
    uint32 i, xp, diff;
    int cur;

    if (set > 7) { IDOS->Printf("PMU: SETCHIME takes 0 to 7\n"); return RETURN_ERROR; }
    if ((cur = nv_load()) < 0) return RETURN_FAIL;
    if (!(xp = nv_xpram(nv_img[cur]))) { IDOS->Printf("PMU: no parameter RAM in the NVRAM; nothing done\n"); return RETURN_FAIL; }
    IDOS->Printf("startup chime volume: %ld of 7 (NVRAM image %ld, generation %ld)\n",
                 (LONG)(nv_img[cur][xp + 8] & 7), (LONG)cur, (LONG)nv_be32(nv_img[cur] + 0x14));
    if (set < 0) return RETURN_OK;
    if ((nv_img[cur][xp + 8] & 7) == set) { IDOS->Printf("already %ld; nothing written\n", (LONG)set); return RETURN_OK; }

    for (i = 0; i < NV_SIZE; i++) nv_out[i] = nv_img[cur][i];
    nv_out[xp + 8] = (nv_out[xp + 8] & ~7) | (uint8)set;
    nv_seal();
    for (i = 0, diff = 0; i < NV_SIZE; i++) if (nv_out[i] != nv_img[cur][i]) diff++;
    if (!nv_valid(nv_out) || nv_xpram(nv_out) != xp || diff > 9) { IDOS->Printf("PMU: the new image failed its own check; nothing written\n"); return RETURN_FAIL; }
    return nv_commit(cur, dry, diff);
}

/* Open Firmware variables: the "common" partition (signature 70) holds
 * them as name=value strings, each ending in a zero byte, and an empty
 * string after the last.  Seen in the NVRAM of a Mac mini G4; a
 * variable changed with setenv moves to the end of the list. */
static int nv_common(const uint8 *p, uint32 *start, uint32 *end)
{
    static const char name[] = "common";
    uint32 off = 0, i;
    while (off + 16 <= NV_SIZE) {
        uint32 len = ((uint32)p[off + 2] << 8 | p[off + 3]) * 16;
        if (!len) break;
        for (i = 0; i < 7 && p[off + 4 + i] == (uint8)name[i]; i++) ;
        if (p[off] == 0x70 && i == 7 && len > 16 && off + len <= NV_SIZE) { *start = off + 16; *end = off + len; return 1; }
        off += len;
    }
    return 0;
}
/* offset of the next entry after the one at o, or 0 at the end of the list */
static uint32 nv_next(const uint8 *p, uint32 o, uint32 end)
{
    if (o >= end || !p[o]) return 0;
    while (o < end && p[o]) o++;
    return o < end ? o + 1 : 0;
}
/* does the entry at o have this name?  returns the offset of its value, or 0 */
static uint32 nv_named(const uint8 *p, uint32 o, uint32 end, const char *name)
{
    while (*name && o < end && p[o] == (uint8)*name) { o++; name++; }
    return (!*name && o < end && p[o] == '=') ? o + 1 : 0;
}
static uint32 nv_find(const uint8 *p, uint32 start, uint32 end, const char *name)
{
    uint32 o, v;
    for (o = start; o; o = nv_next(p, o, end))
        if (o < end && p[o] && (v = nv_named(p, o, end, name))) return v;
    return 0;
}
static uint32 nv_count(const uint8 *p, uint32 start, uint32 end)
{
    uint32 o, n = 0;
    for (o = start; o && o < end && p[o]; o = nv_next(p, o, end)) n++;
    return n;
}
/* value: NULL shows the variable (or, with del, removes it).  Only a
 * variable already in the list can be set, to printable text. */
static int ofvar_cmd(const char *name, const char *value, int del, int dry)
{
    uint32 s, e, o, q, w, i, vlen = 0, diff, n0;
    int cur;
    const char *c;

    if ((cur = nv_load()) < 0) return RETURN_FAIL;
    if (!nv_common(nv_img[cur], &s, &e)) { IDOS->Printf("PMU: no common partition in the NVRAM; nothing done\n"); return RETURN_FAIL; }
    if (!(o = nv_find(nv_img[cur], s, e, name))) { IDOS->Printf("PMU: the NVRAM has no Open Firmware variable %s; nothing done\n", name); return RETURN_ERROR; }
    IDOS->Printf("%s=", name);
    for (q = o; q < e && nv_img[cur][q]; q++) IDOS->Printf("%lc", (LONG)nv_img[cur][q]);
    IDOS->Printf("  (NVRAM image %ld, generation %ld)\n", (LONG)cur, (LONG)nv_be32(nv_img[cur] + 0x14));
    if (del && value) { IDOS->Printf("PMU: OFDELETE takes no OFVALUE\n"); return RETURN_ERROR; }
    if (!value && !del) return RETURN_OK;
    if (del) value = "";
    for (c = value; *c; c++, vlen++)
        if ((uint8)*c < 0x20 || (uint8)*c > 0x7e) { IDOS->Printf("PMU: OFVALUE must be printable text\n"); return RETURN_ERROR; }
    if (vlen > 255) { IDOS->Printf("PMU: OFVALUE is too long\n"); return RETURN_ERROR; }
    for (q = o, i = 0; q < e && nv_img[cur][q] && i < vlen && nv_img[cur][q] == (uint8)value[i]; q++, i++) ;
    if (!del && i == vlen && q < e && !nv_img[cur][q]) { IDOS->Printf("already set; nothing written\n"); return RETURN_OK; }

    /* copy the list, the one value replaced, in the same order */
    for (i = 0; i < NV_SIZE; i++) nv_out[i] = nv_img[cur][i];
    for (i = s; i < e; i++) nv_out[i] = 0;
    for (q = s, w = s; q && q < e && nv_img[cur][q]; q = nv_next(nv_img[cur], q, e)) {
        uint32 v = nv_named(nv_img[cur], q, e, name), k;
        if (v && del) continue;
        if (v) {
            for (k = q; k < v; k++) { if (w + 1 >= e) goto full; nv_out[w++] = nv_img[cur][k]; }
            for (k = 0; k < vlen; k++) { if (w + 1 >= e) goto full; nv_out[w++] = (uint8)value[k]; }
        } else {
            for (k = q; k < e && nv_img[cur][k]; k++) { if (w + 1 >= e) goto full; nv_out[w++] = nv_img[cur][k]; }
        }
        if (w + 1 >= e) goto full;
        nv_out[w++] = 0;
    }
    nv_seal();

    /* check: same variables in the same order, only this one different,
     * nothing outside the list changed but the image header */
    n0 = nv_count(nv_img[cur], s, e);
    if (nv_count(nv_out, s, e) != n0 - (del ? 1 : 0)) goto bad;
    for (q = s, w = s; q && w && q < e && nv_img[cur][q]; q = nv_next(nv_img[cur], q, e), w = nv_next(nv_out, w, e)) {
        uint32 k = 0;
        if (del && nv_named(nv_img[cur], q, e, name)) {
            q = nv_next(nv_img[cur], q, e);
            if (!q || q >= e || !nv_img[cur][q]) break;
        }
        if (!del && nv_named(nv_img[cur], q, e, name)) {
            uint32 v = nv_named(nv_out, w, e, name);
            if (!v) goto bad;
            for (k = 0; k < vlen; k++) if (nv_out[v + k] != (uint8)value[k]) goto bad;
            if (nv_out[v + vlen]) goto bad;
        } else {
            while (nv_img[cur][q + k] && nv_img[cur][q + k] == nv_out[w + k]) k++;
            if (nv_img[cur][q + k] || nv_out[w + k]) goto bad;
        }
    }
    for (i = 0; i < NV_SIZE; i++)
        if ((i < s || i >= e) && i != 1 && (i < 0x10 || i >= 0x18) && nv_out[i] != nv_img[cur][i]) goto bad;
    if (!nv_valid(nv_out) || (nv_find(nv_out, s, e, name) == 0) != (del != 0)) goto bad;
    for (i = 0, diff = 0; i < NV_SIZE; i++) if (nv_out[i] != nv_img[cur][i]) diff++;
    if (del) IDOS->Printf("new: %s removed\n", name);
    else IDOS->Printf("new: %s=%s\n", name, value);
    return nv_commit(cur, dry, diff);
full:
    IDOS->Printf("PMU: no room in the common partition; nothing written\n");
    return RETURN_FAIL;
bad:
    IDOS->Printf("PMU: the new image failed its own check; nothing written\n");
    return RETURN_FAIL;
}
