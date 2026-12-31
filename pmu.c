/*
 * PMU - Mac mini G4 and PowerBook G4 power management from the Shell
 * (AmigaOS 4.1).
 *
 * Same polled PMU protocol as the kernel patch (kernel41-port/fbcon/pmu.c,
 * after Linux via-pmu.c): the PMU99 sits behind the VIA at MacIO + 0x16000,
 * bytes go through the VIA shift register with the TREQ/TACK handshake.
 *
 *   PMU                    show the power-up events (same as STATUS)
 *   PMU AUTOBOOT=ON        power on again when AC power returns
 *   PMU AUTOBOOT=OFF       stay off after a power cut
 *   PMU RESTART            flush all volumes, then restart through the PMU
 *   PMU POWEROFF           flush all volumes, then switch off
 *   NOFLUSH                skip the volume flush (RESTART/POWEROFF)
 *   PMU BATTERY            PowerBook: AC adapter and battery state
 *   PMU CLOCK              show the PMU's clock, which keeps running on
 *                          the backup battery, and the system time
 *   PMU SETDATE            set the system time from the PMU's clock (for
 *                          the startup sequence: AmigaOS has no
 *                          battclock.resource on these machines)
 *   PMU SETCLOCK           set the PMU's clock from the system time
 *   UTCOFFSET=n            with CLOCK, SETDATE or SETCLOCK: local time is UTC plus
 *                          n minutes (-300 for New York in winter);
 *                          without it the offset comes from
 *                          timezone.library, the Time Zone preferences
 *   PMU CHIME              show the startup chime volume (in the NVRAM,
 *                          not the PMU: see nvram.h)
 *   PMU SETCHIME=n         set it, 0 to 7; DRYRUN builds and checks the
 *                          new NVRAM image and writes nothing
 *   PMU OFVAR=name         show an Open Firmware variable (NVRAM)
 *   PMU OFVAR=name OFVALUE="text"
 *                          set one that is already there; DRYRUN as above
 *   PMU OFVAR=name OFDELETE
 *                          remove one (a stray name made by a mistyped
 *                          setenv hides the firmware word of that name)
 *
 *   PMU STARTIN=n          switch the machine on in n minutes, if it is off
 *                          then; 0 = never mind
 *
 * Only on a Power Mac G5 (g5.h):
 *   PMU CAUSE              the number the SMU gives for the last shutdown
 *   PMU STARTTIMER         show that time
 *   PMU LIGHT=ON|OFF       the light on the front
 *
 *   PMU RAW "8f 00"        send these bytes (command first; a length byte
 *                          follows it unless NOLEN) and print the reply:
 *                          RLEN n bytes, or a length byte and that many.
 *                          For finding out what a PMU answers; a wrong
 *                          command can switch the machine off.
 *
 * AUTOBOOT is power-up event 0002, the one Linux's via-pmu.c sets for its
 * "server mode". Up to 1.4 this command set event 0004 instead, which the
 * kernel also sets at every boot; a Mac mini G4 with only 0004 stayed off
 * after a power cut, and came back on its own once 0002 was set too.
 * Built without the C library.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <exec/exec.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <expansion/pci.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/expansion.h>
#include <proto/timezone.h>
#include <devices/timer.h>
#include <dos/datetime.h>
#include <libraries/timezone.h>

static const char __attribute__((used)) verstag[] = "$VER: PMU 1.12 (31.12.2026)";

struct ExecIFace *IExec;
struct DOSIFace *IDOS;
struct Library *DOSBase;
struct TimezoneIFace *ITimezone;

#include "pmuio.h"
/* no C library: the compiler may call this for initialisers */
void *memset(void *p, int c, unsigned long n)
{
    uint8 *q = p;
    while (n--)
        *q++ = (uint8)c;
    return p;
}

static int get_events(uint16 *ev)
{
    uint8 d[1] = { PMU_PWR_GET_POWERUP_EVENTS }, r[4];
    if (pmu_var(PMU_POWER_EVENTS, d, 1, r, 4) < 2)
        return 0;
    *ev = (r[0] << 8) | r[1];
    return 1;
}

