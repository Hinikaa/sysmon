#include "proc_stats.h"

#include <sstream>

CpuTimes parse_cpu_line(const std::string &line) {
	std::istringstream ss(line);
	std::string label;
	CpuTimes t;
	ss >> label >> t.user >> t.nice >> t.system >> t.idle >> t.iowait >> t.irq >> t.softirq >> t.steal;
	return t;
}

double cpu_percent(const CpuTimes &prev, const CpuTimes &curr) {
	uint64_t total_delta = curr.total() - prev.total();
	if (total_delta == 0) {
		return 0.0;
	}
	uint64_t idle_delta = curr.idle_total() - prev.idle_total();
	return 100.0 * static_cast<double>(total_delta - idle_delta) / static_cast<double>(total_delta);
}

MemInfo parse_meminfo(const std::string &contents) {
	std::map<std::string, uint64_t> fields;
	std::istringstream stream(contents);
	std::string line;
	while (std::getline(stream, line)) {
		std::istringstream ls(line);
		std::string key;
		uint64_t value;
		ls >> key >> value;
		if (!key.empty() && key.back() == ':') {
			key.pop_back();
		}
		fields[key] = value;
	}
	MemInfo info;
	info.total_kb = fields.count("MemTotal") ? fields["MemTotal"] : 0;
	info.available_kb = fields.count("MemAvailable") ? fields["MemAvailable"] : 0;
	return info;
}

ProcessSample parse_stat_line(const std::string &line) {
	ProcessSample sample;
	size_t open_paren = line.find('(');
	size_t close_paren = line.rfind(')');
	if (open_paren == std::string::npos || close_paren == std::string::npos) {
		return sample;
	}
	sample.pid = std::stoi(line.substr(0, open_paren));
	sample.name = line.substr(open_paren + 1, close_paren - open_paren - 1);

	// Fields after ')' start at "state" (field 3). utime is field 14,
	// stime is field 15, so 0-indexed from state they're at positions 11
	// and 12.
	std::istringstream rest(line.substr(close_paren + 2));
	std::string field;
	std::vector<std::string> fields;
	while (rest >> field) {
		fields.push_back(field);
	}
	if (fields.size() > 12) {
		uint64_t utime = std::stoull(fields[11]);
		uint64_t stime = std::stoull(fields[12]);
		sample.cpu_ticks = utime + stime;
	}
	return sample;
}

double process_cpu_percent(uint64_t prev_ticks, uint64_t curr_ticks, double elapsed_seconds, long clk_tck) {
	if (elapsed_seconds <= 0 || curr_ticks < prev_ticks) {
		return 0.0;
	}
	double delta_seconds = static_cast<double>(curr_ticks - prev_ticks) / static_cast<double>(clk_tck);
	return 100.0 * delta_seconds / elapsed_seconds;
}
