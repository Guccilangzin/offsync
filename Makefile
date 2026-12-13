CXX ?= g++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Werror -Iinclude
LDFLAGS := -liphlpapi -lws2_32

SRCS := src/main.cpp src/json_lite.cpp src/profile.cpp src/win_process.cpp src/scanner.cpp src/net_monitor.cpp src/ct_codec.cpp src/exporters.cpp
TARGET := build/offsync.exe
DUMMY := build/dummy_target.exe

.PHONY: all clean test

all: $(TARGET) $(DUMMY)

build:
	@mkdir -p build

$(TARGET): $(SRCS) | build
	$(CXX) $(CXXFLAGS) $(SRCS) -o $(TARGET) $(LDFLAGS)

$(DUMMY): tests/dummy_target.cpp | build
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror tests/dummy_target.cpp -o $(DUMMY) -lws2_32

test: all
	powershell -ExecutionPolicy Bypass -File tests/run_tests.ps1

clean:
	rm -rf build