static int show_status(void)
{
    uint16 ev;
    if (!get_events(&ev)) {
        IDOS->Printf("PMU: no answer from the PMU\n");
        return RETURN_FAIL;
    }
    IDOS->Printf("PMU power-up events %04lx\n", (uint32)ev);
    IDOS->Printf("  power on when AC returns (AUTOBOOT): %s\n",
                 (ev & PMU_PWR_WAKEUP_AC_INSERT) ? "ON" : "OFF");
    return RETURN_OK;
}

static int set_autoboot(int on)
{
    uint16 ev;
    uint8 d[3], r[4];
    if (!get_events(&ev)) {
        IDOS->Printf("PMU: no answer from the PMU\n");
        return RETURN_FAIL;
    }
    d[0] = on ? PMU_PWR_SET_POWERUP_EVENTS : PMU_PWR_CLR_POWERUP_EVENTS;
    d[1] = 0;
    d[2] = PMU_PWR_WAKEUP_AC_INSERT;
    if (pmu_var(PMU_POWER_EVENTS, d, 3, r, 4) < 0) {
        IDOS->Printf("PMU: set failed\n");
        return RETURN_FAIL;
    }
    return show_status();
}

/* Smart battery state, batteries 1 and 2. Reply: byte 0 = format, byte 1
   = flags (1 = AC adapter, 2 = charging, 4 = battery present), then charge, full
   charge, current and voltage: 16-bit fields in format 5, 8-bit in
   formats 3 and 4. Seen on a PowerBook5,7 (PMU version 0x0c): format 5,
   "05 07 01 87 02 a4 02 ec 30 dd" while charging, "05 04 01 86 02 a4
   f7 74 2c 37" on battery (current -2188 mA; the charge then falls by
   about that many mAh per hour); an empty second slot
   answers with flags 03. Command 0x6b, the older battery query, answers
   only 0x55 bytes there. The 8-bit formats are untested. */
static int show_battery(void)
{
    int b, i, n, any = 0;
    for (b = 1; b <= 2; b++) {
        uint8 d[1], r[16];
        int32 charge, full, cur, volt;
        d[0] = (uint8)b;
        n = pmu_var(PMU_SMART_BATTERY_STATE, d, 1, r, 16);
        if (n < 0) {
            IDOS->Printf("battery %ld: no answer from the PMU\n", (int32)b);
            continue;
        }
        any = 1;
        IDOS->Printf("battery %ld: reply", (int32)b);
        for (i = 0; i < n && i < 16; i++)
            IDOS->Printf(" %02lx", (uint32)r[i]);
        IDOS->Printf("\n");
        if (n < 2)
            continue;
        IDOS->Printf("  AC adapter: %s\n", (r[1] & 0x01) ? "connected" : "not connected");
        if (!(r[1] & 0x04)) {
            IDOS->Printf("  no battery\n");
            continue;
        }
        if (r[0] == 5 && n >= 10) {
            charge = (r[2] << 8) | r[3];
            full = (r[4] << 8) | r[5];
            cur = (int16)((r[6] << 8) | r[7]);
            volt = (r[8] << 8) | r[9];
        } else if ((r[0] == 3 || r[0] == 4) && n >= 6) {
            charge = r[2];
            full = r[3];
            cur = (int8)r[4];
            volt = r[5];
        } else {
            IDOS->Printf("  unknown reply format %ld\n", (int32)r[0]);
            continue;
        }
        IDOS->Printf("  charge %ld of %ld mAh", charge, full);
        if (full > 0)
            IDOS->Printf(" (%ld%%)", charge * 100 / full);
        IDOS->Printf(", current %ld mA, voltage %ld mV\n", cur, volt);
        /* the current lags a change of the adapter by about 10 s, so
           the flags decide and the estimate waits for a matching sign */
        if (!(r[1] & 0x01)) {
            IDOS->Printf("  on battery");
            if (cur < 0)
                IDOS->Printf(": about %ld minutes left", charge * 60 / -cur);
            IDOS->Printf("\n");
        } else if ((r[1] & 0x02) && cur > 0 && full > charge)
            IDOS->Printf("  charging: about %ld minutes to full\n", (full - charge) * 60 / cur);
        else
            IDOS->Printf("  not charging\n");
    }
    return any ? RETURN_OK : RETURN_FAIL;
}

