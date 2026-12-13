#pragma once

#include "profile.hpp"
#include "win_process.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace offsync {

struct PatternByte {
    uint8_t value = 0;
    bool wildcard = false;
};

bool parse_aob_pattern(const std::string& pattern_str, std::vector<PatternByte>& out, std::string& error);

std::vector<uint64_t> scan_range(
    const WinProcess& proc,
    uint64_t start_addr,
    uint64_t end_addr,
    const std::vector<PatternByte>& pattern,
    size_t max_matches = 1
);

std::vector<uint64_t> scan_module(
    const WinProcess& proc,
    const ModuleInfo& mod,
    const std::vector<PatternByte>& pattern,
    size_t max_matches = 1
);

std::vector<uint64_t> scan_all_memory(
    const WinProcess& proc,
    const std::vector<PatternByte>& pattern,
    size_t max_matches = 1
);

ResolvedEntry resolve_entry(const WinProcess& proc, const Profile& profile, const EntrySpec& entry);

bool refresh_resolved_entry(const WinProcess& proc, ResolvedEntry& entry);

bool read_typed_value(const WinProcess& proc, uint64_t address, ValueType type, size_t length, std::string& out_value, std::string& error);

}
