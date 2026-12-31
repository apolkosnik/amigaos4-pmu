# PMU for AmigaOS 4.1 (Mac mini G4 and PowerBook G4: autoboot, restart,
# power-off, battery state)
#   make CC=/path/to/ppc-amigaos-gcc
CC      ?= ppc-amigaos-gcc
CFLAGS  := -O2 -Wall -std=gnu99 -ffreestanding -fno-builtin \
           -fno-tree-loop-distribute-patterns -Wno-deprecated-declarations
PMU: pmu.c pmuio.h nvram.h g5.h smu.h smu_time.h smu_hw.h
	$(CC) $(CFLAGS) -nostartfiles -nostdlib -o $@ $< -lgcc
# needs newlib and libauto
PowerButton: powerbutton.c smu.h smu_hw.h pmuio.h pmu_switches.h
	$(CC) -O2 -Wall -Wno-deprecated-declarations -Wno-unused-function -mcrt=newlib -o $@ powerbutton.c -lauto
# on the build machine: the SMU protocol against a simulated one
test:
	cc -Wall -Wextra -D_DARWIN_C_SOURCE -o test/smutest test/smutest.c && ./test/smutest; rm -f test/smutest
clean:
	rm -f PMU PowerButton
.PHONY: clean test
