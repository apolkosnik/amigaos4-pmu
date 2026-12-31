/* The clock of a Power Mac G5, kept by the SMU: command 8e. As the machine's
 * own Open Firmware uses it: 81 reads, 80 and the same seven bytes write:
 * second, minute, hour, day of the week, day, month, year - 2000, in BCD.
 * On top of smu.h; times here are seconds since 1 January 1904, as the PMU
 * of the other machines counts. */
#ifndef SMU_TIME_H
#define SMU_TIME_H

#define SMU_RTC       0x8e

static int smu_bcd(uint8 v) { return (v >> 4) * 10 + (v & 15); }
static uint8 smu_to_bcd(int v) { return (uint8)(v / 10 << 4 | v % 10); }

/* days from 1 January 1904 to the first of a month of 2000 to 2099 */
static unsigned smu_days(int year, int month)
{
    static const uint8 length[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    unsigned days = 35064 + (unsigned)(year - 2000) * 365 + (unsigned)(year - 2000 + 3) / 4;  /* 35064 = 1 January 2000 */
    int m;

    for (m = 1; m < month; m++)
        days += length[m - 1] + (m == 2 && !(year & 3));
    return days;
}

/* SMU_REFUSED also for an answer that is not a time */
static int smu_read_time(uint8 *block, unsigned *seconds, uint8 *raw)
{
    uint8 r[32], ask = 0x81;
    int e, len = 0, i, v[7];

    if ((e = smu_do(block, SMU_RTC, &ask, 1, r, &len)))
        return e;
    for (i = 0; i < 7; i++) {
        raw[i] = r[i];
        v[i] = smu_bcd(r[i]);
        if (i != 3 && ((r[i] & 15) > 9 || (r[i] >> 4) > 9))
            return SMU_REFUSED;
    }
    if (len < 7 || v[0] > 59 || v[1] > 59 || v[2] > 23 || v[4] < 1 || v[5] < 1 || v[5] > 12 ||
        smu_days(2000 + v[6], v[5]) + (unsigned)v[4] > (v[5] == 12 ? smu_days(2000 + v[6], 12) + 31 : smu_days(2000 + v[6], v[5] + 1)))
        return SMU_REFUSED;
    if (v[6] >= 40)                         /* the count of seconds ends in 2040 */
        return SMU_REFUSED;
    *seconds = (smu_days(2000 + v[6], v[5]) + (unsigned)v[4] - 1) * 86400u + (unsigned)(v[2] * 3600 + v[1] * 60 + v[0]);
    return SMU_OK;
}

/* command 0x80 sets the clock, 0x00 the time at which the machine switches itself on;
 * the day of the week goes on from the one the clock has now, whatever it counts from */
static int smu_write_at(uint8 *block, uint8 command, unsigned seconds)
{
    uint8 c[8], raw[7];
    unsigned days = seconds / 86400, rest = seconds % 86400, now;
    int e, year = 2000, month = 1, week = 0;

    if (days < 35064)
        return SMU_REFUSED;
    e = smu_read_time(block, &now, raw);
    if (e == SMU_BUSY || e == SMU_TIMEOUT)
        return e;
    if (!e)                                 /* keeps the clock's own way of counting: 0-6 or 1-7 */
        week = raw[3] + (int)((days + 7 * 10000 - now / 86400) % 7);
    else
        week = (int)((days + 5) % 7);       /* Sunday = 0 */
    week = week > 7 || (week == 7 && !e && raw[3] == 0) ? week - 7 : week;
    while (smu_days(year + 1, 1) <= days)
        year++;
    while (month < 12 && smu_days(year, month + 1) <= days)
        month++;
    c[0] = command;
    c[1] = smu_to_bcd((int)(rest % 60));
    c[2] = smu_to_bcd((int)(rest / 60 % 60));
    c[3] = smu_to_bcd((int)(rest / 3600));
    c[4] = (uint8)week;
    c[5] = smu_to_bcd((int)(days - smu_days(year, month)) + 1);
    c[6] = smu_to_bcd(month);
    c[7] = smu_to_bcd(year - 2000);
    return smu_do(block, SMU_RTC, c, 8, 0, 0);
}
static int smu_write_time(uint8 *block, unsigned seconds) { return smu_write_at(block, 0x80, seconds); }

/* The timer, as the firmware's own "restart-after-sec" uses it before it switches off:
 * 00 and a date sets it, 01 reads it, 02 switches it off. */
static int smu_set_timer(uint8 *block, unsigned from_now)
{
    uint8 raw[7];
    unsigned now;
    int e = smu_read_time(block, &now, raw);

    return e ? e : smu_write_at(block, 0x00, now + from_now);
}
static int smu_get_timer(uint8 *block, uint8 *raw, int *length)
{
    uint8 r[32], ask = 0x01;
    int e, i;

    *length = 0;
    e = smu_do(block, SMU_RTC, &ask, 1, r, length);
    for (i = 0; !e && i < 7; i++)
        raw[i] = r[i];
    return e;
}
static int smu_no_timer(uint8 *block)
{
    uint8 off = 0x02;

    return smu_do(block, SMU_RTC, &off, 1, 0, 0);
}
#endif
