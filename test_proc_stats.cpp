#include <cassert>
#include <cmath>
#include <iostream>

#include "proc_stats.h"

static bool close(double a, double b, double eps = 0.01) { return std::fabs(a - b) < eps; }

static void test_parse_cpu_line() {
	CpuTimes t = parse_cpu_line("cpu  1000 200 300 8000 100 0 0 0");
	assert(t.user == 1000);
	assert(t.nice == 200);
	assert(t.system == 300);
	assert(t.idle == 8000);
	assert(t.iowait == 100);
	assert(t.total() == 1000 + 200 + 300 + 8000 + 100);
}

static void test_cpu_percent_from_two_samples() {
	// Over one interval: total grows by 1000 ticks, idle grows by 800 -> 20% busy.
	CpuTimes prev = parse_cpu_line("cpu  1000 0 0 8000 0 0 0 0");
	CpuTimes curr = parse_cpu_line("cpu  1100 0 100 8800 0 0 0 0");
	double pct = cpu_percent(prev, curr);
	assert(close(pct, 20.0));
}

static void test_cpu_percent_no_elapsed_time() {
	CpuTimes t = parse_cpu_line("cpu  1000 0 0 8000 0 0 0 0");
	assert(cpu_percent(t, t) == 0.0);
}

static void test_parse_meminfo() {
	std::string contents =
		"MemTotal:       16330000 kB\n"
		"MemFree:         2000000 kB\n"
		"MemAvailable:    6000000 kB\n"
		"Buffers:          500000 kB\n";
	MemInfo mem = parse_meminfo(contents);
	assert(mem.total_kb == 16330000);
	assert(mem.available_kb == 6000000);
	assert(mem.used_kb() == 16330000 - 6000000);
	assert(close(mem.used_percent(), 100.0 * (16330000 - 6000000) / 16330000));
}

static void test_parse_stat_line_simple_name() {
	// pid=1234, comm=(bash), state=S, ppid=1, ... utime=field14=500, stime=field15=200
	std::string line = "1234 (bash) S 1 1234 1234 0 -1 4194304 100 0 0 0 500 200 0 0 20 0 1 0 12345 0 0 0 0";
	ProcessSample s = parse_stat_line(line);
	assert(s.pid == 1234);
	assert(s.name == "bash");
	assert(s.cpu_ticks == 700);
}

static void test_parse_stat_line_name_with_spaces_and_parens() {
	// comm can itself contain parens/spaces, e.g. "(some (weird) name)" --
	// must find the *last* ')' to split correctly.
	std::string line = "42 (weird (proc) name) R 1 42 42 0 -1 0 0 0 0 0 10 20 0 0 20 0 1 0 0 0 0 0 0";
	ProcessSample s = parse_stat_line(line);
	assert(s.pid == 42);
	assert(s.name == "weird (proc) name");
	assert(s.cpu_ticks == 30);
}

static void test_process_cpu_percent() {
	// 100 ticks delta at 100 ticks/sec over 1 real second = 100% of one core.
	double pct = process_cpu_percent(0, 100, 1.0, 100);
	assert(close(pct, 100.0));

	// A process that lost ticks (pid reused between samples) reports 0, not negative.
	assert(process_cpu_percent(500, 100, 1.0, 100) == 0.0);
}

int main() {
	test_parse_cpu_line();
	test_cpu_percent_from_two_samples();
	test_cpu_percent_no_elapsed_time();
	test_parse_meminfo();
	test_parse_stat_line_simple_name();
	test_parse_stat_line_name_with_spaces_and_parens();
	test_process_cpu_percent();
	std::cout << "ok" << std::endl;
	return 0;
}