/* The PMU's clock: command 0x38 takes no length byte and answers four
   bytes, seconds since 1 January 1904. Mac OS X keeps it in UTC: read on
   a Mac mini G4 that had last run Mac OS X 10.5, it was 2 s from the UTC
   of a machine set by NTP. (Mac OS 9 kept local time in it.) */
#define PMU_READ_RTC    0x38
#define PMU_SET_RTC     0x30            /* four bytes follow, no length byte, no reply */
#define MAC_TO_AMIGA    2335305600u     /* 1904-01-01 to 1978-01-01, seconds */
#define MAC_2020        3660681600u     /* 2020-01-01 */

static uint8 *g5_block;             /* on a Power Mac G5: the SMU has the clock */
static int g5_read_rtc(uint32 *secs), g5_write_rtc(uint32 secs);

static int read_rtc(uint32 *secs)
{
    if (g5_block)
        return g5_read_rtc(secs);
    {
    uint8 r[4], ier;
    int i = 0;
    IExec->Disable();
    ier = pmu_setup();
    if (send_byte(PMU_READ_RTC))
        for (; i < 4 && recv_byte(&r[i]); i++)
            ;
    pmu_done(ier);
    IExec->Enable();
    if (i != 4)
        return 0;
    *secs = (uint32)r[0] << 24 | (uint32)r[1] << 16 | (uint32)r[2] << 8 | r[3];
    return 1;
    }
}

/* The start timer of a G4 Mac, as the mini's own firmware uses it in its
 * "shutdowntimer": 8e, 00 and the PMU's clock at which it switches the machine
 * on; 8e, 02 cancels it. By the raw clock, so it needn't be right. */
#define PMU_START_TIMER 0x8e
static int g4_timer(int32 minutes)
{
    uint32 at = 0;
    uint8 d[5], r[4];

    if (minutes > 0) {
        if (!read_rtc(&at)) {
            IDOS->Printf("PMU: no answer from the PMU\n");
            return RETURN_FAIL;
        }
        at += (uint32)minutes * 60;
    }
    d[0] = minutes > 0 ? 0x00 : 0x02;
    d[1] = at >> 24; d[2] = at >> 16; d[3] = at >> 8; d[4] = at;
    if (pmu_var(PMU_START_TIMER, d, minutes > 0 ? 5 : 1, r, sizeof r) < 0) {
        IDOS->Printf("PMU: the PMU did not take the start timer\n");
        return RETURN_FAIL;
    }
    if (minutes > 0)
        IDOS->Printf("start timer: in %ld minutes, if the machine is off then\n", (LONG)minutes);
    else
        IDOS->Printf("start timer: off\n");
    return RETURN_OK;
}

/* minutes to add to UTC for local time. timezone.library counts the
   other way, minutes west of Greenwich like locale.library's
   loc_GMTOffset: a system set to New York time answers 300 in winter */
static int32 utc_offset(const int32 *given, CONST_STRPTR *from)
{
    struct Library *tzb;
    int32 west = 0;
    if (given) {
        *from = "UTCOFFSET";
        return *given;
    }
    *from = "no timezone.library, taken as UTC";
    if ((tzb = IExec->OpenLibrary("timezone.library", 52))) {
        if ((ITimezone = (struct TimezoneIFace *)IExec->GetInterface(tzb, "main", 1, NULL))) {
            ITimezone->GetTimezoneAttrs(NULL, TZA_UTCOffset, &west, TAG_DONE);
            *from = "timezone.library";
            IExec->DropInterface((struct Interface *)ITimezone);
        }
        IExec->CloseLibrary(tzb);
    }
    return -west;
}

