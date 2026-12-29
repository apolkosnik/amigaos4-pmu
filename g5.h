/* PMU on a Power Mac G5: restart and power off through the SMU. The fans are
 * PowerMgr's. */
#ifndef G5_H
#define G5_H
#include "smu_hw.h"

static int g5_main(int restart, int off, int noflush)
{
    uint8 *block;
    int e;

    if (!restart && !off) {
        IDOS->Printf("PMU: this is a Power Mac G5; on it PMU knows RESTART and POWEROFF.\n"
                     "For the fans: PowerMgr STATUS\n");
        return RETURN_WARN;
    }
    if (!(block = smu_open())) {
        IDOS->Printf("PMU: cannot reach the SMU of this G5\n");
        return RETURN_FAIL;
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
