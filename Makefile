CXX      ?= clang++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -pthread -Iinclude -Isrc

all: craft test_runner

craft: src/main.cpp src/app.hpp include/velora/*.hpp
	$(CXX) $(CXXFLAGS) src/main.cpp -o craft

test_runner: tests/velora_tests.cpp src/app.hpp include/velora/*.hpp
	$(CXX) $(CXXFLAGS) tests/velora_tests.cpp -o test_runner

test: test_runner
	./test_runner

run: craft
	./craft serve

clean:
	rm -f craft test_runner

.PHONY: all test run clean
