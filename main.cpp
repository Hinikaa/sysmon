// curses TUI & CLI system monitor: aggregate & per-core CPU%, memory/swap,
// uptime, load average, and interactive sortable/filterable process table.
// Linux only -- reads /proc directly rather than going through a portability
// library for a few procfs files.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <ncurses.h>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "proc_stats.h"

namespace {

constexpr const char *SYSMON_VERSION = "0.2.0";

struct CliOptions {
	bool once = false;
	bool json = false;
	bool no_color = false;
	bool help = false;
	bool version = false;
	int interval_ms = 1000;
	bool interval_explicit = false;
	int limit = -1;  // -1 means default (10 for --once/--json, screen height for TUI)
	SortKey sort_key = SortKey::Cpu;
	bool sort_ascending = false;
};

bool default_ascending_for(SortKey key) {
	return key == SortKey::Pid || key == SortKey::Name;
}

bool parse_sort_key(const std::string &val, SortKey &out_key, bool &out_asc) {
	std::string lower;
	for (unsigned char c : val) {
		lower.push_back(static_cast<char>(std::tolower(c)));
	}
	if (lower == "cpu") {
		out_key = SortKey::Cpu;
	} else if (lower == "mem" || lower == "rss" || lower == "memory") {
		out_key = SortKey::Mem;
	} else if (lower == "pid") {
		out_key = SortKey::Pid;
	} else if (lower == "name" || lower == "cmd") {
		out_key = SortKey::Name;
	} else {
		return false;
	}
	out_asc = default_ascending_for(out_key);
	return true;
}

bool parse_positive_int(const std::string &s, int min_val, int &out) {
	if (s.empty()) {
		return false;
	}
	for (unsigned char c : s) {
		if (!std::isdigit(c)) {
			return false;
		}
	}
	try {
		long v = std::stol(s);
		if (v < min_val || v > 3600000) {
			return false;
		}
		out = static_cast<int>(v);
		return true;
	} catch (...) {
		return false;
	}
}

void print_help(std::ostream &os) {
	os << "sysmon " << SYSMON_VERSION << " - lightweight Linux /proc system monitor\n\n"
	   << "Usage:\n"
	   << "  sysmon [OPTIONS]\n\n"
	   << "Options:\n"
	   << "  -i, --interval MS    Refresh / sample interval in milliseconds (default: 1000, once: 200)\n"
	   << "  -n, --limit COUNT    Limit displayed/output top processes (default: 10 in --once/--json)\n"
	   << "  -s, --sort KEY       Initial sort key: cpu, mem, pid, name (default: cpu)\n"
	   << "      --once           Print a single formatted snapshot and exit\n"
	   << "      --json           Print a single JSON snapshot and exit\n"
	   << "      --no-color       Disable terminal colors (also honors NO_COLOR)\n"
	   << "  -h, --help           Show this help message and exit\n"
	   << "  -V, --version        Show version and exit\n\n"
	   << "Interactive TUI keys:\n"
	   << "  c / m / p / n        Sort by CPU%, Memory, PID, or Name (press again to reverse)\n"
	   << "  r                    Reverse current sort order\n"
	   << "  /                    Live filter processes by name or PID (Enter keep, Esc clear)\n"
	   << "  q                    Quit\n";
}

bool parse_cli(int argc, char **argv, CliOptions &opts, std::string &err_msg) {
	const char *no_color_env = std::getenv("NO_COLOR");
	if (no_color_env != nullptr && no_color_env[0] != '\0') {
		opts.no_color = true;
	}

	auto next_val = [&](int &idx, const std::string &flag, std::string &val) -> bool {
		size_t eq = flag.find('=');
		if (eq != std::string::npos) {
			val = flag.substr(eq + 1);
			return true;
		}
		if (idx + 1 >= argc) {
			err_msg = "missing value for option " + flag;
			return false;
		}
		val = argv[++idx];
		return true;
	};

	for (int i = 1; i < argc; ++i) {
		std::string arg = argv[i];
		if (arg == "-h" || arg == "--help") {
			opts.help = true;
			return true;
		}
		if (arg == "-V" || arg == "--version") {
			opts.version = true;
			return true;
		}
		if (arg == "--once") {
			opts.once = true;
			continue;
		}
		if (arg == "--json") {
			opts.json = true;
			opts.once = true;
			continue;
		}
		if (arg == "--no-color") {
			opts.no_color = true;
			continue;
		}
		if (arg == "-i" || arg == "--interval" || arg.rfind("--interval=", 0) == 0) {
			std::string val;
			if (!next_val(i, arg, val)) {
				return false;
			}
			if (!parse_positive_int(val, 10, opts.interval_ms)) {
				err_msg = "invalid interval (expected integer >= 10 ms): " + val;
				return false;
			}
			opts.interval_explicit = true;
			continue;
		}
		if (arg.size() > 2 && arg.rfind("-i", 0) == 0 && std::isdigit(static_cast<unsigned char>(arg[2]))) {
			if (!parse_positive_int(arg.substr(2), 10, opts.interval_ms)) {
				err_msg = "invalid interval (expected integer >= 10 ms): " + arg.substr(2);
				return false;
			}
			opts.interval_explicit = true;
			continue;
		}
		if (arg == "-n" || arg == "--limit" || arg.rfind("--limit=", 0) == 0) {
			std::string val;
			if (!next_val(i, arg, val)) {
				return false;
			}
			if (!parse_positive_int(val, 0, opts.limit)) {
				err_msg = "invalid limit (expected non-negative integer): " + val;
				return false;
			}
			continue;
		}
		if (arg.size() > 2 && arg.rfind("-n", 0) == 0 && std::isdigit(static_cast<unsigned char>(arg[2]))) {
			if (!parse_positive_int(arg.substr(2), 0, opts.limit)) {
				err_msg = "invalid limit (expected non-negative integer): " + arg.substr(2);
				return false;
			}
			continue;
		}
		if (arg == "-s" || arg == "--sort" || arg.rfind("--sort=", 0) == 0) {
			std::string val;
			if (!next_val(i, arg, val)) {
				return false;
			}
			if (!parse_sort_key(val, opts.sort_key, opts.sort_ascending)) {
				err_msg = "invalid sort key (expected cpu, mem, pid, or name): " + val;
				return false;
			}
			continue;
		}
		err_msg = "unknown option: " + arg;
		return false;
	}
	return true;
}

std::string read_proc_file(const std::string &path) {
	std::ifstream f(path);
	if (!f) {
		return "";
	}
	std::ostringstream ss;
	ss << f.rdbuf();
	return ss.str();
}

std::vector<ProcessSample> read_processes() {
	std::vector<ProcessSample> processes;
	DIR *dir = opendir("/proc");
	if (!dir) {
		return processes;
	}
	struct dirent *entry;
	while ((entry = readdir(dir)) != nullptr) {
		std::string name = entry->d_name;
		if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c); })) {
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
		std::string status = read_proc_file("/proc/" + name + "/status");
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

std::vector<ProcessEntry> build_process_entries(const std::vector<ProcessSample> &samples,
                                                const std::map<int, uint64_t> &prev_ticks,
                                                double elapsed_seconds,
                                                long clk_tck,
                                                bool first_frame) {
	std::vector<ProcessEntry> entries;
	entries.reserve(samples.size());
	for (const auto &p : samples) {
		auto it = prev_ticks.find(p.pid);
		uint64_t prev = (it != prev_ticks.end()) ? it->second : p.cpu_ticks;
		double pct = first_frame ? 0.0 : process_cpu_percent(prev, p.cpu_ticks, elapsed_seconds, clk_tck);
		entries.push_back(ProcessEntry{p.pid, p.name, pct, p.rss_kb});
	}
	return entries;
}

SystemSnapshot collect_once_snapshot(const CliOptions &opts, long clk_tck) {
	int sample_ms = opts.interval_explicit ? opts.interval_ms : 200;

	SystemCpuStat prev_cpu = parse_proc_stat(read_proc_file("/proc/stat"));
	std::map<int, uint64_t> prev_ticks;
	for (const auto &p : read_processes()) {
		prev_ticks[p.pid] = p.cpu_ticks;
	}
	auto t0 = std::chrono::steady_clock::now();

	std::this_thread::sleep_for(std::chrono::milliseconds(sample_ms));

	auto t1 = std::chrono::steady_clock::now();
	double elapsed = std::chrono::duration<double>(t1 - t0).count();

	SystemCpuStat curr_cpu = parse_proc_stat(read_proc_file("/proc/stat"));
	std::vector<ProcessSample> samples = read_processes();

	SystemSnapshot snap;
	snap.aggregate_cpu_percent = cpu_percent(prev_cpu.aggregate, curr_cpu.aggregate);
	snap.core_cpu_percents = per_core_cpu_percents(prev_cpu, curr_cpu);
	snap.mem = parse_meminfo(read_proc_file("/proc/meminfo"));
	snap.uptime_seconds = parse_uptime(read_proc_file("/proc/uptime"));
	snap.load = parse_loadavg(read_proc_file("/proc/loadavg"));
	snap.total_processes = samples.size();

	std::vector<ProcessEntry> entries = build_process_entries(samples, prev_ticks, elapsed, clk_tck, false);
	std::vector<ProcessEntry> sorted = filter_and_sort_processes(entries, "", opts.sort_key, opts.sort_ascending);
	size_t limit = opts.limit >= 0 ? static_cast<size_t>(opts.limit) : 10;
	if (sorted.size() > limit) {
		sorted.resize(limit);
	}
	snap.processes = std::move(sorted);
	return snap;
}

// ncurses color pairs
enum ColorPairs {
	PAIR_ACCENT = 1,
	PAIR_WARN = 2,
	PAIR_CRIT = 3,
	PAIR_LABEL = 4,
	PAIR_MUTED = 5,
};

int color_pair_for_percent(double pct) {
	if (pct >= 80.0) {
		return PAIR_CRIT;
	}
	if (pct >= 50.0) {
		return PAIR_WARN;
	}
	return PAIR_ACCENT;
}

void draw_tui_bar(WINDOW *win,
                  int y,
                  int x,
                  int bar_width,
                  double percent,
                  const std::string &label,
                  int label_width,
                  bool use_color,
                  const std::string &suffix = "") {
	double clamped = std::max(0.0, std::min(100.0, percent));
	int filled = static_cast<int>(bar_width * clamped / 100.0 + 0.5);
	filled = std::max(0, std::min(bar_width, filled));

	if (use_color) wattron(win, COLOR_PAIR(PAIR_LABEL) | A_BOLD);
	mvwprintw(win, y, x, "%-*s", label_width, label.c_str());
	if (use_color) wattroff(win, COLOR_PAIR(PAIR_LABEL) | A_BOLD);

	if (use_color) wattron(win, COLOR_PAIR(PAIR_MUTED));
	waddstr(win, " [");
	if (use_color) wattroff(win, COLOR_PAIR(PAIR_MUTED));

	int pct_pair = color_pair_for_percent(percent);
	if (use_color) wattron(win, COLOR_PAIR(pct_pair));
	for (int i = 0; i < filled; ++i) {
		waddch(win, '#');
	}
	if (use_color) wattroff(win, COLOR_PAIR(pct_pair));

	if (use_color) wattron(win, COLOR_PAIR(PAIR_MUTED));
	for (int i = filled; i < bar_width; ++i) {
		waddch(win, '-');
	}
	waddstr(win, "] ");
	if (use_color) wattroff(win, COLOR_PAIR(PAIR_MUTED));

	if (use_color) wattron(win, COLOR_PAIR(pct_pair));
	wprintw(win, "%5.1f%%", percent);
	if (use_color) wattroff(win, COLOR_PAIR(pct_pair));

	if (!suffix.empty()) {
		if (use_color) wattron(win, COLOR_PAIR(PAIR_MUTED));
		wprintw(win, "  %s", suffix.c_str());
		if (use_color) wattroff(win, COLOR_PAIR(PAIR_MUTED));
	}
}

void render_tui(const SystemSnapshot &snap,
                const std::vector<ProcessEntry> &all_entries,
                const CliOptions &opts,
                SortKey sort_key,
                bool sort_asc,
                const std::string &filter_text,
                bool filter_mode,
                bool use_color) {
	erase();
	int maxy = 0, maxx = 0;
	getmaxyx(stdscr, maxy, maxx);
	if (maxy < 6 || maxx < 24) {
		mvprintw(0, 0, "Terminal too small");
		refresh();
		return;
	}

	int row = 0;
	// Line 0: Header
	if (use_color) wattron(stdscr, COLOR_PAIR(PAIR_ACCENT) | A_BOLD);
	mvprintw(row, 0, "sysmon");
	if (use_color) wattroff(stdscr, COLOR_PAIR(PAIR_ACCENT) | A_BOLD);

	std::ostringstream hdr;
	hdr << "  up " << format_uptime(snap.uptime_seconds)
	    << "  load " << std::fixed << std::setprecision(2)
	    << snap.load.one << " " << snap.load.five << " " << snap.load.fifteen
	    << "  tasks " << snap.load.running_tasks << "/" << snap.load.total_tasks
	    << "  " << opts.interval_ms << "ms";
	std::string hdr_str = hdr.str();
	if (static_cast<int>(hdr_str.size()) + 7 < maxx) {
		if (use_color) wattron(stdscr, COLOR_PAIR(PAIR_MUTED));
		printw("%s", hdr_str.c_str());
		if (use_color) wattroff(stdscr, COLOR_PAIR(PAIR_MUTED));
	}
	++row;

	int full_bar = std::max(10, std::min(40, maxx - 36));
	if (row < maxy - 2) {
		std::string cores_suffix = std::to_string(snap.core_cpu_percents.size()) + " cores";
		draw_tui_bar(stdscr, row++, 0, full_bar, snap.aggregate_cpu_percent, "CPU", 4, use_color, cores_suffix);
	}

	// Per-core bars if enough vertical space
	if (!snap.core_cpu_percents.empty() && maxy >= 12) {
		size_t ncores = snap.core_cpu_percents.size();
		size_t cols = 1;
		if (maxx >= 86 && ncores > 8) {
			cols = 4;
		} else if (maxx >= 54 && ncores > 1) {
			cols = 2;
		}
		int core_rows_needed = static_cast<int>((ncores + cols - 1) / cols);
		// Reserve at least 6 rows for mem, swap, table header, 1+ procs, footer
		if (row + core_rows_needed <= maxy - 6) {
			int col_width = std::max(18, (maxx - 2) / static_cast<int>(cols));
			int core_bar = std::max(6, std::min(16, col_width - 15));
			for (size_t i = 0; i < ncores; ++i) {
				int r = row + static_cast<int>(i / cols);
				int c = static_cast<int>(i % cols) * col_width;
				std::string lbl = "C" + std::to_string(i);
				draw_tui_bar(stdscr, r, c, core_bar, snap.core_cpu_percents[i], lbl, 4, use_color);
			}
			row += core_rows_needed;
		}
	}

	if (row < maxy - 2) {
		std::string mem_suffix = std::to_string(snap.mem.used_kb() / 1024) + " / " +
		                         std::to_string(snap.mem.total_kb / 1024) + " MiB";
		draw_tui_bar(stdscr, row++, 0, full_bar, snap.mem.used_percent(), "MEM", 4, use_color, mem_suffix);
	}
	if (row < maxy - 2) {
		std::string swp_suffix = snap.mem.swap_total_kb == 0
		                             ? "none"
		                             : (std::to_string(snap.mem.swap_used_kb() / 1024) + " / " +
		                                std::to_string(snap.mem.swap_total_kb / 1024) + " MiB");
		draw_tui_bar(stdscr, row++, 0, full_bar, snap.mem.swap_used_percent(), "SWP", 4, use_color, swp_suffix);
	}

	++row;  // spacer

	auto sort_marker = [&](SortKey k) -> const char * {
		if (sort_key != k) return " ";
		return sort_asc ? "^" : "v";
	};

	if (row < maxy - 1) {
		if (use_color) attron(A_BOLD);
		mvprintw(row++, 0, "%5s%s %6s%s %7s%s  NAME%s",
		         "PID", sort_marker(SortKey::Pid),
		         "CPU%", sort_marker(SortKey::Cpu),
		         "RSS(MB)", sort_marker(SortKey::Mem),
		         sort_marker(SortKey::Name));
		if (use_color) attroff(A_BOLD);
	}

	std::vector<ProcessEntry> visible = filter_and_sort_processes(all_entries, filter_text, sort_key, sort_asc);
	if (opts.limit >= 0 && visible.size() > static_cast<size_t>(opts.limit)) {
		visible.resize(static_cast<size_t>(opts.limit));
	}

	int max_proc_rows = std::max(0, (maxy - 1) - row);
	for (size_t i = 0; i < visible.size() && static_cast<int>(i) < max_proc_rows; ++i) {
		const auto &p = visible[i];
		if (use_color) attron(COLOR_PAIR(PAIR_MUTED));
		mvprintw(row, 0, "%6d ", p.pid);
		if (use_color) attroff(COLOR_PAIR(PAIR_MUTED));

		int p_pair = color_pair_for_percent(p.cpu_percent);
		if (use_color) attron(COLOR_PAIR(p_pair));
		printw("%6.1f%% ", p.cpu_percent);
		if (use_color) attroff(COLOR_PAIR(p_pair));

		int name_col = 25;
		int max_name = std::max(1, maxx - name_col - 1);
		std::string pname = p.name;
		if (static_cast<int>(pname.size()) > max_name) {
			pname = pname.substr(0, static_cast<size_t>(max_name));
		}
		printw("%8lu  %s", static_cast<unsigned long>(p.rss_kb / 1024), pname.c_str());
		++row;
	}

	// Footer
	int footer_y = maxy - 1;
	if (filter_mode) {
		if (use_color) attron(COLOR_PAIR(PAIR_ACCENT) | A_BOLD);
		mvprintw(footer_y, 0, "/%s_", filter_text.c_str());
		if (use_color) attroff(COLOR_PAIR(PAIR_ACCENT) | A_BOLD);
		if (use_color) attron(COLOR_PAIR(PAIR_MUTED));
		printw("  (Enter: keep, Esc: clear)  [%zu/%zu]", visible.size(), all_entries.size());
		if (use_color) attroff(COLOR_PAIR(PAIR_MUTED));
	} else {
		if (use_color) attron(COLOR_PAIR(PAIR_MUTED));
		mvprintw(footer_y, 0, "[c]pu [m]em [p]id [n]ame [r]ev [/]filter [q]uit");
		if (!filter_text.empty()) {
			printw(" | filter: \"%s\" (Esc clear, %zu/%zu)",
			       filter_text.c_str(), visible.size(), all_entries.size());
		}
		if (use_color) attroff(COLOR_PAIR(PAIR_MUTED));
	}

	refresh();
}

int run_tui(const CliOptions &opts, long clk_tck) {
	initscr();
	cbreak();
	noecho();
	curs_set(0);
	keypad(stdscr, TRUE);
	set_escdelay(25);
	timeout(50);

	bool use_color = false;
	if (!opts.no_color && has_colors()) {
		start_color();
		use_default_colors();
		init_pair(PAIR_ACCENT, COLOR_GREEN, -1);
		init_pair(PAIR_WARN, COLOR_YELLOW, -1);
		init_pair(PAIR_CRIT, COLOR_RED, -1);
		init_pair(PAIR_LABEL, COLOR_CYAN, -1);
		init_pair(PAIR_MUTED, COLOR_WHITE, -1);
		use_color = true;
	}

	SystemCpuStat prev_cpu = parse_proc_stat(read_proc_file("/proc/stat"));
	std::map<int, uint64_t> prev_ticks;
	for (const auto &p : read_processes()) {
		prev_ticks[p.pid] = p.cpu_ticks;
	}
	auto prev_sample_time = std::chrono::steady_clock::now();
	auto next_sample_time = prev_sample_time;  // Sample frame 1 immediately (0% CPU seed)

	SortKey sort_key = opts.sort_key;
	bool sort_asc = opts.sort_ascending;
	std::string filter_text;
	bool filter_mode = false;
	bool first_frame = true;
	bool need_redraw = true;

	SystemSnapshot snap;
	std::vector<ProcessEntry> all_entries;

	bool running = true;
	while (running) {
		auto now = std::chrono::steady_clock::now();
		if (now >= next_sample_time) {
			SystemCpuStat curr_cpu = parse_proc_stat(read_proc_file("/proc/stat"));
			snap.aggregate_cpu_percent = first_frame ? 0.0 : cpu_percent(prev_cpu.aggregate, curr_cpu.aggregate);
			if (first_frame) {
				snap.core_cpu_percents.assign(curr_cpu.cores.size(), 0.0);
			} else {
				snap.core_cpu_percents = per_core_cpu_percents(prev_cpu, curr_cpu);
			}
			prev_cpu = curr_cpu;

			snap.mem = parse_meminfo(read_proc_file("/proc/meminfo"));
			snap.uptime_seconds = parse_uptime(read_proc_file("/proc/uptime"));
			snap.load = parse_loadavg(read_proc_file("/proc/loadavg"));

			double elapsed = std::chrono::duration<double>(now - prev_sample_time).count();
			prev_sample_time = now;

			std::vector<ProcessSample> processes = read_processes();
			snap.total_processes = processes.size();
			all_entries = build_process_entries(processes, prev_ticks, elapsed, clk_tck, first_frame);

			std::map<int, uint64_t> new_prev_ticks;
			for (const auto &p : processes) {
				new_prev_ticks[p.pid] = p.cpu_ticks;
			}
			prev_ticks = std::move(new_prev_ticks);

			first_frame = false;
			next_sample_time = now + std::chrono::milliseconds(opts.interval_ms);
			need_redraw = true;
		}

		if (need_redraw) {
			render_tui(snap, all_entries, opts, sort_key, sort_asc, filter_text, filter_mode, use_color);
			need_redraw = false;
		}

		int ch = getch();
		if (ch == ERR) {
			continue;
		}
		if (ch == KEY_RESIZE) {
			need_redraw = true;
			continue;
		}

		if (filter_mode) {
			if (ch == 27) {  // Esc: clear filter and exit filter mode
				filter_text.clear();
				filter_mode = false;
				need_redraw = true;
			} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
				filter_mode = false;
				need_redraw = true;
			} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				if (!filter_text.empty()) {
					filter_text.pop_back();
					need_redraw = true;
				}
			} else if (ch >= 32 && ch <= 126 && filter_text.size() < 48) {
				filter_text.push_back(static_cast<char>(ch));
				need_redraw = true;
			}
			continue;
		}

		auto toggle_sort = [&](SortKey target) {
			if (sort_key == target) {
				sort_asc = !sort_asc;
			} else {
				sort_key = target;
				sort_asc = default_ascending_for(target);
			}
			need_redraw = true;
		};

		switch (ch) {
			case 'q':
			case 'Q':
				running = false;
				break;
			case 'c':
			case 'C':
				toggle_sort(SortKey::Cpu);
				break;
			case 'm':
			case 'M':
				toggle_sort(SortKey::Mem);
				break;
			case 'p':
			case 'P':
				toggle_sort(SortKey::Pid);
				break;
			case 'n':
			case 'N':
				toggle_sort(SortKey::Name);
				break;
			case 'r':
			case 'R':
				sort_asc = !sort_asc;
				need_redraw = true;
				break;
			case '/':
				filter_mode = true;
				need_redraw = true;
				break;
			case 27:  // Esc clears active filter if set
				if (!filter_text.empty()) {
					filter_text.clear();
					need_redraw = true;
				}
				break;
			default:
				break;
		}
	}

	endwin();
	return 0;
}

}  // namespace

int main(int argc, char **argv) {
	CliOptions opts;
	std::string err_msg;
	if (!parse_cli(argc, argv, opts, err_msg)) {
		std::cerr << "sysmon: " << err_msg << "\n"
		          << "Try 'sysmon --help' for more information.\n";
		return 1;
	}

	if (opts.help) {
		print_help(std::cout);
		return 0;
	}
	if (opts.version) {
		std::cout << "sysmon " << SYSMON_VERSION << "\n";
		return 0;
	}

	long clk_tck = sysconf(_SC_CLK_TCK);
	if (clk_tck <= 0) {
		clk_tck = 100;
	}

	if (opts.once) {
		SystemSnapshot snap = collect_once_snapshot(opts, clk_tck);
		if (opts.json) {
			std::cout << format_snapshot_json(snap);
		} else {
			std::cout << format_snapshot_text(snap, !opts.no_color);
		}
		return 0;
	}

	return run_tui(opts, clk_tck);
}
