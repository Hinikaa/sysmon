#include <cassert>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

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

static void test_parse_proc_stat_and_per_core() {
	std::string prev_text =
		"cpu  2000 0 500 17500 0 0 0 0\n"
		"cpu0 1000 0 250 8750 0 0 0 0\n"
		"cpu1 1000 0 250 8750 0 0 0 0\n"
		"intr 12345 0 0\n";
	std::string curr_text =
		"cpu  2400 0 600 19000 0 0 0 0\n"
		"cpu0 1300 0 300 9400 0 0 0 0\n"
		"cpu1 1100 0 300 9600 0 0 0 0\n"
		"ctxt 99999\n";

	SystemCpuStat prev = parse_proc_stat(prev_text);
	SystemCpuStat curr = parse_proc_stat(curr_text);
	assert(prev.cores.size() == 2);
	assert(curr.cores.size() == 2);
	assert(curr.cores[0].label == "cpu0");
	assert(curr.cores[1].core_id == 1);

	// Aggregate delta: +400 user +100 sys +1500 idle = +2000 total, 500 busy -> 25%
	assert(close(cpu_percent(prev.aggregate, curr.aggregate), 25.0));

	std::vector<double> cores = per_core_cpu_percents(prev, curr);
	assert(cores.size() == 2);
	// cpu0: +300 user +50 sys +650 idle = +1000 total, 350 busy -> 35%
	assert(close(cores[0], 35.0));
	// cpu1: +100 user +50 sys +850 idle = +1000 total, 150 busy -> 15%
	assert(close(cores[1], 15.0));
}

static void test_parse_meminfo() {
	std::string contents =
		"MemTotal:       16330000 kB\n"
		"MemFree:         2000000 kB\n"
		"MemAvailable:    6000000 kB\n"
		"Buffers:          500000 kB\n"
		"SwapTotal:       4000000 kB\n"
		"SwapFree:        3000000 kB\n";
	MemInfo mem = parse_meminfo(contents);
	assert(mem.total_kb == 16330000);
	assert(mem.available_kb == 6000000);
	assert(mem.used_kb() == 16330000 - 6000000);
	assert(close(mem.used_percent(), 100.0 * (16330000 - 6000000) / 16330000));
	assert(mem.swap_total_kb == 4000000);
	assert(mem.swap_free_kb == 3000000);
	assert(mem.swap_used_kb() == 1000000);
	assert(close(mem.swap_used_percent(), 25.0));

	MemInfo no_swap = parse_meminfo("MemTotal: 1000 kB\nMemAvailable: 500 kB\n");
	assert(no_swap.swap_used_kb() == 0);
	assert(no_swap.swap_used_percent() == 0.0);
}

static void test_parse_uptime_and_loadavg() {
	assert(close(parse_uptime("4926.71 36333.67\n"), 4926.71));
	assert(format_uptime(45) == "45s");
	assert(format_uptime(125) == "2m 05s");
	assert(format_uptime(4926.71) == "1h 22m 06s");
	assert(format_uptime(90061) == "1d 01h 01m");

	LoadAvg load = parse_loadavg("1.42 0.85 0.50 2/1024 29473\n");
	assert(close(load.one, 1.42));
	assert(close(load.five, 0.85));
	assert(close(load.fifteen, 0.50));
	assert(load.running_tasks == 2);
	assert(load.total_tasks == 1024);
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

static void test_filter_and_sort_processes() {
	std::vector<ProcessEntry> entries = {
		{300, "zsh", 1.5, 8192},
		{100, "Firefox", 45.2, 512000},
		{200, "clangd", 12.0, 1024000},
	};

	auto by_cpu = filter_and_sort_processes(entries, "", SortKey::Cpu, false);
	assert(by_cpu[0].pid == 100 && by_cpu[1].pid == 200 && by_cpu[2].pid == 300);

	auto by_mem = filter_and_sort_processes(entries, "", SortKey::Mem, false);
	assert(by_mem[0].pid == 200 && by_mem[1].pid == 100 && by_mem[2].pid == 300);

	auto by_pid = filter_and_sort_processes(entries, "", SortKey::Pid, true);
	assert(by_pid[0].pid == 100 && by_pid[1].pid == 200 && by_pid[2].pid == 300);

	auto by_name = filter_and_sort_processes(entries, "", SortKey::Name, true);
	assert(by_name[0].name == "clangd" && by_name[1].name == "Firefox" && by_name[2].name == "zsh");

	// Case-insensitive name filter
	auto filtered_name = filter_and_sort_processes(entries, "fire", SortKey::Cpu, false);
	assert(filtered_name.size() == 1 && filtered_name[0].pid == 100);

	// PID substring filter
	auto filtered_pid = filter_and_sort_processes(entries, "200", SortKey::Cpu, false);
	assert(filtered_pid.size() == 1 && filtered_pid[0].name == "clangd");
}

static void test_json_and_text_formatting() {
	assert(json_escape("a\"b\\c\n\t") == "a\\\"b\\\\c\\n\\t");

	SystemSnapshot snap;
	snap.aggregate_cpu_percent = 25.5;
	snap.core_cpu_percents = {30.0, 21.0};
	snap.mem.total_kb = 1024 * 1024;
	snap.mem.available_kb = 512 * 1024;
	snap.mem.swap_total_kb = 256 * 1024;
	snap.mem.swap_free_kb = 256 * 1024;
	snap.uptime_seconds = 3665.0;
	snap.load = {1.10, 0.90, 0.75, 1, 250};
	snap.total_processes = 250;
	snap.processes = {{42, "weird\"proc", 12.3, 65536}};

	std::string json = format_snapshot_json(snap);
	assert(json.find("\"total_percent\": 25.5") != std::string::npos);
	assert(json.find("\"cores_percent\": [30.0, 21.0]") != std::string::npos);
	assert(json.find("\"name\": \"weird\\\"proc\"") != std::string::npos);
	assert(json.find("\"rss_kb\": 65536") != std::string::npos);

	std::string plain = format_snapshot_text(snap, false, 20);
	assert(plain.find('\x1b') == std::string::npos);
	assert(plain.find("up 1h 01m 05s") != std::string::npos);
	assert(plain.find("CPU ") != std::string::npos);
	assert(plain.find("C0  ") != std::string::npos);
	assert(plain.find("MEM ") != std::string::npos);
	assert(plain.find("SWP ") != std::string::npos);
	assert(plain.find("weird\"proc") != std::string::npos);
}

int main() {
	test_parse_cpu_line();
	test_cpu_percent_from_two_samples();
	test_cpu_percent_no_elapsed_time();
	test_parse_proc_stat_and_per_core();
	test_parse_meminfo();
	test_parse_uptime_and_loadavg();
	test_parse_stat_line_simple_name();
	test_parse_stat_line_name_with_spaces_and_parens();
	test_process_cpu_percent();
	test_filter_and_sort_processes();
	test_json_and_text_formatting();
	std::cout << "ok" << std::endl;
	return 0;
}
