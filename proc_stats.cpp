#include "proc_stats.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace {

std::string to_lower_ascii(const std::string &s) {
	std::string out;
	out.reserve(s.size());
	for (unsigned char c : s) {
		out.push_back(static_cast<char>(std::tolower(c)));
	}
	return out;
}

std::string format_double(double val, int precision) {
	std::ostringstream ss;
	ss << std::fixed << std::setprecision(precision) << val;
	return ss.str();
}

const char *percent_ansi_color(double pct) {
	if (pct >= 80.0) {
		return "\x1b[31m";
	}
	if (pct >= 50.0) {
		return "\x1b[33m";
	}
	return "\x1b[32m";
}

void append_text_bar(std::ostringstream &out,
                     const std::string &label,
                     int label_width,
                     int bar_width,
                     double percent,
                     bool use_color,
                     const std::string &suffix = "") {
	double clamped = std::max(0.0, std::min(100.0, percent));
	int filled = static_cast<int>(std::round(bar_width * clamped / 100.0));
	filled = std::max(0, std::min(bar_width, filled));

	if (use_color) {
		out << "\x1b[1;36m";
	}
	out << std::left << std::setw(label_width) << label << std::right;
	if (use_color) {
		out << "\x1b[0m";
	}

	out << (use_color ? " \x1b[90m[\x1b[0m" : " [");
	if (use_color && filled > 0) {
		out << percent_ansi_color(percent);
	}
	for (int i = 0; i < filled; ++i) {
		out << '#';
	}
	if (use_color) {
		out << "\x1b[90m";
	}
	for (int i = filled; i < bar_width; ++i) {
		out << '-';
	}
	if (use_color) {
		out << "]\x1b[0m ";
		out << percent_ansi_color(percent);
	} else {
		out << "] ";
	}
	out << std::setw(5) << std::fixed << std::setprecision(1) << percent << "%";
	if (use_color) {
		out << "\x1b[0m";
	}
	if (!suffix.empty()) {
		if (use_color) {
			out << "  \x1b[90m" << suffix << "\x1b[0m";
		} else {
			out << "  " << suffix;
		}
	}
}

}  // namespace

CpuTimes parse_cpu_line(const std::string &line) {
	std::istringstream ss(line);
	std::string label;
	CpuTimes t;
	ss >> label >> t.user >> t.nice >> t.system >> t.idle >> t.iowait >> t.irq >> t.softirq >> t.steal;
	return t;
}

double cpu_percent(const CpuTimes &prev, const CpuTimes &curr) {
	if (curr.total() <= prev.total()) {
		return 0.0;
	}
	uint64_t total_delta = curr.total() - prev.total();
	if (total_delta == 0) {
		return 0.0;
	}
	uint64_t idle_delta = curr.idle_total() >= prev.idle_total() ? curr.idle_total() - prev.idle_total() : 0;
	if (idle_delta > total_delta) {
		idle_delta = total_delta;
	}
	return 100.0 * static_cast<double>(total_delta - idle_delta) / static_cast<double>(total_delta);
}

SystemCpuStat parse_proc_stat(const std::string &contents) {
	SystemCpuStat stat;
	std::istringstream stream(contents);
	std::string line;
	bool got_aggregate = false;

	while (std::getline(stream, line)) {
		if (line.rfind("cpu", 0) != 0) {
			continue;
		}
		std::istringstream ls(line);
		std::string label;
		ls >> label;
		if (label == "cpu") {
			stat.aggregate = parse_cpu_line(line);
			got_aggregate = true;
		} else if (label.size() > 3 &&
		           std::all_of(label.begin() + 3, label.end(), [](unsigned char c) { return std::isdigit(c); })) {
			CoreCpuTimes core;
			core.label = label;
			try {
				core.core_id = std::stoi(label.substr(3));
			} catch (...) {
				core.core_id = static_cast<int>(stat.cores.size());
			}
			core.times = parse_cpu_line(line);
			stat.cores.push_back(core);
		}
	}
	if (!got_aggregate && !stat.cores.empty()) {
		for (const auto &c : stat.cores) {
			stat.aggregate.user += c.times.user;
			stat.aggregate.nice += c.times.nice;
			stat.aggregate.system += c.times.system;
			stat.aggregate.idle += c.times.idle;
			stat.aggregate.iowait += c.times.iowait;
			stat.aggregate.irq += c.times.irq;
			stat.aggregate.softirq += c.times.softirq;
			stat.aggregate.steal += c.times.steal;
		}
	}
	return stat;
}

std::vector<double> per_core_cpu_percents(const SystemCpuStat &prev, const SystemCpuStat &curr) {
	std::vector<double> out;
	out.reserve(curr.cores.size());
	std::map<int, CpuTimes> prev_by_id;
	for (const auto &c : prev.cores) {
		prev_by_id[c.core_id] = c.times;
	}
	for (const auto &c : curr.cores) {
		auto it = prev_by_id.find(c.core_id);
		if (it == prev_by_id.end()) {
			out.push_back(0.0);
		} else {
			out.push_back(cpu_percent(it->second, c.times));
		}
	}
	return out;
}

