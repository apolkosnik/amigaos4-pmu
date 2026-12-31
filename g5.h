/* PMU on a Power Mac G5: restart, power off and the clock through the SMU. The fans are
 * PowerMgr's. */
#ifndef G5_H
#define G5_H
#include "smu_hw.h"
#include "smu_time.h"

static int g5_read_rtc(uint32 *secs)
{
    uint8 raw[7];
    unsigned s;
    int e = smu_read_time(g5_block, &s, raw);

    if (e)
        IDOS->Printf("PMU: reading the clock: %s\n", smu_error(e));
    else
        *secs = s;
    return !e;
}

static int g5_write_rtc(uint32 secs)
{
    int e = smu_write_time(g5_block, secs);

    if (e)
        IDOS->Printf("PMU: writing the clock: %s\n", smu_error(e));
    return !e;
}

/* The NVRAM: the same two images at the same place as on the G4s, by the
 * firmware's own words ("nvram": fff04000, 2 x 2000, signature 5a, Adler
 * checksum, generation), and its flash may be the same AMD part.  Seen
 * through a free address, for reading only unless it is to be written. */
#define NV_WINDOW 0xe0b00000u

static int nv_window(int open, int writing)
{
    struct MMUIFace *mmu = (struct MMUIFace *)IExec->GetInterface((struct Library *)IExec->Data.LibBase, "mmu", 1, NULL);
    int ok = 0;
    APTR s;

    if (!mmu) return 0;
    s = IExec->SuperState();
    if (!open)
        mmu->UnmapMemory((APTR)NV_WINDOW, 2 * NV_SIZE);
    else if (mmu->GetMemoryAttrs((APTR)NV_WINDOW, 0) & MEMATTRF_NOT_MAPPED)
        ok = mmu->MapMemory((APTR)NV_WINDOW, (APTR)NV_BASE, 2 * NV_SIZE, MEMATTRF_CACHEINHIBIT | MEMATTRF_GUARDED |
                            (writing ? MEMATTRF_READ_WRITE : MEMATTRF_READ_ONLY)) != 0;
    if (s) IExec->UserState(s);
    IExec->DropInterface((struct Interface *)mmu);
    return ok;
}

/* name: an Open Firmware variable, else the chime */
static int g5_nvram(int32 set, const char *name, const char *value, int del, int dry)
{
    int rc;

    if (!nv_window(1, (name ? value || del : set >= 0) && !dry)) {
        IDOS->Printf("PMU: cannot reach the NVRAM of this G5\n");
        return RETURN_FAIL;
    }
    nv_at = (volatile uint8 *)NV_WINDOW;
    rc = name ? ofvar_cmd(name, value, del, dry) : chime_cmd(set, dry);
    nv_at = (volatile uint8 *)NV_BASE;
    nv_window(0, 0);
    return rc;
}

enum { G5_CAUSE = 1, G5_TIMER, G5_LIGHT_ON, G5_LIGHT_OFF, G5_STATUS, G5_AUTO_ON, G5_AUTO_OFF };

/* one of the above; minutes >= 0: the start timer, 0 = off */
static int g5_extra(int what, int32 minutes)
{
    uint8 *block = smu_open(), raw[7];
    int e, cause = 0, len = 0, i;

    if (!block) {
        IDOS->Printf("PMU: cannot reach the SMU of this G5\n");
        return RETURN_FAIL;
    }
    if (what == G5_CAUSE) {
        if (!(e = smu_cause(block, &cause)))
            IDOS->Printf("last shutdown cause: %ld\n", (LONG)cause);
    } else if (what >= G5_STATUS) {
        e = what == G5_STATUS ? smu_events(block, &cause) : smu_autoboot(block, what == G5_AUTO_ON, &cause);
        if (!e)
            IDOS->Printf("SMU power-up events %04lx\n  power on when AC returns (AUTOBOOT): %s\n", (LONG)cause, cause & SMU_AC_RETURNS ? "ON" : "OFF");
    } else if (what == G5_LIGHT_ON || what == G5_LIGHT_OFF) {
        e = smu_light(block, what == G5_LIGHT_ON);
    } else {
        e = minutes > 0 ? smu_set_timer(block, (unsigned)minutes * 60) : minutes == 0 ? smu_no_timer(block) : SMU_OK;
        if (!e)
            e = smu_get_timer(block, raw, &len);
        if (!e) {
            IDOS->Printf("start timer:");
            if (len >= 7 && !raw[4] && !raw[5])
                IDOS->Printf(" off");
            else if (len >= 7)
                IDOS->Printf(" 20%02lx-%02lx-%02lx %02lx:%02lx:%02lx UTC (day %ld)", (LONG)raw[6], (LONG)raw[5], (LONG)raw[4],
                             (LONG)raw[2], (LONG)raw[1], (LONG)raw[0], (LONG)raw[3]);
            else {
                IDOS->Printf(" %ld bytes", (LONG)len);
                for (i = 0; i < len; i++)
                    IDOS->Printf(" %02lx", (LONG)raw[i]);
            }
            IDOS->Printf("\n");
        }
    }
    smu_close(e);
    if (e)
        IDOS->Printf("PMU: %s\n", smu_error(e));
    return e ? RETURN_FAIL : RETURN_OK;
}

/* clock: 1 show, 2 set the system time from it, 3 set it from the system time */
static int g5_main(int restart, int off, int noflush, int clock, const int32 *offset)
{
    uint8 *block;
    int e;

    if (!restart && !off && !clock) {
        IDOS->Printf("PMU: this is a Power Mac G5; on it PMU knows RESTART, POWEROFF,\n"
                     "CLOCK, SETDATE, SETCLOCK, CHIME, SETCHIME, OFVAR, CAUSE,\n"
                     "AUTOBOOT, STATUS,\n"
                     "STARTTIMER, STARTIN and LIGHT.\n"
                     "For the fans: PowerMgr STATUS\n");
        return RETURN_WARN;
    }
    if (!(block = smu_open())) {
        IDOS->Printf("PMU: cannot reach the SMU of this G5\n");
        return RETURN_FAIL;
    }
    if (!restart && !off) {
        g5_block = block;
        e = clock == 3 ? setclock_cmd(offset) : clock_cmd(clock == 2, offset);
        g5_block = NULL;
        smu_close(e == RETURN_FAIL ? SMU_TIMEOUT : SMU_OK);     /* after a timeout the block is not given back */
        return e;
    }
    IDOS->Printf(off ? "PMU: switching off\n" : "PMU: restarting\n");
    IDOS->FFlush(IDOS->Output());
    if (!noflush)
        flush_volumes();
    e = smu_power(block, off);
    if (!e)
        IDOS->Delay(250);
    smu_close(e);
    IDOS->Printf("PMU: %s\n", e ? smu_error(e) : "still running?");
    return RETURN_FAIL;
}
#endif
