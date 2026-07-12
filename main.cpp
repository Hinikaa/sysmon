// curses TUI system monitor: aggregate CPU%, memory, and top processes by
// CPU usage, refreshed once a second. Linux only -- reads /proc directly
// rather than going through a portability library for three files.
#include <algorithm>
#include <chrono>
#include <dirent.h>
#include <fstream>
#include <map>
#include <ncurses.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "proc_stats.h"

static std::string read_file(const std::string &path) {
	std::ifstream f(path);
	std::ostringstream ss;
	ss << f.rdbuf();
	return ss.str();
}

static CpuTimes read_cpu_times() {
	std::ifstream f("/proc/stat");
	std::string line;
	std::getline(f, line);
	return parse_cpu_line(line);
}

static std::vector<ProcessSample> read_processes() {
	std::vector<ProcessSample> processes;
	DIR *dir = opendir("/proc");
	if (!dir) {
		return processes;
	}
	struct dirent *entry;
	while ((entry = readdir(dir)) != nullptr) {
		std::string name = entry->d_name;
		if (name.empty() || !std::all_of(name.begin(), name.end(), ::isdigit)) {
			continue;
		}
		std::string stat_path = "/proc/" + name + "/stat";
		std::ifstream f(stat_path);
		std::string line;
		if (!std::getline(f, line)) {
			continue;
		}
		ProcessSample sample = parse_stat_line(line);
		if (sample.pid == 0) {
			continue;
		}
		std::string status = read_file("/proc/" + name + "/status");
		std::istringstream ss(status);
		std::string sline;
		while (std::getline(ss, sline)) {
			if (sline.rfind("VmRSS:", 0) == 0) {
				std::istringstream ls(sline.substr(6));
				ls >> sample.rss_kb;
				break;
			}
		}
		processes.push_back(sample);
	}
	closedir(dir);
	return processes;
}

static void draw_bar(WINDOW *win, int y, int x, int width, double percent, const std::string &label) {
	int filled = static_cast<int>(width * percent / 100.0);
	filled = std::max(0, std::min(width, filled));
	mvwprintw(win, y, x, "%-6s [", label.c_str());
	for (int i = 0; i < width; i++) {
		waddch(win, i < filled ? '#' : '-');
	}
	wprintw(win, "] %5.1f%%", percent);
}

int main() {
	long clk_tck = sysconf(_SC_CLK_TCK);

	initscr();
	noecho();
	curs_set(0);
	timeout(1000);  // getch() blocks up to 1s, doubling as our refresh interval

	CpuTimes prev_cpu = read_cpu_times();
	std::map<int, uint64_t> prev_ticks;
	for (const auto &p : read_processes()) {
		prev_ticks[p.pid] = p.cpu_ticks;
	}
	auto prev_time = std::chrono::steady_clock::now();

	bool running = true;
	bool first_frame = true;  // seed sample and frame-1 sample are milliseconds apart;
	                          // dividing by that near-zero elapsed time would explode
	                          // the percentage, so frame 1 reports 0% instead of garbage
	while (running) {
		CpuTimes curr_cpu = read_cpu_times();
		double cpu_pct = first_frame ? 0.0 : cpu_percent(prev_cpu, curr_cpu);
		prev_cpu = curr_cpu;

		MemInfo mem = parse_meminfo(read_file("/proc/meminfo"));

		auto now = std::chrono::steady_clock::now();
		double elapsed = std::chrono::duration<double>(now - prev_time).count();
		prev_time = now;

		std::vector<ProcessSample> processes = read_processes();
		std::vector<std::pair<double, ProcessSample>> ranked;
		for (auto &p : processes) {
			uint64_t prev = prev_ticks.count(p.pid) ? prev_ticks[p.pid] : p.cpu_ticks;
			double pct = first_frame ? 0.0 : process_cpu_percent(prev, p.cpu_ticks, elapsed, clk_tck);
			ranked.push_back({pct, p});
		}
		std::map<int, uint64_t> new_prev_ticks;
		for (auto &p : processes) {
			new_prev_ticks[p.pid] = p.cpu_ticks;
		}
		prev_ticks = std::move(new_prev_ticks);

		std::sort(ranked.begin(), ranked.end(), [](auto &a, auto &b) { return a.first > b.first; });

		erase();
		int width = getmaxx(stdscr);
		int bar_width = std::max(10, width - 20);
		draw_bar(stdscr, 0, 0, bar_width, cpu_pct, "CPU");
		draw_bar(stdscr, 1, 0, bar_width, mem.used_percent(), "MEM");
		mvprintw(2, 0, "mem: %lu / %lu MB", mem.used_kb() / 1024, mem.total_kb / 1024);
		mvprintw(4, 0, "%6s %7s %8s  %s", "PID", "CPU%", "RSS(MB)", "NAME");

		int max_rows = getmaxy(stdscr) - 6;
		int row = 5;
		for (size_t i = 0; i < ranked.size() && static_cast<int>(i) < max_rows; i++) {
			auto &[pct, p] = ranked[i];
			mvprintw(row++, 0, "%6d %6.1f%% %8lu  %s", p.pid, pct, p.rss_kb / 1024, p.name.c_str());
		}
		mvprintw(getmaxy(stdscr) - 1, 0, "q to quit");
		refresh();

		first_frame = false;

		int ch = getch();
		if (ch == 'q' || ch == 'Q') {
			running = false;
		}
	}

	endwin();
	return 0;
}