MemInfo parse_meminfo(const std::string &contents) {
	std::map<std::string, uint64_t> fields;
	std::istringstream stream(contents);
	std::string line;
	while (std::getline(stream, line)) {
		std::istringstream ls(line);
		std::string key;
		uint64_t value = 0;
		if (!(ls >> key >> value)) {
			continue;
		}
		if (!key.empty() && key.back() == ':') {
			key.pop_back();
		}
		fields[key] = value;
	}
	MemInfo info;
	info.total_kb = fields.count("MemTotal") ? fields["MemTotal"] : 0;
	info.available_kb = fields.count("MemAvailable") ? fields["MemAvailable"] : 0;
	info.swap_total_kb = fields.count("SwapTotal") ? fields["SwapTotal"] : 0;
	info.swap_free_kb = fields.count("SwapFree") ? fields["SwapFree"] : 0;
	return info;
}

double parse_uptime(const std::string &contents) {
	std::istringstream ss(contents);
	double up = 0.0;
	if (!(ss >> up) || up < 0.0) {
		return 0.0;
	}
	return up;
}

std::string format_uptime(double seconds) {
	if (seconds < 0.0) {
		seconds = 0.0;
	}
	uint64_t total_sec = static_cast<uint64_t>(seconds);
	uint64_t days = total_sec / 86400;
	uint64_t hours = (total_sec % 86400) / 3600;
	uint64_t mins = (total_sec % 3600) / 60;
	uint64_t secs = total_sec % 60;

	std::ostringstream ss;
	if (days > 0) {
		ss << days << "d " << std::setw(2) << std::setfill('0') << hours << "h "
		   << std::setw(2) << std::setfill('0') << mins << "m";
	} else if (hours > 0) {
		ss << hours << "h " << std::setw(2) << std::setfill('0') << mins << "m "
		   << std::setw(2) << std::setfill('0') << secs << "s";
	} else if (mins > 0) {
		ss << mins << "m " << std::setw(2) << std::setfill('0') << secs << "s";
	} else {
		ss << secs << "s";
	}
	return ss.str();
}

LoadAvg parse_loadavg(const std::string &contents) {
	LoadAvg avg;
	std::istringstream ss(contents);
	std::string tasks_token;
	if (!(ss >> avg.one >> avg.five >> avg.fifteen)) {
		return LoadAvg{};
	}
	if (ss >> tasks_token) {
		size_t slash = tasks_token.find('/');
		if (slash != std::string::npos) {
			try {
				avg.running_tasks = std::stoi(tasks_token.substr(0, slash));
				avg.total_tasks = std::stoi(tasks_token.substr(slash + 1));
			} catch (...) {
				avg.running_tasks = 0;
				avg.total_tasks = 0;
			}
		}
	}
	return avg;
}

ProcessSample parse_stat_line(const std::string &line) {
	ProcessSample sample;
	size_t open_paren = line.find('(');
	size_t close_paren = line.rfind(')');
	if (open_paren == std::string::npos || close_paren == std::string::npos || close_paren <= open_paren) {
		return sample;
	}
	try {
		sample.pid = std::stoi(line.substr(0, open_paren));
	} catch (...) {
		return ProcessSample{};
	}
	sample.name = line.substr(open_paren + 1, close_paren - open_paren - 1);

	// Fields after ')' start at "state" (field 3). utime is field 14,
	// stime is field 15, so 0-indexed from state they're at positions 11
	// and 12.
	if (close_paren + 2 > line.size()) {
		return sample;
	}
	std::istringstream rest(line.substr(close_paren + 2));
	std::string field;
	std::vector<std::string> fields;
	while (rest >> field) {
		fields.push_back(field);
	}
	if (fields.size() > 12) {
		try {
			uint64_t utime = std::stoull(fields[11]);
			uint64_t stime = std::stoull(fields[12]);
			sample.cpu_ticks = utime + stime;
		} catch (...) {
			sample.cpu_ticks = 0;
		}
	}
	return sample;
}

double process_cpu_percent(uint64_t prev_ticks, uint64_t curr_ticks, double elapsed_seconds, long clk_tck) {
	if (elapsed_seconds <= 0 || clk_tck <= 0 || curr_ticks < prev_ticks) {
		return 0.0;
	}
	double delta_seconds = static_cast<double>(curr_ticks - prev_ticks) / static_cast<double>(clk_tck);
	return 100.0 * delta_seconds / elapsed_seconds;
}

