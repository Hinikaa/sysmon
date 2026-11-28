// Pure parsing/calculation over /proc-shaped text, no file or ncurses I/O.
// Kept separate from main.cpp so it can actually be unit tested: reading
// real /proc files and driving an ncurses screen aren't things a test
// binary can assert against, but the arithmetic on their contents is.
#pragma once

#include <cstddef>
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

// Parses the aggregate "cpu  ..." or per-core "cpuN ..." line from /proc/stat.
CpuTimes parse_cpu_line(const std::string &line);

// 0-100. Returns 0 if prev and curr have identical totals (first sample, or no time elapsed).
double cpu_percent(const CpuTimes &prev, const CpuTimes &curr);

struct CoreCpuTimes {
	std::string label;
	int core_id = 0;
	CpuTimes times;
};

struct SystemCpuStat {
	CpuTimes aggregate;
	std::vector<CoreCpuTimes> cores;
};

// Parses the full contents of /proc/stat for aggregate and per-core CPU counters.
SystemCpuStat parse_proc_stat(const std::string &contents);

// Computes 0-100 utilization percentage for each core between two samples.
std::vector<double> per_core_cpu_percents(const SystemCpuStat &prev, const SystemCpuStat &curr);

struct MemInfo {
	uint64_t total_kb = 0;
	uint64_t available_kb = 0;
	uint64_t swap_total_kb = 0;
	uint64_t swap_free_kb = 0;

	uint64_t used_kb() const { return total_kb > available_kb ? total_kb - available_kb : 0; }
	double used_percent() const { return total_kb == 0 ? 0.0 : 100.0 * used_kb() / total_kb; }

	uint64_t swap_used_kb() const {
		return swap_total_kb > swap_free_kb ? swap_total_kb - swap_free_kb : 0;
	}
	double swap_used_percent() const {
		return swap_total_kb == 0 ? 0.0 : 100.0 * swap_used_kb() / swap_total_kb;
	}
};

// Parses the full contents of /proc/meminfo.
MemInfo parse_meminfo(const std::string &contents);

struct LoadAvg {
	double one = 0.0;
	double five = 0.0;
	double fifteen = 0.0;
	int running_tasks = 0;
	int total_tasks = 0;
};

// Parses /proc/uptime and returns uptime in seconds.
double parse_uptime(const std::string &contents);

// Formats uptime seconds into a compact human-readable duration (e.g. "1h 22m 06s").
std::string format_uptime(double seconds);

// Parses /proc/loadavg.
LoadAvg parse_loadavg(const std::string &contents);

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

enum class SortKey {
	Cpu,
	Mem,
	Pid,
	Name,
};

struct ProcessEntry {
	int pid = 0;
	std::string name;
	double cpu_percent = 0.0;
	uint64_t rss_kb = 0;
};

// Filters entries (case-insensitive match on name or substring match on PID)
// and sorts them deterministically by the chosen key and direction.
std::vector<ProcessEntry> filter_and_sort_processes(
	const std::vector<ProcessEntry> &entries,
	const std::string &filter,
	SortKey sort_key,
	bool ascending);

struct SystemSnapshot {
	double aggregate_cpu_percent = 0.0;
	std::vector<double> core_cpu_percents;
	MemInfo mem;
	double uptime_seconds = 0.0;
	LoadAvg load;
	std::size_t total_processes = 0;
	std::vector<ProcessEntry> processes;
};

std::string json_escape(const std::string &s);
std::string format_snapshot_json(const SystemSnapshot &snap);
std::string format_snapshot_text(const SystemSnapshot &snap, bool use_color, int bar_width = 28);
