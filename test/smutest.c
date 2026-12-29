/* make test: the SMU protocol against a simulated SMU */
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char uint8;
static int busy, dead, old, rings; static uint8 last[64], want[9]; static int asked, waits, stuck;
static struct { uint8 id, loc; int min, max, un, now, set; } fan[3] = {
    { 0, 0x31, 300, 4000, 4000, 1010, 1000 }, { 3, 0x40, 1000, 3000, 3000, 1515, 1500 }, { 8, 0x10, 1100, 3300, 3300, 2020, 2000 } };
static void w(uint8 *p, int v) { p[0] = v >> 8; p[1] = v; }
static void le(uint8 *p, int v) { p[1] = v >> 8; p[0] = v; }
static void answer(uint8 *b)
{
    uint8 c = b[0], *d = b + 2, q = d[0]; int i, id = d[1];
    rings++; memcpy(last, b, 64); if (dead) return;
    b[0] = ~c; b[1] = 0;
    if (c == 0xdc) { d[0] = 0x21; b[1] = 1; return; }
    if (c == 0x9a && b[1 + 0] == 0 && last[1] == 9) { asked = 1; waits = 3; memcpy(want, last + 2, 9); d[0] = 0; b[1] = 1; return; }
    if (c == 0x9a) { b[1] = 1; if (!asked) { d[0] = 0xfb; return; } if (waits-- > 0) { d[0] = 0xfe; return; } d[0] = 1; d[1] = 0x2d; d[2] = 0x80; b[1] = 1 + want[8]; asked = 0; return; }
    if (c == 0xaa) { b[1] = 1; return; }
    if (c != 0x4a) { b[0] = 0xff; return; }
    if (q >= 0x30 && old) { b[0] = 0xfe; return; }
    if (q == 0x33) {
        for (i = 0; i < 3 && fan[i].id < id; i++) ;
        memset(d, 0, 14); b[1] = 14; if (i == 3) { d[2] = 0xff; return; }
        d[0] = 0x33; d[1] = fan[i].id + 1; d[2] = fan[i].id; d[3] = fan[i].loc; le(d + 4, fan[i].min); le(d + 6, fan[i].max); le(d + 8, fan[i].un);
    } else if (q == 0x30) {
        for (i = 0; i < 3; i++) if (fan[i].id == id && b[0] && !stuck) fan[i].set = d[2] << 8 | d[3];
        b[1] = 1;
    } else if (q == 0x31 || q == 0x32) {
        for (i = 0; i < 3; i++) if (fan[i].id == id) { w(d, q == 0x31 ? fan[i].now : fan[i].set); b[1] = 2; }
    } else if (q == 1 || q == 2) { memset(d, 0, 13); d[0] = 0x05; w(d + 1, q == 1 ? 1111 : 1100); w(d + 5, q == 1 ? 2222 : 2200); b[1] = 13; }
}
#define SMU_READY() (!busy)
#define SMU_RING(b) answer(b)
#define SMU_WAIT(b) (!dead)
#define SMU_PAUSE() (void)0
#include "../smu.h"
int main(void)
{
    uint8 b[64]; struct smu_fan f[12]; int e, n;
    n = smu_fans(b, f, 12, &e); assert(n == 3 && !e && f[2].id == 8 && f[2].max == 3300 && f[2].now == 2020 && f[1].set == 1500 && f[0].unmanaged == 4000);
    old = 1; n = smu_fans(b, f, 12, &e); assert(n == 2 && !e && f[1].id == 2 && f[1].now == 2222 && f[1].set == 2200); old = 0;
    assert(!smu_power(b, 0) && last[0] == 0xaa && last[1] == 8 && !memcmp(last + 2, "RESTART", 8));
    assert(!smu_power(b, 1) && last[1] == 9 && !memcmp(last + 2, "SHUTDOWN", 9));
    { uint8 v[2]; int s; static const uint8 h[9] = { 0x0b, 2, 0xb0, 1, 0x34, 0, 0, 0xb1, 2 };
      assert(!smu_i2c_read(b, 0x0b, 0xb0, 0x34, v, 2) && v[0] == 0x2d && v[1] == 0x80 && !memcmp(want, h, 9));
      assert(!smu_switches(b, &s) && s == 0x21); }
    assert(!smu_set_fan(b, 8, 2345) && fan[2].set == 2345);
    stuck = 1; assert(smu_set_fan(b, 8, 3000) == SMU_REFUSED); stuck = 0;
    rings = 0; busy = 1; assert(smu_power(b, 1) == SMU_BUSY && !rings); n = smu_fans(b, f, 12, &e); assert(!n && e == SMU_BUSY && !rings); busy = 0;
    dead = 1; assert(smu_power(b, 1) == SMU_TIMEOUT); n = smu_fans(b, f, 12, &e); assert(!n && e == SMU_TIMEOUT);
    printf("smu: all tests passed\n"); return 0;
}
