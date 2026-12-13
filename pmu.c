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
 *
 *   PMU RAW "8f 00"        send these bytes (command first; a length byte
 *                          follows it unless NOLEN) and print the reply:
 *                          RLEN n bytes, or a length byte and that many.
 *                          For finding out what a PMU answers; a wrong
 *                          command can switch the machine off.
 *
 * The kernel sets AUTOBOOT=ON at every boot, so OFF lasts until the next
 * boot. Built without the C library.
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

static const char __attribute__((used)) verstag[] = "$VER: PMU 1.1 (12.12.2026)";

struct ExecIFace *IExec;
struct DOSIFace *IDOS;
struct Library *DOSBase;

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
                 (ev & PMU_PWR_WAKEUP_AC_CHANGE) ? "ON" : "OFF");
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
    d[2] = PMU_PWR_WAKEUP_AC_CHANGE;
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
    uint8 b[32], r[64], len = 0;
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
    pmu_setup();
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

enum { ARG_STATUS, ARG_AUTOBOOT, ARG_RESTART, ARG_POWEROFF, ARG_NOFLUSH, ARG_BATTERY, ARG_RAW, ARG_NOLEN, ARG_RLEN, ARG_COUNT };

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
    if (!(rda = IDOS->ReadArgs("STATUS/S,AUTOBOOT/K,RESTART/S,POWEROFF/S,NOFLUSH/S,BATTERY/S,RAW/K,NOLEN/S,RLEN/K/N", args, NULL))) {
        IDOS->PrintFault(IDOS->IoErr(), "PMU");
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
