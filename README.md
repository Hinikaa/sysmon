# sysmon

curses TUI system monitor: aggregate CPU%, memory, and top processes by
CPU usage, refreshed once a second.

## Overview

Linux only, reads `/proc` directly rather than going through a portability
library for three files. The actual parsing and percentage math
(`proc_stats.cpp`) is separated from the ncurses rendering loop
(`main.cpp`) specifically so it can be unit tested with synthetic
`/proc`-shaped input, rather than only being checkable by eyeballing a
running terminal.

## Install

Requires `ncurses` development headers (`libncurses-dev` /
`ncurses-devel` depending on distro).

```
make
```

## Usage

```
./sysmon
```

Press `q` to quit.

## Example

```
CPU    [########------------------------------------------] 20.3%
MEM    [############################----------------------] 56.7%
mem: 9024 / 15915 MB

   PID    CPU%  RSS(MB)  NAME
 20595   116.4%     4416  java
105999    10.9%        3  sysmon
```

## Notes

- CPU% per process follows `top`'s convention: percentage of one core, so
  a multi-threaded process using several cores at once can read well over
  100%. That is correct, not a bug.
- The first rendered frame always shows 0% for CPU figures -- there isn't
  a previous sample with meaningful elapsed time yet to compute a delta
  against. It fills in correctly from the second frame onward.
- Not a `top`/`htop` replacement -- no sorting by memory, no per-core
  breakdown, no tree view. It's the subset that fits on one screen without
  a config file.

## License

MIT, see `LICENSE`.
