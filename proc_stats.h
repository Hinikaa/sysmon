// Pure parsing/calculation over /proc-shaped text, no file or ncurses I/O.
// Kept separate from main.cpp so it can actually be unit tested: reading
// real /proc files and driving an ncurses screen aren't things a test
// binary can assert against, but the arithmetic on their contents is.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct CpuTimes {
	uint64_t user = 0, nice = 0, system = 0, idle = 0;
	uint64_t iowait = 0, irq = 0, softirq = 0, steal = 0;

	uint64_t total() const { return user + nice + system + idle + iowait + irq + softirq + steal; }
	uint64_t idle_total() const { return idle + iowait; }
};

// Parses the aggregate "cpu  ..." line from /proc/stat (not a per-core "cpuN" line).
CpuTimes parse_cpu_line(const std::string &line);

// 0-100. Returns 0 if prev and curr have identical totals (first sample, or no time elapsed).
double cpu_percent(const CpuTimes &prev, const CpuTimes &curr);

struct MemInfo {
	uint64_t total_kb = 0;
	uint64_t available_kb = 0;

	uint64_t used_kb() const { return total_kb > available_kb ? total_kb - available_kb : 0; }
	double used_percent() const { return total_kb == 0 ? 0.0 : 100.0 * used_kb() / total_kb; }
};

// Parses the full contents of /proc/meminfo.
MemInfo parse_meminfo(const std::string &contents);

struct ProcessSample {
	int pid = 0;
	std::string name;
	uint64_t cpu_ticks = 0;  // utime + stime
	uint64_t rss_kb = 0;
};

// Parses one line of /proc/[pid]/stat. comm is wrapped in parens and may
// contain spaces or even parens itself, so this looks for the *last* ')'
// rather than splitting naively on whitespace.
ProcessSample parse_stat_line(const std::string &line);

// cpu% attributed to one core-second, matching top's convention (a
// multi-threaded process using multiple cores can read over 100%).
double process_cpu_percent(uint64_t prev_ticks, uint64_t curr_ticks, double elapsed_seconds, long clk_tck);