static void print_time(CONST_STRPTR what, uint32 amiga_secs)
{
    struct DateTime dt = { { 0 } };
    char day[LEN_DATSTRING], date[LEN_DATSTRING], time[LEN_DATSTRING];
    dt.dat_Stamp.ds_Days = amiga_secs / 86400;
    dt.dat_Stamp.ds_Minute = amiga_secs % 86400 / 60;
    dt.dat_Stamp.ds_Tick = amiga_secs % 60 * TICKS_PER_SECOND;
    dt.dat_Format = FORMAT_DOS;
    dt.dat_StrDay = day;
    dt.dat_StrDate = date;
    dt.dat_StrTime = time;
    if (IDOS->DateToStr(&dt))
        IDOS->Printf("%s %s %s %s\n", what, day, date, time);
}

static int set_systime(uint32 amiga_secs)
{
    struct MsgPort *port = IExec->AllocSysObjectTags(ASOT_PORT, TAG_DONE);
    struct TimeRequest *tr = port ? IExec->AllocSysObjectTags(ASOT_IOREQUEST,
        ASOIOR_Size, sizeof(struct TimeRequest), ASOIOR_ReplyPort, port, TAG_DONE) : NULL;
    int ok = 0;
    if (tr && !IExec->OpenDevice("timer.device", UNIT_VBLANK, (struct IORequest *)tr, 0)) {
        tr->Request.io_Command = TR_SETSYSTIME;
        tr->Time.Seconds = amiga_secs;
        tr->Time.Microseconds = 0;
        ok = !IExec->DoIO((struct IORequest *)tr);
        IExec->CloseDevice((struct IORequest *)tr);
    }
    if (tr)
        IExec->FreeSysObject(ASOT_IOREQUEST, tr);
    if (port)
        IExec->FreeSysObject(ASOT_PORT, port);
    return ok;
}

static uint32 system_secs(void)
{
    struct DateStamp now;
    IDOS->DateStamp(&now);
    return (uint32)now.ds_Days * 86400 + (uint32)now.ds_Minute * 60 + (uint32)now.ds_Tick / TICKS_PER_SECOND;
}

/* the system time, as UTC, into the PMU's clock */
static int setclock_cmd(const int32 *given)
{
    CONST_STRPTR from;
    int32 off = utc_offset(given, &from);
    uint32 local = system_secs(), mac = local - (uint32)(off * 60) + MAC_TO_AMIGA, back;
    uint8 c[5];
    if (mac < MAC_2020) {
        IDOS->Printf("PMU: the system time is before 2020; PMU clock left alone\n");
        return RETURN_WARN;
    }
    c[0] = PMU_SET_RTC;
    c[1] = (uint8)(mac >> 24); c[2] = (uint8)(mac >> 16); c[3] = (uint8)(mac >> 8); c[4] = (uint8)mac;
    print_time("system time:     ", local);
    IDOS->Printf("local time is UTC %s%ld minutes (%s)\n", off < 0 ? "" : "+", off, from);
    if (!(g5_block ? g5_write_rtc(mac) : pmu_cmd(c, 5))) {
        IDOS->Printf("PMU: no answer from the PMU\n");
        return RETURN_FAIL;
    }
    if (!read_rtc(&back)) {
        IDOS->Printf("PMU: clock written, but it could not be read back\n");
        return RETURN_FAIL;
    }
    print_time("PMU clock, UTC:  ", back - MAC_TO_AMIGA);
    if (back - mac > 2) {
        IDOS->Printf("PMU: the clock does not hold the time written\n");
        return RETURN_FAIL;
    }
    return RETURN_OK;
}

