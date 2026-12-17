# PMU for AmigaOS 4.1 (Mac mini G4 and PowerBook G4: autoboot, restart,
# power-off, battery state)
#   make CC=/path/to/ppc-amigaos-gcc
CC      ?= ppc-amigaos-gcc
CFLAGS  := -O2 -Wall -std=gnu99 -ffreestanding -fno-builtin \
           -fno-tree-loop-distribute-patterns -Wno-deprecated-declarations
PMU: pmu.c pmuio.h nvram.h
	$(CC) $(CFLAGS) -nostartfiles -nostdlib -o $@ $< -lgcc
clean:
	rm -f PMU
.PHONY: clean
