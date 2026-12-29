/* The SMU of a Power Mac G5 on AmigaOS: registers, command block, lock. Used by
 * PMU and PowerMgr (same file in both). Needs IExec and IDOS. */
#ifndef SMU_HW_H
#define SMU_HW_H

/* offsets in mac-io */
#define SMU_COMMAND_AT  0x860c
#define SMU_DOORBELL_AT 0x62

static volatile uint8 *macio;               /* K2's mac-io, 0 = not there */
static uint32 block_phys;

static void smu_flush(const uint8 *p)       /* the block fits one 128-byte line */
{
    __asm__ volatile ("dcbf 0,%0; sync" : : "r" (p) : "memory");
}
static int smu_ready(void)
{
    uint8 v = macio[SMU_DOORBELL_AT];
    __asm__ volatile ("eieio" ::: "memory");
    return (v & 2) != 0;
}
static void smu_ring(const uint8 *block)
{
    smu_flush(block);
    IExec->Disable();
    __asm__ volatile ("stwbrx %0,0,%1; eieio; sync" : : "r" (block_phys), "r" (macio + SMU_COMMAND_AT) : "memory");
    macio[SMU_DOORBELL_AT] = 4;
    __asm__ volatile ("eieio; sync" ::: "memory");
    IExec->Enable();
}
static int smu_wait(const uint8 *block)     /* at most two seconds */
{
    int i;

    for (i = 0; i < 2000 && !smu_ready(); i++)
        ;
    for (i = 0; i < 100 && !smu_ready(); i++)
        IDOS->Delay(1);
    smu_flush(block);
    return smu_ready();
}

#define SMU_READY()     smu_ready()
#define SMU_RING(b)     smu_ring(b)
#define SMU_WAIT(b)     smu_wait(b)
#define SMU_PAUSE()     IDOS->Delay(1)
#include "smu.h"

static void find_macio(void)
{
    struct Library *eb = IExec->OpenLibrary("expansion.library", 50);
    struct PCIIFace *ipci = eb ? (struct PCIIFace *)IExec->GetInterface(eb, "pci", 1, NULL) : NULL;

    if (ipci) {
        struct PCIDevice *d = ipci->FindDeviceTags(FDT_VendorID, 0x106b, FDT_DeviceID, 0x004f, TAG_DONE);

        if (d) {
            struct PCIResourceRange *r = d->GetResourceRange(0);

            if (r) {
                if (r->Size >= 0x80000)
                    macio = (volatile uint8 *)r->BaseAddress;
                d->FreeResourceRange(r);
            }
            ipci->FreeDevice(d);
        }
        IExec->DropInterface((struct Interface *)ipci);
    }
    if (eb)
        IExec->CloseLibrary(eb);
}

/* One program at a time: a public semaphore that is never removed */
static struct SignalSemaphore *smu_lock(void)
{
    static const char name[] = "smu.g5";
    struct SignalSemaphore *s;

    IExec->Forbid();
    if (!(s = IExec->FindSemaphore(name))) {
        s = IExec->AllocVecTags(sizeof *s + sizeof name, AVT_Type, MEMF_SHARED, AVT_ClearWithValue, 0, TAG_DONE);
        if (s) {
            uint32 i;
            char *n = (char *)(s + 1);

            for (i = 0; i < sizeof name; i++)
                n[i] = name[i];
            s->ss_Link.ln_Name = n;
            IExec->AddSemaphore(s);
        }
    }
    IExec->Permit();
    if (s)
        IExec->ObtainSemaphore(s);
    return s;
}

static uint8 *block_mem;
static struct SignalSemaphore *block_lock;

/* the command block, or 0: no K2, no memory */
static uint8 *smu_open(void)
{
    struct MMUIFace *immu;
    uint8 *block;

    find_macio();
    if (!macio || !(block_mem = IExec->AllocVecTags(512, AVT_Type, MEMF_SHARED, AVT_ClearWithValue, 0,
                                                    AVT_Lock, TRUE, TAG_DONE)))
        return 0;
    block = (uint8 *)(((uint32)block_mem + 127) & ~127u);
    block_phys = 0;
    if ((immu = (struct MMUIFace *)IExec->GetInterface(IExec->Data.LibBase, "mmu", 1, NULL))) {
        APTR old = IExec->SuperState();

        block_phys = (uint32)immu->GetPhysicalAddress(block);
        IExec->UserState(old);
        IExec->DropInterface((struct Interface *)immu);
    }
    if (!block_phys || (block_phys & 127) || !(block_lock = smu_lock())) {
        IExec->FreeVec(block_mem);
        return 0;
    }
    return block;
}

/* error: the last result; after a timeout the SMU may still write the block */
static void smu_close(int error)
{
    if (error != SMU_TIMEOUT)
        IExec->FreeVec(block_mem);
    IExec->ReleaseSemaphore(block_lock);
}

static const char *smu_error(int e)
{
    return e == SMU_BUSY ? "the SMU is not ready; nothing was sent" :
        e == SMU_TIMEOUT ? "the SMU does not answer" : "the SMU refused the command";
}
#endif
