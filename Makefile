CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -pedantic -O2 -Iinclude -pthread
TSAN_CXXFLAGS := -std=c++17 -Wall -Wextra -pedantic -fsanitize=thread -g -O1 -Iinclude -pthread
LDFLAGS := -pthread
UI_LDFLAGS := -lncurses

HEADERS := $(wildcard include/*.hpp)
LOGGEN_SRC := src/loggen.cpp
BENCH_SRC := src/benchmark.cpp
LOGPULSE_SRC := $(filter-out $(LOGGEN_SRC) $(BENCH_SRC),$(wildcard src/*.cpp))
LOGPULSE_OBJ := $(LOGPULSE_SRC:.cpp=.o)

.PHONY: all gen run run-vivo bench clean tsan valgrind

all: logpulse loggen bench_logpulse

logpulse: $(LOGPULSE_OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS) $(UI_LDFLAGS)

loggen: $(LOGGEN_SRC)
	$(CXX) $(CXXFLAGS) -o $@ $< $(LDFLAGS)

bench_logpulse: $(BENCH_SRC)
	$(CXX) $(CXXFLAGS) -o $@ $< $(LDFLAGS)

src/%.o: src/%.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

gen: loggen
	mkdir -p logs && ./loggen -n 1000000 logs/access.log

run: logpulse
	./logpulse -m lote -t 4 logs/access.log

run-vivo: logpulse
	./logpulse -m vivo -t 4 logs/access.log

bench: all
	./scripts/benchmark.sh

tsan: logpulse_tsan

logpulse_tsan: $(LOGPULSE_SRC) $(HEADERS)
	$(CXX) $(TSAN_CXXFLAGS) -o $@ $(LOGPULSE_SRC) $(LDFLAGS) $(UI_LDFLAGS)

valgrind: logpulse
	valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes ./logpulse -m lote -t 4 logs/access.log

clean:
	rm -f *.o src/*.o logpulse logpulse_tsan loggen bench_logpulse
