CXX ?= g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wpedantic
PREFIX ?= /usr/local

all: sysmon

proc_stats.o: proc_stats.cpp proc_stats.h
	$(CXX) $(CXXFLAGS) -c -o $@ proc_stats.cpp

main.o: main.cpp proc_stats.h
	$(CXX) $(CXXFLAGS) -c -o $@ main.cpp

sysmon: main.o proc_stats.o
	$(CXX) $(CXXFLAGS) -o $@ main.o proc_stats.o -lncurses

test_proc_stats: test_proc_stats.cpp proc_stats.o proc_stats.h
	$(CXX) $(CXXFLAGS) -o $@ test_proc_stats.cpp proc_stats.o

test: sysmon test_proc_stats
	./test_proc_stats
	./sysmon --help | grep -q "Usage:"
	./sysmon --version | grep -q "^sysmon "
	./sysmon --once -n 3 -i 50 --no-color | grep -q "CPU "
	NO_COLOR=1 ./sysmon --once -n 2 -i 50 | awk '!/\x1b\[/' | grep -q "MEM "
	./sysmon --once --json -i 50 -n 2 | grep -q '"processes"'
	@if command -v python3 >/dev/null 2>&1; then \
		./sysmon --once --json -i 50 -n 2 | python3 -c 'import json,sys; d=json.load(sys.stdin); assert "cpu" in d and "memory" in d and "swap" in d and "load_average" in d and len(d["processes"])<=2'; \
	fi
	@if ./sysmon --definitely-invalid-flag 2>/dev/null; then exit 1; fi
	@echo "all tests passed"

install: sysmon
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 sysmon $(DESTDIR)$(PREFIX)/bin/sysmon

clean:
	rm -f sysmon test_proc_stats *.o

.PHONY: all test install clean
