/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * PowerButton - the power button of a Power Mac G5, a Mac mini G4 or a
 * PowerBook G4 on AmigaOS 4.1.
 *
 * A short press opens a window: switch off, restart or cancel. A second
 * press while it is open switches off. The work is done by C:PMU, which
 * flushes all volumes first. Holding the button for some seconds still
 * switches the machine off hard; that is the SMU's or PMU's own doing.
 *
 *   Run >NIL: C:PowerButton      from S:User-Startup; Ctrl-C ends it
 *   PowerButton TEST             says what it would do, does nothing
 *
 * The SMU's command dc 00 gives the switches, as the machine's own firmware
 * reads them: bit 3 is set while the button is down. Asked five times a
 * second; a press seen on the real G5 lasted 0.3 s. The PMU of a G4 Mac has
 * the same bit in its own dc (pmu_switches.h).
 */
#include <exec/exec.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <expansion/pci.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/expansion.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <string.h>
#include "smu_hw.h"
#include "pmu_switches.h"

static const char __attribute__((used)) verstag[] = "$VER: PowerButton 0.2 (31.12.2026)";

#define BUTTON  0x08
#define SHOWN   (60 * 5)        /* looks until the window goes away by itself: a minute */

static int test, g5;

static int is_g5(void)
{
    uint32 pvr;
    APTR s = IExec->SuperState();

    __asm__ volatile ("mfspr %0,287" : "=r" (pvr));
    if (s)
        IExec->UserState(s);
    pvr >>= 16;
    return pvr == 0x39 || pvr == 0x3c || pvr == 0x44;
}

/* 1 = down, 0 = up, -1 = no answer this time */
static int button(void)
{
    uint8 *block, zero = 0, r[32];
    int len = 0, e;

    if (!g5)
        return (e = pmu_switches()) < 0 ? -1 : (e & BUTTON) != 0;
    if (!(block = smu_open()))
        return -1;
    e = smu_do(block, SMU_SWITCHES, &zero, 1, r, &len);
    smu_close(e);
    return e || len < 1 ? -1 : (r[0] & BUTTON) != 0;
}

static void go(int off)
{
    if (test) {
        printf(off ? "would switch off now\n" : "would restart now\n");
        return;
    }
    IDOS->SystemTags(off ? "C:PMU POWEROFF" : "C:PMU RESTART", SYS_Input, IDOS->Open("NIL:", MODE_OLDFILE),
                     SYS_Output, IDOS->Open("NIL:", MODE_NEWFILE), TAG_DONE);
}

int main(int argc, char **argv)
{
    static struct EasyStruct ask = { sizeof(struct EasyStruct), 0, "Power button",
        "Switch the computer off?\n\nAll disks are written out first; save your\nopen work yourself. Another press of the\nbutton switches off.",
        "Switch off|Restart|Cancel", NULL, NULL };
    struct MsgPort *port;
    struct Window *win = NULL;
    int was = 1, now, missed = 0;               /* down when we start: wait for the release */
    int left = 0;                               /* > 0: a further press switches off, window or not */

    test = argc > 1 && !strcasecmp(argv[1], "TEST");
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!(g5 = is_g5())) {
        find_via();
        if (!via || pmu_switches() < 0) {
            printf("PowerButton: no PMU or SMU of a Mac found\n");
            return 5;
        }
    }
    IExec->Forbid();
    if ((port = IExec->FindPort("PowerButton")))
        port = NULL;
    else
        port = IExec->AllocSysObjectTags(ASOT_PORT, ASOPORT_Name, "PowerButton", ASOPORT_Public, TRUE, TAG_DONE);
    IExec->Permit();
    if (!port) {
        printf("PowerButton: already running\n");
        return 5;
    }
    while (!(IExec->SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)) {
        now = button();
        if (now < 0) {                          /* nobody there: give up after ten seconds of it */
            if (++missed > 50) {
                printf("PowerButton: the machine does not answer\n");
                break;
            }
        } else {
            missed = 0;
            if (now && !was) {
                if (test)
                    printf("pressed\n");
                if (left) {
                    if (win)
                        IIntuition->FreeSysRequest(win);
                    win = NULL;
                    left = 0;
                    go(1);
                } else {
                    win = IIntuition->BuildEasyRequestArgs(NULL, &ask, 0, NULL);
                    if (win == (struct Window *)1)              /* no window possible */
                        win = NULL;
                    left = SHOWN;
                }
            }
            was = now;
        }
        if (left) {
            int32 r = win ? IIntuition->SysReqHandler(win, NULL, FALSE) : -2;

            if (r != -2 || !--left) {           /* -2 = nothing chosen yet; the last gadget is 0 */
                if (win)
                    IIntuition->FreeSysRequest(win);
                win = NULL;
                left = 0;
                if (test)
                    printf("answer %ld\n", (long)r);
                if (r == 1 || r == 2)
                    go(r == 1);
            }
        }
        IDOS->Delay(10);
    }
    if (win)
        IIntuition->FreeSysRequest(win);
    IExec->FreeSysObject(ASOT_PORT, port);
    return 0;
}
