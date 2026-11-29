# Host unit tests for the pure logic in source/core (and POSIX storage helpers).
CXX ?= g++
CXXFLAGS := -std=gnu++17 -O1 -g -Wall -Wextra -I../source -I../lib
SRCS := test_main.cpp $(wildcard ../source/core/*.cpp) ../source/app/Storage.cpp
BIN := ../build-tests/run_tests

.PHONY: run clean
run: $(BIN)
	@$(BIN)

$(BIN): $(SRCS) $(wildcard ../source/core/*.hpp) ../source/app/Storage.hpp
	@mkdir -p $(dir $(BIN))
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@ -lzstd -pthread

clean:
	rm -rf ../build-tests
