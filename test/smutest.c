/* make test: the SMU protocol against a simulated SMU */
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef unsigned char uint8;
static int busy, dead, old, rings; static uint8 last[64], want[9]; static int asked, waits, stuck;
static uint8 rtc[7] = { 0x59, 0x34, 0x21, 3, 0x29, 0x12, 0x26 };
static uint8 timer[7]; static int light, events = 0x0004;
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
    if (c == 0x8e && d[0] == 0x81 && last[1] == 1) { memcpy(d, rtc, 7); b[1] = 7; return; }
    if (c == 0x8e && d[0] == 0x80 && last[1] == 8) { memcpy(rtc, d + 1, 7); b[1] = 1; return; }
    if (c == 0x8e && d[0] == 0x00 && last[1] == 8) { memcpy(timer, d + 1, 7); b[1] = 1; return; }
    if (c == 0x8e && d[0] == 0x01 && last[1] == 1) { memcpy(d, timer, 7); b[1] = 7; return; }
    if (c == 0x8e && d[0] == 0x02 && last[1] == 1) { memset(timer, 0, 7); b[1] = 1; return; }
    if (c == 0x8e) { assert(0); }
    if (c == 0x8f && d[0] == 7 && last[1] == 1) { d[0] = 3; b[1] = 1; return; }
    if (c == 0x8f && last[1] == 1 && !d[0]) { w(d, events); b[1] = 2; return; }
    if (c == 0x8f && last[1] == 3 && d[0] == 1) { if (!stuck) events |= d[1] << 8 | d[2]; b[1] = 0; return; }
    if (c == 0x8f && last[1] == 3 && d[0] == 2) { events &= ~(d[1] << 8 | d[2]); b[1] = 0; return; }
    if (c == 0xee && last[1] == 3 && d[0] == 4 && !d[1]) { light = d[2]; b[1] = 1; return; }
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
#include "../smu_time.h"
#include <time.h>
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
    { uint8 raw[7]; unsigned s, k; time_t t; struct tm u;             /* against the C library's calendar */
      assert(!smu_read_time(b, &s, raw)); t = (time_t)s - 2082844800; u = *gmtime(&t);
      assert(u.tm_year == 126 && u.tm_mon == 11 && u.tm_mday == 29 && u.tm_hour == 21 && u.tm_min == 34 && u.tm_sec == 59 && u.tm_wday == 2);
      for (t = 946684800; t < 2208988800; t += 86399 * 3 + 7) {
          assert(!smu_write_time(b, (unsigned)(t + 2082844800))); u = *gmtime(&t);
          assert(smu_bcd(rtc[0]) == u.tm_sec && smu_bcd(rtc[1]) == u.tm_min && smu_bcd(rtc[2]) == u.tm_hour && smu_bcd(rtc[4]) == u.tm_mday && smu_bcd(rtc[5]) == u.tm_mon + 1 && smu_bcd(rtc[6]) == u.tm_year - 100);
          assert(rtc[3] == u.tm_wday + 1 && !smu_read_time(b, &s, raw) && s == (unsigned)(t + 2082844800)); }
      for (k = 0; k < 7; k++) { static const uint8 wrong[7][7] = { { 0x60, 0, 0, 1, 1, 1, 0x26 }, { 0, 0x5a, 0, 1, 1, 1, 0x26 }, { 0, 0, 0x24, 1, 1, 1, 0x26 }, { 0, 0, 0, 1, 0, 1, 0x26 }, { 0, 0, 0, 1, 0x29, 2, 0x26 }, { 0, 0, 0, 1, 1, 0x13, 0x26 }, { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff } };
          memcpy(rtc, wrong[k], 7); assert(smu_read_time(b, &s, raw) == SMU_REFUSED); }
      assert(smu_write_time(b, 5) == SMU_REFUSED); }
    { static const uint8 eve[7] = { 0x30, 0x59, 0x23, 5, 0x31, 0x12, 0x26 }, then[7] = { 0x30, 0x04, 0x00, 6, 0x01, 0x01, 0x27 }; uint8 raw[7]; int len, cause;
      memcpy(rtc, eve, 7); assert(!smu_set_timer(b, 300) && !memcmp(timer, then, 7) && !memcmp(rtc, eve, 7));     /* over New Year; the clock stays */
      assert(!smu_get_timer(b, raw, &len) && len == 7 && !memcmp(raw, then, 7) && !smu_no_timer(b) && !timer[4]);
      assert(!smu_cause(b, &cause) && cause == 3 && !smu_light(b, 1) && light == 1 && !smu_light(b, 0) && light == 0); }
    { int ev, n = rings; assert(!smu_autoboot(b, 1, &ev) && ev == 6 && events == 6 && !smu_autoboot(b, 0, &ev) && ev == 4 && events == 4);
      n = rings; assert(!smu_autoboot(b, 0, &ev) && rings == n + 1);                           /* already so: only looked */
      stuck = 1; assert(smu_autoboot(b, 1, &ev) == SMU_REFUSED && events == 4); stuck = 0; }
    rings = 0; busy = 1; assert(smu_power(b, 1) == SMU_BUSY && !rings); n = smu_fans(b, f, 12, &e); assert(!n && e == SMU_BUSY && !rings); busy = 0;
    dead = 1; assert(smu_power(b, 1) == SMU_TIMEOUT); n = smu_fans(b, f, 12, &e); assert(!n && e == SMU_TIMEOUT);
    printf("smu: all tests passed\n"); return 0;
}
