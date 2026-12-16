# PMU: power management from the Shell for AmigaOS 4 on G4 Macs

`PMU` is a Shell command that talks to the power management unit of a
Mac mini G4 or a PowerBook G4: restart, power off, power on when AC
returns, and the battery state.

**Status:** experimental. Restart, power-off and the AUTOBOOT setting
were written for a Mac mini G4; restart and the battery query have been
run on a 17" PowerBook G4 (PowerBook5,7, PMU version 0x0c).

## Use

| Command | What it does |
|---|---|
| `PMU` | shows the power-up events (same as `PMU STATUS`) |
| `PMU AUTOBOOT=ON` | power on again when AC power returns |
| `PMU AUTOBOOT=OFF` | stay off after a power cut |
| `PMU RESTART` | flushes all volumes, then restarts through the PMU |
| `PMU POWEROFF` | flushes all volumes, then switches off |
| `PMU BATTERY` | PowerBook: AC adapter and battery state |

`NOFLUSH` with `RESTART` or `POWEROFF` skips the volume flush.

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
clock whenever it runs. Tried on one Mac mini G4.

`PMU RAW "8f 00"` sends the given bytes and prints the reply, for
finding out what a PMU answers (`NOLEN` leaves out the length byte,
`RLEN n` reads a fixed-length reply). A wrong command can switch the
machine off.

## Requirements

- AmigaOS 4.1 running on a G4 Mac with a PMU99 behind the VIA at
  MacIO + 0x16000. AmigaOS doesn't run on these machines as shipped;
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
