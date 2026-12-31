# PMU: power management from the Shell for AmigaOS 4 on G4 and G5 Macs

`PMU` is a Shell command that talks to the power management unit of a
Mac mini G4 or a PowerBook G4: restart, power off, power on when AC
returns, and the battery state.

**Status:** experimental. Restart, power-off and the AUTOBOOT setting
were written for a Mac mini G4; restart and the battery query have been
run on a 17" PowerBook G4 (PowerBook5,7, PMU version 0x0c).

On a **Power Mac G5** (PowerMac11,2) `PMU` knows `RESTART`, `POWEROFF`
and, since 1.10, `CLOCK`, `SETDATE` and `SETCLOCK`, since 1.11 also
`AUTOBOOT`, `STATUS`, `CHIME`, `SETCHIME`, `OFVAR` and the three below, and `STARTIN`. That machine has an
SMU instead of a PMU; the commands follow what its own Open Firmware
does. They work on a real G5 (Dual 2.5 GHz, tested on 2026-12-29 and 31).
Everything else is refused there. The G5's fans and temperatures are in
[PowerMgr](https://github.com/apolkosnik/amigaos4-powermanagement).

## Use

| Command | What it does |
|---|---|
| `PMU` | shows the power-up events (same as `PMU STATUS`) |
| `PMU AUTOBOOT=ON` | power on again when AC power returns |
| `PMU AUTOBOOT=OFF` | stay off after a power cut |
| `PMU RESTART` | flushes all volumes, then restarts through the PMU |
| `PMU POWEROFF` | flushes all volumes, then switches off |
| `PMU CLOCK` | shows the hardware clock and the system time |
| `PMU SETDATE` | sets the system time from the hardware clock |
| `PMU SETCLOCK` | sets the hardware clock from the system time |
| `PMU BATTERY` | PowerBook: AC adapter and battery state |
| `PMU CHIME` | shows the startup chime volume |
| `PMU SETCHIME=5` | sets the startup chime volume, 0 to 7 |
| `PMU OFVAR=boot-device` | shows an Open Firmware variable |
| `PMU OFVAR=boot-command OFVALUE="mac-boot"` | sets one that is already there |
| `PMU OFVAR=name OFDELETE` | removes one |

`NOFLUSH` with `RESTART` or `POWEROFF` skips the volume flush.

`AUTOBOOT` is the PMU's power-up event 0002. Up to version 1.4 the
command set event 0004 instead and reported ON from it; a Mac mini G4
with only 0004 set stayed off after a power cut, and started on its own
once 0002 was set as well. Use 1.5 or later. With 1.6 (whose AUTOBOOT is
the same as 1.5's), on the same Mac mini G4, a power cut with `AUTOBOOT=OFF` left it off, and one with
`AUTOBOOT=ON` brought it back by itself. Not yet tried on a PowerBook.

```
6.RAM Disk:> PMU BATTERY
battery 1: reply 05 04 01 6A 02 A4 F7 21 2A A7
  AC adapter: not connected
  charge 362 of 676 mAh (53%), current -2271 mA, voltage 10919 mV
  on battery: about 9 minutes left
battery 2: reply 05 00 00 00 27 10 01 F4 00 00
  AC adapter: not connected
  no battery
```

The battery query is PMU command 0x6f with the battery number. The
reply is a format byte, a flags byte (1 = AC adapter, 2 = charging,
4 = battery present), then charge, full charge, current and voltage.
Only format 5 (16-bit fields) has been seen; the decoding of formats 3
and 4 (8-bit fields) is untested. The current lags a change of the
adapter by about 10 seconds, so right after unplugging there is no time
estimate.

`PMU CLOCK` shows the PMU's clock and the system time. `PMU SETDATE`
sets the system time from the PMU's clock. AmigaOS has no
`battclock.resource` on these machines, so without this the system
starts with a wrong date; put the command in `S:User-Startup`:

```
C:PMU >NIL: SETDATE
```

The PMU's clock is taken as UTC, which is how Mac OS X leaves it (Mac
OS 9 kept local time there). The offset to local time comes from the
Time Zone preferences (`timezone.library`); `UTCOFFSET=n` gives it by
hand, in minutes to add to UTC (`UTCOFFSET=-300` for New York in
winter). A clock that reads earlier than 2020 is taken as not set, and
the system time is left alone.

`PMU SETCLOCK` goes the other way: it writes the system time, as UTC,
into the PMU's clock and reads it back. Set the system time first (the
Time preferences, or `Date`), then run it once; Mac OS X also sets the
clock whenever it runs. Tried on one Mac mini G4 and one PowerBook G4;
on the PowerBook the clock had never been set, and after one `SETCLOCK`
the startup line gave the right date at the next boot.

On a Power Mac G5 the same three commands use the SMU's clock, which
also keeps UTC. It holds a date with a two-digit year instead of a count
of seconds; an answer that is not a date from 2000 to 2039 is refused.
On the one G5 tried, `SETCLOCK` corrected a clock that was 14 minutes
slow, and with `SETDATE` in the startup the time was right after the next
restart. The code is in `smu_time.h`; `make test` checks it on the build
machine against the C library's calendar.

### PowerButton: the power button

`PowerButton` is a small program of its own, for a Power Mac G5 and since
0.2 also for G4 Macs (`make PowerButton`). A short press of the power button opens a window:
switch off, restart or cancel. A second press while it is open switches
off at once, for a machine without a mouse. The window goes away after a
minute without an answer. `C:PMU` does the work, so all volumes are
flushed first; save your open work yourself. Holding the button down
still switches the machine off hard.