std::vector<ProcessEntry> filter_and_sort_processes(
	const std::vector<ProcessEntry> &entries,
	const std::string &filter,
	SortKey sort_key,
	bool ascending) {
	std::vector<ProcessEntry> result;
	result.reserve(entries.size());

	std::string needle = to_lower_ascii(filter);
	for (const auto &entry : entries) {
		if (needle.empty()) {
			result.push_back(entry);
			continue;
		}
		std::string hay_name = to_lower_ascii(entry.name);
		std::string hay_pid = std::to_string(entry.pid);
		if (hay_name.find(needle) != std::string::npos || hay_pid.find(needle) != std::string::npos) {
			result.push_back(entry);
		}
	}

	std::stable_sort(result.begin(), result.end(), [sort_key, ascending](const ProcessEntry &a, const ProcessEntry &b) {
		int cmp = 0;
		switch (sort_key) {
			case SortKey::Cpu:
				if (a.cpu_percent < b.cpu_percent) cmp = -1;
				else if (a.cpu_percent > b.cpu_percent) cmp = 1;
				break;
			case SortKey::Mem:
				if (a.rss_kb < b.rss_kb) cmp = -1;
				else if (a.rss_kb > b.rss_kb) cmp = 1;
				break;
			case SortKey::Pid:
				if (a.pid < b.pid) cmp = -1;
				else if (a.pid > b.pid) cmp = 1;
				break;
			case SortKey::Name: {
				std::string la = to_lower_ascii(a.name);
				std::string lb = to_lower_ascii(b.name);
				if (la < lb) cmp = -1;
				else if (la > lb) cmp = 1;
				break;
			}
		}
		if (cmp == 0) {
			if (sort_key == SortKey::Cpu && a.rss_kb != b.rss_kb) {
				return ascending ? (a.rss_kb < b.rss_kb) : (a.rss_kb > b.rss_kb);
			}
			if (sort_key == SortKey::Mem && a.cpu_percent != b.cpu_percent) {
				return ascending ? (a.cpu_percent < b.cpu_percent) : (a.cpu_percent > b.cpu_percent);
			}
			return a.pid < b.pid;
		}
		return ascending ? (cmp < 0) : (cmp > 0);
	});

	return result;
}

std::string json_escape(const std::string &s) {
	std::ostringstream ss;
	for (unsigned char c : s) {
		switch (c) {
			case '"': ss << "\\\""; break;
			case '\\': ss << "\\\\"; break;
			case '\b': ss << "\\b"; break;
			case '\f': ss << "\\f"; break;
			case '\n': ss << "\\n"; break;
			case '\r': ss << "\\r"; break;
			case '\t': ss << "\\t"; break;
			default:
				if (c < 0x20) {
					ss << "\\u00"
					   << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned int>(c)
					   << std::dec;
				} else {
					ss << static_cast<char>(c);
				}
				break;
		}
	}
	return ss.str();
}

std::string format_snapshot_json(const SystemSnapshot &snap) {
	std::ostringstream ss;
	ss << "{\n";
	ss << "  \"uptime_seconds\": " << format_double(snap.uptime_seconds, 1) << ",\n";
	ss << "  \"load_average\": {\n";
	ss << "    \"1m\": " << format_double(snap.load.one, 2) << ",\n";
	ss << "    \"5m\": " << format_double(snap.load.five, 2) << ",\n";
	ss << "    \"15m\": " << format_double(snap.load.fifteen, 2) << ",\n";
	ss << "    \"running_tasks\": " << snap.load.running_tasks << ",\n";
	ss << "    \"total_tasks\": " << snap.load.total_tasks << "\n";
	ss << "  },\n";
	ss << "  \"cpu\": {\n";
	ss << "    \"total_percent\": " << format_double(snap.aggregate_cpu_percent, 1) << ",\n";
	ss << "    \"cores_percent\": [";
	for (size_t i = 0; i < snap.core_cpu_percents.size(); ++i) {
		if (i > 0) {
			ss << ", ";
		}
		ss << format_double(snap.core_cpu_percents[i], 1);
	}
	ss << "]\n";
	ss << "  },\n";
	ss << "  \"memory\": {\n";
	ss << "    \"used_kb\": " << snap.mem.used_kb() << ",\n";
	ss << "    \"available_kb\": " << snap.mem.available_kb << ",\n";
	ss << "    \"total_kb\": " << snap.mem.total_kb << ",\n";
	ss << "    \"used_percent\": " << format_double(snap.mem.used_percent(), 1) << "\n";
	ss << "  },\n";
	ss << "  \"swap\": {\n";
	ss << "    \"used_kb\": " << snap.mem.swap_used_kb() << ",\n";
	ss << "    \"free_kb\": " << snap.mem.swap_free_kb << ",\n";
	ss << "    \"total_kb\": " << snap.mem.swap_total_kb << ",\n";
	ss << "    \"used_percent\": " << format_double(snap.mem.swap_used_percent(), 1) << "\n";
	ss << "  },\n";
	ss << "  \"process_count\": " << snap.total_processes << ",\n";
	ss << "  \"processes\": [";
	if (!snap.processes.empty()) {
		ss << "\n";
		for (size_t i = 0; i < snap.processes.size(); ++i) {
			const auto &p = snap.processes[i];
			ss << "    {\"pid\": " << p.pid
			   << ", \"name\": \"" << json_escape(p.name) << "\""
			   << ", \"cpu_percent\": " << format_double(p.cpu_percent, 1)
			   << ", \"rss_kb\": " << p.rss_kb
			   << "}";
			if (i + 1 < snap.processes.size()) {
				ss << ",";
			}
			ss << "\n";
		}
		ss << "  ";
	}
	ss << "]\n";
	ss << "}\n";
	return ss.str();
}

