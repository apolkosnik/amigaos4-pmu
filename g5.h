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

/* clock: 1 show, 2 set the system time from it, 3 set it from the system time */
static int g5_main(int restart, int off, int noflush, int clock, const int32 *offset)
{
    uint8 *block;
    int e;

    if (!restart && !off && !clock) {
        IDOS->Printf("PMU: this is a Power Mac G5; on it PMU knows RESTART, POWEROFF,\n"
                     "CLOCK, SETDATE and SETCLOCK.\n"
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
