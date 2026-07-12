CXX ?= g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra

sysmon: main.cpp proc_stats.cpp proc_stats.h
	$(CXX) $(CXXFLAGS) -o sysmon main.cpp proc_stats.cpp -lncurses

test_proc_stats: test_proc_stats.cpp proc_stats.cpp proc_stats.h
	$(CXX) $(CXXFLAGS) -o test_proc_stats test_proc_stats.cpp proc_stats.cpp

test: test_proc_stats
	./test_proc_stats

clean:
	rm -f sysmon test_proc_stats

.PHONY: test clean
