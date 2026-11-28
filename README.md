<div align="center">

<img src="logo.png" alt="sysmon logo" width="110" />

<h1>sysmon</h1>

<p>A fast, single-binary Linux system monitor in C++17 that reads <code>/proc</code> directly — interactive ncurses TUI when you want it, crisp snapshots and JSON when you pipe it.</p>

<p>
  <a href="https://github.com/Hinikaa/sysmon/actions/workflows/ci.yml"><img src="https://github.com/Hinikaa/sysmon/actions/workflows/ci.yml/badge.svg" alt="CI" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-9ece6a.svg" alt="License: MIT" /></a>
  <img src="https://img.shields.io/badge/C%2B%2B-17-7aa2f7.svg" alt="C++17" />
  <img src="https://img.shields.io/badge/platform-linux-7dcfff.svg" alt="Platform: Linux" />
</p>

![sysmon demo](demo.gif)

</div>

## What is sysmon?

`sysmon` is a minimal Linux system and process monitor built on the C++17 standard library and `ncurses`. It parses `/proc/stat`, `/proc/meminfo`, `/proc/uptime`, `/proc/loadavg`, and `/proc/[pid]/{stat,status}` directly with zero external runtime dependencies beyond `libncurses`.

- **Live interactive TUI**: aggregate and per-core CPU bars, memory and swap gauges, uptime and load averages, live `/` process filtering, and single-key sorting (`c`, `m`, `p`, `n`, `r`).
- **Scriptable CLI modes**: `--once` prints a clean formatted snapshot and exits `0`; `--json` emits structured machine-readable telemetry.
- **Honest CPU math**: process `CPU%` follows `top`'s one-core-second convention, so multi-threaded processes can exceed `100%`.

## Install

Requires a C++17 compiler (`g++` or `clang++`) and `ncurses` development headers (`libncurses-dev` on Debian/Ubuntu, `ncurses-devel` on Fedora/RHEL).

```sh
git clone https://github.com/Hinikaa/sysmon.git
cd sysmon
make
sudo make install   # installs to /usr/local/bin/sysmon (override with PREFIX=...)
```

Run the unit and CLI test suite:

```sh
make test
```

## Quick tour

Launch the interactive TUI with a custom refresh interval (in milliseconds):

```sh
sysmon -i 500
```

Print a single formatted snapshot without entering curses mode:

```sh
$ sysmon --once -n 6 --no-color
sysmon  up 1h 25m 51s  load 1.15 1.15 1.23  tasks 2/1682  procs 447
CPU  [#######---------------------]  23.4%  8 cores
C0   [##------------]  14.3%   C1   [##############] 100.0%
C2   [###-----------]  23.8%   C3   [#-------------]   9.5%
C4   [##------------]  13.6%   C5   [#-------------]   4.8%
C6   [#-------------]   4.8%   C7   [###-----------]  23.8%
MEM  [#############---------------]  45.8%  7291 / 15915 MiB
SWP  [----------------------------]   0.0%  0 / 3978 MiB

   PID    CPU%  RSS(MB)  NAME
  2519  100.0%      116  cc1plus
 32425   10.0%      590  agy
   752   10.0%      288  helium-browser
  6581    0.0%      543  helium-browser
  4534    0.0%      483  vesktop.bin
  6696    0.0%      482  helium-browser
```

Emit structured JSON for scripts, dashboards, or checks:

```sh
$ sysmon --once --json -n 2
{
  "uptime_seconds": 5151.8,
  "load_average": {
    "1m": 1.15,
    "5m": 1.15,
    "15m": 1.23,
    "running_tasks": 2,
    "total_tasks": 1682
  },
  "cpu": {
    "total_percent": 16.2,
    "cores_percent": [4.8, 23.8, 4.5, 0.0, 23.8, 4.8, 5.0, 60.0]
  },
  "memory": {
    "used_kb": 7424152,
    "available_kb": 8872924,
    "total_kb": 16297076,
    "used_percent": 45.6
  },
  "swap": {
    "used_kb": 0,
    "free_kb": 4074492,
    "total_kb": 4074492,
    "used_percent": 0.0
  },
  "process_count": 447,
  "processes": [
    {"pid": 32425, "name": "agy", "cpu_percent": 10.0, "rss_kb": 604264},
    {"pid": 3892, "name": "vesktop.bin", "cpu_percent": 5.0, "rss_kb": 256244}
  ]
}
```

## Options & reference

### CLI flags

| Flag | Description | Default |
| :--- | :--- | :--- |
| `-i`, `--interval MS` | Refresh / sample interval in milliseconds (`>= 10`) | `1000` (`200` in `--once`) |
| `-n`, `--limit COUNT` | Maximum number of top processes to display | `10` in `--once`/`--json`, screen height in TUI |
| `-s`, `--sort KEY` | Initial sort key: `cpu`, `mem`, `pid`, `name` | `cpu` |
| `--once` | Print a single formatted snapshot and exit `0` | off |
| `--json` | Print a single JSON snapshot and exit `0` | off |
| `--no-color` | Disable ANSI and ncurses colors (also honors `NO_COLOR`) | off |
| `-h`, `--help` | Show usage help and exit `0` | — |
| `-V`, `--version` | Show version and exit `0` | — |

### Interactive TUI keys

| Key | Action |
| :--- | :--- |
| `c` | Sort by `CPU%` (press again to reverse) |
| `m` | Sort by memory `RSS` (press again to reverse) |
| `p` | Sort by `PID` (press again to reverse) |
| `n` | Sort by process `NAME` (press again to reverse) |
| `r` | Reverse the current sort order |
| `/` | Enter live filter mode (matches name case-insensitively or PID; `Enter` keeps filter, `Esc` clears) |
| `q` | Quit |

## What sysmon doesn't do

`sysmon` intentionally stays small and read-only:

- **Linux only** — reads `/proc` directly rather than pulling in cross-platform abstraction layers for macOS, BSD, or Windows.
- **No process killing or renicing** — it observes your system without sending signals or changing priorities.
- **No disk, network, or GPU graphs** — focuses strictly on CPU, memory, swap, load, and processes.
- **No config files or plugins** — everything is controlled by CLI flags and single-key TUI shortcuts.

## How it compares

| Feature | `sysmon` | `top` | `htop` | `btop` |
| :--- | :---: | :---: | :---: | :---: |
| Single small C++17 binary (`~166 KB`) | Yes | Yes | ~300 KB | ~1 MB+ |
| Interactive sort & live `/` filter | Yes | Yes | Yes | Yes |
| Per-core CPU & memory/swap bars | Yes | Toggle | Yes | Yes |
| Non-interactive `--once` snapshot | Yes | `-b -n 1` | No | No |
| Native `--json` telemetry output | Yes | No | No | No |
| Zero config files | Yes | Optional | `~/.config` | `~/.config` |

## Under the hood

All `/proc` parsing, delta math, sorting, filtering, and snapshot formatting live in [`proc_stats.h`](proc_stats.h) and [`proc_stats.cpp`](proc_stats.cpp) with zero ncurses or filesystem I/O. That separation lets [`test_proc_stats.cpp`](test_proc_stats.cpp) exercise edge cases directly against synthetic `/proc` inputs — including process names containing spaces or nested parentheses like `weird (proc) name` in `/proc/[pid]/stat`.

[`main.cpp`](main.cpp) handles CLI parsing, reads `/proc`, drives the ncurses UI loop (separating input responsiveness from the CPU sampling window so typing in `/` filter mode never distorts CPU% deltas), and dispatches `--once` / `--json` snapshots.

## License

MIT — see [`LICENSE`](LICENSE).