static int clock_cmd(int set, const int32 *given)
{
    uint32 mac, local;
    CONST_STRPTR from;
    int32 off;
    if (!read_rtc(&mac)) {
        IDOS->Printf("PMU: no answer from the PMU\n");
        return RETURN_FAIL;
    }
    if (mac < MAC_2020) {
        IDOS->Printf("PMU: the PMU's clock is not set (%08lx); system time left alone\n", mac);
        return RETURN_WARN;
    }
    off = utc_offset(given, &from);
    local = mac - MAC_TO_AMIGA + (uint32)(off * 60);
    print_time("PMU clock, UTC:  ", mac - MAC_TO_AMIGA);
    IDOS->Printf("local time is UTC %s%ld minutes (%s)\n", off < 0 ? "" : "+", off, from);
    print_time("PMU clock, local:", local);
    if (set) {
        if (!set_systime(local)) {
            IDOS->Printf("PMU: could not set the system time\n");
            return RETURN_FAIL;
        }
    }
    print_time(set ? "system time set: " : "system time:     ", system_secs());
    return RETURN_OK;
}

/* RAW "6b 01": send the bytes (the first is the command; a length byte
   follows it unless NOLEN), then read a reply: RLEN bytes, or a length
   byte and that many. For finding out what a PMU answers. */
static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

static int raw(CONST_STRPTR str, int nolen, int32 rlen)
{
    uint8 b[32], r[64], len = 0, ier;
    int n = 0, i, got = 0, ok = 0;
    while (*str && n < 32) {
        if (hexv(str[0]) >= 0 && hexv(str[1]) >= 0) {
            b[n++] = (uint8)(hexv(str[0]) << 4 | hexv(str[1]));
            str += 2;
        } else
            str++;
    }
    if (n < 1)
        return RETURN_ERROR;
    IExec->Disable();
    ier = pmu_setup();
    if (send_byte(b[0]) && (nolen || send_byte((uint8)(n - 1)))) {
        for (i = 1; i < n && send_byte(b[i]); i++)
            ;
        if (i == n) {
            if (rlen >= 0)
                len = (uint8)rlen, ok = 1;
            else
                ok = recv_byte(&len);
            for (got = 0; ok && got < len; got++) {
                uint8 x;
                if (!recv_byte(&x))
                    break;
                if (got < 64)
                    r[got] = x;
            }
        }
    }
    pmu_done(ier);
    IExec->Enable();
    IDOS->Printf("sent %ld, %s, reply length %ld, got %ld:", (int32)n,
                 ok ? "ok" : "failed", (int32)len, (int32)got);
    for (i = 0; i < got && i < 64; i++)
        IDOS->Printf(" %02lx", (uint32)r[i]);
    IDOS->Printf("\n");
    return RETURN_OK;
}

/* write out every mounted volume's buffers before the power goes */
static void flush_volumes(void)
{
    struct MsgPort *ports[32];
    int n = 0, i;
    struct DosList *dl = IDOS->LockDosList(LDF_VOLUMES | LDF_READ);
    while ((dl = IDOS->NextDosEntry(dl, LDF_VOLUMES)) && n < 32)
        if (dl->dol_Port)
            ports[n++] = dl->dol_Port;
    IDOS->UnLockDosList(LDF_VOLUMES | LDF_READ);
    for (i = 0; i < n; i++)
        IDOS->FlushVolumePort(ports[i]);
    IDOS->Delay(50);                            /* let the drives finish */
}

static int restart_or_off(int off, int noflush)
{
    uint8 c[5];
    int n;
    IDOS->Printf(off ? "PMU: switching off\n" : "PMU: restarting\n");
    IDOS->FFlush(IDOS->Output());
    if (!noflush)
        flush_volumes();
    if (off) {
        c[0] = PMU_SHUTDOWN; c[1] = 'M'; c[2] = 'A'; c[3] = 'T'; c[4] = 'T';
        n = 5;
    } else {
        c[0] = PMU_RESET;
        n = 1;
    }
    if (!pmu_cmd(c, n)) {
        IDOS->Printf("PMU: no answer from the PMU\n");
        return RETURN_FAIL;
    }
    IDOS->Delay(150);                           /* the PMU cuts power here */
    IDOS->Printf("PMU: still running?\n");
    return RETURN_FAIL;
}