Copy it to `C:` and add `Run >NIL: C:PowerButton` to `S:User-Startup`.
`PowerButton TEST` in a Shell only says what it would do. A real switch-off
was done with it on one PowerMac11,2, a real restart on a Mac mini G4; on a
PowerBook5,7 the button and the window were tried in the test mode.

It asks the SMU or PMU five times a second for the machine's switches
(command `dc`; on a PMU without a length byte, one byte back, as Apple's
firmware does it). Bit 0 of the answer is a PowerBook's closed lid, bit 2
the power adapter, bit 3 the button; the code is in `pmu_switches.h`.

`PMU CHIME` shows the volume of the startup chime, 0 to 7, and
`PMU SETCHIME=n` sets it. The volume is not in the PMU: it is a byte of
the parameter RAM, which lives in the NVRAM, two 8 KB images in the
machine's boot flash. `SETCHIME` builds the next image in memory, then
erases and programs the older of the two, so the image the firmware is
using is never touched; it refuses a flash chip other than the AMD part
it knows. `DRYRUN` with `SETCHIME` builds and checks the new image and
writes nothing. Do not cut the power while it writes. The code is in
`nvram.h`. Tried on one Mac mini G4, where a write of volume 3 read
back correctly, and the chime then played at the level set. `PMU CHIME`
also reads the NVRAM of one PowerBook G4; nothing has been written there.

On a Power Mac G5 `CHIME` and `SETCHIME` work the same way (1.11): its
firmware keeps the same two images at the same place. Its flash can be of
another make, though (the firmware knows AMD, Sharp and Micron parts), and
then nothing is written. On the one G5 tried, a PowerMac11,2, volume 0
was written and read back correctly, with the older image replaced and
the other one unchanged. AmigaOS doesn't map the NVRAM on a G5; `PMU`
does that itself while it runs, for reading only unless it is to write.
`OFVAR` works there too: reading was tried on the real machine, writing
only with `DRYRUN`.

`AUTOBOOT` on a G5 brings the machine back when the power fails while it is
on: with the cord pulled at the Open Firmware prompt and put back 15
seconds later, it started by itself, and the setting was still there. A
proper shutdown clears the setting, and a machine that is off then stays
off when the power goes and returns. To have it always, put
`C:PMU >NIL: AUTOBOOT=ON` into the startup. The SMU takes the same
subcommands and the same bit as the PMU of the G4s; the firmware itself
does not use them.

Only on a Power Mac G5, also since 1.11:

| Command | What it does |
|---|---|
| `PMU CAUSE` | shows the number the SMU gives for the last shutdown: 146 after the power was cut; 1 and 3 were seen as well |
| `PMU STARTTIMER` | shows the time the start timer (below) is set to |
| `PMU LIGHT=ON`, `PMU LIGHT=OFF` | the power light on the front; the machine itself stays on |

These three send what the machine's own Open Firmware sends. On the real G5
`LIGHT=OFF` switched the power light off.

`PMU STARTIN=30` sets a timer that switches the machine on in 30 minutes,
if it is off by then: type `PMU POWEROFF` after it. `PMU STARTIN=0`
cancels it. It works on a Power Mac G5 since 1.11 and on G4 Macs since
1.12; a Mac mini G4 and a PowerMac11,2 were switched off that way and
came back by themselves after two minutes. Not tried on a PowerBook. The
requests are the ones the machines' own Open Firmware uses. On a G4 the
time can't be shown, because the firmware there never asks for it.

`PMU OFVAR=name` shows an Open Firmware variable (the ones `printenv`
lists at the firmware prompt), read from the same NVRAM. With
`OFVALUE="text"` it sets a variable that is already there, to printable
text; with `OFDELETE` it removes one. Both write the way `SETCHIME`
does, and first check that every other variable comes out unchanged
and in the same order; `DRYRUN` builds and checks without writing. Tried
on one Mac mini G4: `boot-command` set and set back, and two stray
variables removed, each read back correctly.

Two things learned there. A stray variable whose name is a firmware
word hides that word: after a mistyped `setenv boot=device ...` the
NVRAM held a variable named `boot`, and from then on `boot` at the
firmware prompt only pushed its text, so `boot hd:4,\slb` failed with
"hd:4,\slb, unknown word". `PMU OFVAR=boot OFDELETE` fixed it. And a
`boot-command` of `boot <device> <arguments>` did not pass the arguments
on that machine (it failed the same way, for the same reason); if the
machine stops at the firmware prompt after a change, `setenv
boot-command mac-boot` there puts the usual one back.

`PMU RAW "8f 00"` sends the given bytes and prints the reply, for
finding out what a PMU answers (`NOLEN` leaves out the length byte,
`RLEN n` reads a fixed-length reply). A wrong command can switch the
machine off.

## Requirements

- AmigaOS 4.1 running on a G4 Mac with a PMU99 behind the VIA at
  MacIO + 0x16000, or on a Power Mac G5 with an SMU. AmigaOS doesn't run on these machines as shipped;
  this was written for a kernel patched to boot them, which is not
  public.
- That kernel maps MacIO where user programs can reach it. The program
  takes the address from the MacIO PCI device, or uses 0x80000000.
- Nothing else may talk to the PMU at the same time. Each request runs
  with interrupts off (a few hundred microseconds; at most about 50 ms
  per byte if the PMU doesn't answer).

## Building

```
make CC=/path/to/ppc-amigaos-gcc
```

Copy `PMU` to `C:`.

## See also

[amigaos4-battery](https://github.com/apolkosnik/amigaos4-battery) shows
the battery state in the Workbench title bar. `pmuio.h` is the same
file in both repositories.

## Licence

GPL-2.0-or-later, see [LICENSE](LICENSE). The PMU protocol code follows
Linux's `via-pmu.c`.