std::string format_snapshot_text(const SystemSnapshot &snap, bool use_color, int bar_width) {
	std::ostringstream ss;

	// Header
	if (use_color) {
		ss << "\x1b[1;32msysmon\x1b[0m"
		   << "  \x1b[90mup\x1b[0m " << format_uptime(snap.uptime_seconds)
		   << "  \x1b[90mload\x1b[0m "
		   << format_double(snap.load.one, 2) << " "
		   << format_double(snap.load.five, 2) << " "
		   << format_double(snap.load.fifteen, 2)
		   << "  \x1b[90mtasks\x1b[0m " << snap.load.running_tasks << "/" << snap.load.total_tasks
		   << "  \x1b[90mprocs\x1b[0m " << snap.total_processes << "\n";
	} else {
		ss << "sysmon"
		   << "  up " << format_uptime(snap.uptime_seconds)
		   << "  load " << format_double(snap.load.one, 2) << " "
		   << format_double(snap.load.five, 2) << " "
		   << format_double(snap.load.fifteen, 2)
		   << "  tasks " << snap.load.running_tasks << "/" << snap.load.total_tasks
		   << "  procs " << snap.total_processes << "\n";
	}

	// Aggregate CPU
	append_text_bar(ss, "CPU", 4, bar_width, snap.aggregate_cpu_percent, use_color,
	                std::to_string(snap.core_cpu_percents.size()) + " cores");
	ss << "\n";

	// Per-core CPU bars in 2 columns (or 4 columns for >8 cores)
	if (!snap.core_cpu_percents.empty()) {
		size_t cols = snap.core_cpu_percents.size() > 8 ? 4 : 2;
		int core_bar = cols == 4 ? 8 : 14;
		for (size_t i = 0; i < snap.core_cpu_percents.size(); ++i) {
			std::string lbl = "C" + std::to_string(i);
			append_text_bar(ss, lbl, 4, core_bar, snap.core_cpu_percents[i], use_color);
			if ((i + 1) % cols == 0 || i + 1 == snap.core_cpu_percents.size()) {
				ss << "\n";
			} else {
				ss << "   ";
			}
		}
	}

	// Memory & Swap
	std::string mem_suffix = std::to_string(snap.mem.used_kb() / 1024) + " / " +
	                         std::to_string(snap.mem.total_kb / 1024) + " MiB";
	append_text_bar(ss, "MEM", 4, bar_width, snap.mem.used_percent(), use_color, mem_suffix);
	ss << "\n";

	std::string swp_suffix = snap.mem.swap_total_kb == 0
	                             ? "none"
	                             : (std::to_string(snap.mem.swap_used_kb() / 1024) + " / " +
	                                std::to_string(snap.mem.swap_total_kb / 1024) + " MiB");
	append_text_bar(ss, "SWP", 4, bar_width, snap.mem.swap_used_percent(), use_color, swp_suffix);
	ss << "\n\n";

	// Process Table
	if (use_color) {
		ss << "\x1b[1;97m";
	}
	ss << std::setw(6) << "PID" << " " << std::setw(7) << "CPU%" << " " << std::setw(8) << "RSS(MB)" << "  NAME";
	if (use_color) {
		ss << "\x1b[0m";
	}
	ss << "\n";

	for (const auto &p : snap.processes) {
		if (use_color) {
			ss << "\x1b[90m" << std::setw(6) << p.pid << "\x1b[0m "
			   << percent_ansi_color(p.cpu_percent) << std::setw(6) << std::fixed << std::setprecision(1)
			   << p.cpu_percent << "%\x1b[0m "
			   << std::setw(8) << (p.rss_kb / 1024) << "  "
			   << p.name << "\n";
		} else {
			ss << std::setw(6) << p.pid << " "
			   << std::setw(6) << std::fixed << std::setprecision(1) << p.cpu_percent << "% "
			   << std::setw(8) << (p.rss_kb / 1024) << "  "
			   << p.name << "\n";
		}
	}

	return ss.str();
}