static int streq_nc(CONST_STRPTR a, CONST_STRPTR b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

#include "nvram.h"
#include "g5.h"

/* A G5 has an SMU instead of a PMU, and nothing at the VIA's address */
static int is_g5(void)
{
    APTR old = IExec->SuperState();
    uint32 pvr;

    __asm__ volatile ("mfspr %0,287" : "=r" (pvr));
    IExec->UserState(old);
    pvr >>= 16;
    return pvr == 0x39 || pvr == 0x3c || pvr == 0x44;
}

enum { ARG_STATUS, ARG_AUTOBOOT, ARG_RESTART, ARG_POWEROFF, ARG_NOFLUSH, ARG_BATTERY, ARG_RAW, ARG_NOLEN, ARG_RLEN, ARG_CLOCK, ARG_SETDATE, ARG_UTCOFFSET, ARG_SETCLOCK, ARG_CHIME, ARG_SETCHIME, ARG_DRYRUN, ARG_OFVAR, ARG_OFVALUE, ARG_OFDELETE, ARG_CAUSE, ARG_STARTTIMER, ARG_STARTIN, ARG_LIGHT, ARG_COUNT };

int32 _start(STRPTR argstr, int32 arglen, struct ExecBase *sysbase)
{
    LONG args[ARG_COUNT] = { 0 };
    struct RDArgs *rda = NULL;
    int32 rc = RETURN_FAIL;

    (void)argstr; (void)arglen;
    IExec = (struct ExecIFace *)sysbase->MainInterface;
    IExec->Obtain();
    if (!(DOSBase = IExec->OpenLibrary("dos.library", 50)))
        goto out;
    if (!(IDOS = (struct DOSIFace *)IExec->GetInterface(DOSBase, "main", 1, NULL)))
        goto out;
    if (!(rda = IDOS->ReadArgs("STATUS/S,AUTOBOOT/K,RESTART/S,POWEROFF/S,NOFLUSH/S,BATTERY/S,RAW/K,NOLEN/S,RLEN/K/N,CLOCK/S,SETDATE/S,UTCOFFSET/K/N,SETCLOCK/S,CHIME/S,SETCHIME/K/N,DRYRUN/S,OFVAR/K,OFVALUE/K,OFDELETE/S,CAUSE/S,STARTTIMER/S,STARTIN/K/N,LIGHT/K", args, NULL))) {
        IDOS->PrintFault(IDOS->IoErr(), "PMU");
        goto out;
    }
    if (is_g5() && (args[ARG_CHIME] || args[ARG_SETCHIME] || args[ARG_OFVAR])) {
        rc = g5_nvram(args[ARG_SETCHIME] ? *(int32 *)args[ARG_SETCHIME] : -1, (const char *)args[ARG_OFVAR],
                      (const char *)args[ARG_OFVALUE], args[ARG_OFDELETE] != 0, args[ARG_DRYRUN] != 0);
        goto out;
    }
    if (is_g5() && (args[ARG_STATUS] || args[ARG_AUTOBOOT]) && !args[ARG_RESTART] && !args[ARG_POWEROFF]) {
        CONST_STRPTR v = (CONST_STRPTR)args[ARG_AUTOBOOT];
        int on = v && (streq_nc(v, "ON") || streq_nc(v, "YES") || streq_nc(v, "1"));

        rc = RETURN_ERROR;
        if (v && !on && !streq_nc(v, "OFF") && !streq_nc(v, "NO") && !streq_nc(v, "0"))
            IDOS->Printf("PMU: AUTOBOOT=ON or AUTOBOOT=OFF\n");
        else
            rc = g5_extra(!v ? G5_STATUS : on ? G5_AUTO_ON : G5_AUTO_OFF, -1);
        goto out;
    }
    if (args[ARG_CAUSE] || args[ARG_STARTTIMER] || args[ARG_STARTIN] || args[ARG_LIGHT]) {
        CONST_STRPTR v = (CONST_STRPTR)args[ARG_LIGHT];
        int32 minutes = args[ARG_STARTIN] ? *(int32 *)args[ARG_STARTIN] : -1;

        rc = RETURN_ERROR;
        if (!is_g5() && (args[ARG_CAUSE] || args[ARG_STARTTIMER] || args[ARG_LIGHT]))
            IDOS->Printf("PMU: CAUSE, STARTTIMER and LIGHT are for a Power Mac G5\n");
        else if (v && !streq_nc(v, "ON") && !streq_nc(v, "OFF"))
            IDOS->Printf("PMU: LIGHT=ON or LIGHT=OFF\n");
        else if (args[ARG_STARTIN] && (minutes < 0 || minutes > 525600))
            IDOS->Printf("PMU: STARTIN takes 1 to 525600 minutes, 0 switches the timer off\n");
        else if (!is_g5()) {
            find_via();
            rc = g4_timer(minutes);
        } else
            rc = g5_extra(v ? streq_nc(v, "ON") ? G5_LIGHT_ON : G5_LIGHT_OFF : args[ARG_CAUSE] ? G5_CAUSE : G5_TIMER, minutes);
        goto out;
    }
    if (is_g5()) {
        rc = g5_main(args[ARG_RESTART] != 0, args[ARG_POWEROFF] != 0, args[ARG_NOFLUSH] != 0,
                     args[ARG_SETCLOCK] ? 3 : args[ARG_SETDATE] ? 2 : args[ARG_CLOCK] ? 1 : 0, (const int32 *)args[ARG_UTCOFFSET]);
        goto out;
    }
    find_via();

    if (args[ARG_AUTOBOOT]) {
        CONST_STRPTR v = (CONST_STRPTR)args[ARG_AUTOBOOT];
        if (streq_nc(v, "ON") || streq_nc(v, "YES") || streq_nc(v, "1"))
            rc = set_autoboot(1);
        else if (streq_nc(v, "OFF") || streq_nc(v, "NO") || streq_nc(v, "0"))
            rc = set_autoboot(0);
        else {
            IDOS->Printf("PMU: AUTOBOOT=ON or AUTOBOOT=OFF\n");
            rc = RETURN_ERROR;
        }
        if (rc != RETURN_OK)
            goto out;
    }
    if (args[ARG_RESTART] || args[ARG_POWEROFF])
        rc = restart_or_off(args[ARG_POWEROFF] != 0, args[ARG_NOFLUSH] != 0);
    else if (args[ARG_RAW])
        rc = raw((CONST_STRPTR)args[ARG_RAW], args[ARG_NOLEN] != 0,
                 args[ARG_RLEN] ? *(int32 *)args[ARG_RLEN] : -1);
    else if (args[ARG_BATTERY])
        rc = show_battery();
    else if (args[ARG_OFVAR])
        rc = ofvar_cmd((const char *)args[ARG_OFVAR], (const char *)args[ARG_OFVALUE], args[ARG_OFDELETE] != 0, args[ARG_DRYRUN] != 0);
    else if (args[ARG_CHIME] || args[ARG_SETCHIME])
        rc = chime_cmd(args[ARG_SETCHIME] ? *(int32 *)args[ARG_SETCHIME] : -1, args[ARG_DRYRUN] != 0);
    else if (args[ARG_SETCLOCK])
        rc = setclock_cmd((const int32 *)args[ARG_UTCOFFSET]);
    else if (args[ARG_CLOCK] || args[ARG_SETDATE])
        rc = clock_cmd(args[ARG_SETDATE] != 0, (const int32 *)args[ARG_UTCOFFSET]);
    else if (!args[ARG_AUTOBOOT])
        rc = show_status();
out:
    if (rda)
        IDOS->FreeArgs(rda);
    if (IDOS)
        IExec->DropInterface((struct Interface *)IDOS);
    if (DOSBase)
        IExec->CloseLibrary(DOSBase);
    IExec->Release();
    return rc;
}
