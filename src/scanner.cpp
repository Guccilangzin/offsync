#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "scanner.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iomanip>
#include <sstream>

namespace offsync {

namespace {

bool is_region_readable(uint32_t state, uint32_t protect) {
    if (state != MEM_COMMIT) return false;
    if (protect & PAGE_GUARD) return false;
    if (protect & PAGE_NOACCESS) return false;
    uint32_t base = protect & 0xFF;
    return base == PAGE_READONLY ||
           base == PAGE_READWRITE ||
           base == PAGE_WRITECOPY ||
           base == PAGE_EXECUTE_READ ||
           base == PAGE_EXECUTE_READWRITE ||
           base == PAGE_EXECUTE_WRITECOPY;
}

bool match_at(const uint8_t* data, const std::vector<PatternByte>& pattern) {
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (!pattern[i].wildcard && data[i] != pattern[i].value) {
            return false;
        }
    }
    return true;
}

void scan_buffer(
    const uint8_t* buf,
    size_t buf_size,
    uint64_t base_addr,
    const std::vector<PatternByte>& pattern,
    std::vector<uint64_t>& matches,
    size_t max_matches
) {
    if (pattern.empty() || buf_size < pattern.size()) return;
    size_t limit = buf_size - pattern.size();
    bool first_wild = pattern[0].wildcard;
    uint8_t first_val = pattern[0].value;
    for (size_t i = 0; i <= limit; ++i) {
        if (!first_wild && buf[i] != first_val) continue;
        if (match_at(buf + i, pattern)) {
            matches.push_back(base_addr + i);
            if (max_matches > 0 && matches.size() >= max_matches) {
                return;
            }
        }
    }
}

bool read_pointer(const WinProcess& proc, uint64_t addr, uint64_t& out_ptr) {
    if (proc.pointer_size() == 4) {
        uint32_t v32 = 0;
        if (!proc.read<uint32_t>(addr, v32)) return false;
        out_ptr = static_cast<uint64_t>(v32);
        return true;
    }
    uint64_t v64 = 0;
    if (!proc.read<uint64_t>(addr, v64)) return false;
    out_ptr = v64;
    return true;
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

}

bool parse_aob_pattern(const std::string& pattern_str, std::vector<PatternByte>& out, std::string& error) {
    out.clear();
    std::istringstream iss(pattern_str);
    std::string tok;
    while (iss >> tok) {
        if (tok == "?" || tok == "??" || tok == "*" || tok == "**") {
            out.push_back(PatternByte{0, true});
            continue;
        }
        if (tok.size() == 2) {
            int hi = hex_nibble(tok[0]);
            int lo = hex_nibble(tok[1]);
            if (hi < 0 || lo < 0) {
                error = "Invalid byte token in pattern: " + tok;
                return false;
            }
            out.push_back(PatternByte{static_cast<uint8_t>((hi << 4) | lo), false});
            continue;
        }
        error = "Invalid token length in pattern: " + tok;
        return false;
    }
    if (out.empty()) {
        error = "Pattern is empty";
        return false;
    }
    return true;
}

std::vector<uint64_t> scan_range(
    const WinProcess& proc,
    uint64_t start_addr,
    uint64_t end_addr,
    const std::vector<PatternByte>& pattern,
    size_t max_matches
) {
    std::vector<uint64_t> matches;
    if (pattern.empty() || end_addr <= start_addr) return matches;

    auto regions = proc.list_memory_regions();
    const size_t chunk_cap = 2 * 1024 * 1024;
    std::vector<uint8_t> buffer;

    for (const auto& r : regions) {
        if (!is_region_readable(r.state, r.protect)) continue;
        uint64_t r_start = std::max(r.base, start_addr);
        uint64_t r_end = std::min(r.base + r.size, end_addr);
        if (r_end <= r_start) continue;

        uint64_t cursor = r_start;
        while (cursor < r_end) {
            size_t to_read = static_cast<size_t>(std::min<uint64_t>(chunk_cap, r_end - cursor));
            buffer.resize(to_read);
            size_t got = 0;
            if (proc.read_bytes(cursor, buffer.data(), to_read, &got) && got >= pattern.size()) {
                scan_buffer(buffer.data(), got, cursor, pattern, matches, max_matches);
                if (max_matches > 0 && matches.size() >= max_matches) {
                    return matches;
                }
            }
            if (cursor + to_read >= r_end) break;
            if (to_read > pattern.size()) {
                cursor += to_read - (pattern.size() - 1);
            } else {
                cursor += to_read;
            }
        }
    }
    return matches;
}

std::vector<uint64_t> scan_module(
    const WinProcess& proc,
    const ModuleInfo& mod,
    const std::vector<PatternByte>& pattern,
    size_t max_matches
) {
    return scan_range(proc, mod.base, mod.base + mod.size, pattern, max_matches);
}

std::vector<uint64_t> scan_all_memory(
    const WinProcess& proc,
    const std::vector<PatternByte>& pattern,
    size_t max_matches
) {
    return scan_range(proc, 0, UINT64_MAX - 1, pattern, max_matches);
}

bool read_typed_value(const WinProcess& proc, uint64_t address, ValueType type, size_t length, std::string& out_value, std::string& error) {
    switch (type) {
        case ValueType::Int32: {
            int32_t v = 0;
            if (!proc.read<int32_t>(address, v)) {
                error = "Failed to read int32 at " + format_hex(address);
                return false;
            }
            out_value = std::to_string(v);
            return true;
        }
        case ValueType::UInt32: {
            uint32_t v = 0;
            if (!proc.read<uint32_t>(address, v)) {
                error = "Failed to read uint32 at " + format_hex(address);
                return false;
            }
            out_value = std::to_string(v);
            return true;
        }
        case ValueType::Int64: {
            int64_t v = 0;
            if (!proc.read<int64_t>(address, v)) {
                error = "Failed to read int64 at " + format_hex(address);
                return false;
            }
            out_value = std::to_string(v);
            return true;
        }
        case ValueType::UInt64: {
            uint64_t v = 0;
            if (!proc.read<uint64_t>(address, v)) {
                error = "Failed to read uint64 at " + format_hex(address);
                return false;
            }
            out_value = format_hex(v);
            return true;
        }
        case ValueType::Float: {
            float v = 0.0f;
            if (!proc.read<float>(address, v)) {
                error = "Failed to read float at " + format_hex(address);
                return false;
            }
            std::ostringstream oss;
            oss << std::setprecision(7) << v;
            out_value = oss.str();
            return true;
        }
        case ValueType::Double: {
            double v = 0.0;
            if (!proc.read<double>(address, v)) {
                error = "Failed to read double at " + format_hex(address);
                return false;
            }
            std::ostringstream oss;
            oss << std::setprecision(15) << v;
            out_value = oss.str();
            return true;
        }
        case ValueType::String: {
            size_t len = length > 0 ? std::min<size_t>(length, 1024) : 32;
            std::vector<char> buf(len, '\0');
            size_t got = 0;
            if (!proc.read_bytes(address, buf.data(), len, &got) || got == 0) {
                error = "Failed to read string at " + format_hex(address);
                return false;
            }
            std::string s;
            for (size_t i = 0; i < got; ++i) {
                if (buf[i] == '\0') break;
                unsigned char ch = static_cast<unsigned char>(buf[i]);
                if (ch >= 0x20 && ch <= 0x7E) {
                    s.push_back(static_cast<char>(ch));
                } else {
                    s.push_back('.');
                }
            }
            out_value = s;
            return true;
        }
        case ValueType::Bytes: {
            size_t len = length > 0 ? std::min<size_t>(length, 256) : 16;
            std::vector<uint8_t> buf(len, 0);
            size_t got = 0;
            if (!proc.read_bytes(address, buf.data(), len, &got) || got == 0) {
                error = "Failed to read bytes at " + format_hex(address);
                return false;
            }
            std::string hex;
            char tmp[4];
            for (size_t i = 0; i < got; ++i) {
                if (i > 0) hex.push_back(' ');
                std::snprintf(tmp, sizeof(tmp), "%02X", static_cast<unsigned int>(buf[i]));
                hex += tmp;
            }
            out_value = hex;
            return true;
        }
    }
    error = "Unsupported value type";
    return false;
}

ResolvedEntry resolve_entry(const WinProcess& proc, const Profile& profile, const EntrySpec& entry) {
    ResolvedEntry res;
    res.name = entry.name;
    res.description = entry.description.empty() ? entry.name : entry.description;
    res.kind = entry.kind;
    res.type = entry.type;
    res.length = entry.length;
    res.offsets = entry.offsets;

    std::string target_mod_name = !entry.module.empty() ? entry.module : profile.module;
    ModuleInfo mod{};
    bool has_mod = false;
    if (target_mod_name != "*") {
        has_mod = proc.find_module(target_mod_name, mod);
        if (!has_mod) {
            res.error = "Module not found: " + target_mod_name;
            return res;
        }
        res.module = mod.name;
    } else {
        res.module = "*";
    }

    if (entry.kind == EntryKind::PointerChain) {
        if (!has_mod) {
            res.error = "Pointer chain requires a valid module";
            return res;
        }
        res.base_rva = entry.base_rva;
        res.base_address = mod.base + entry.base_rva;
    } else {
        std::vector<PatternByte> pat;
        std::string pat_err;
        if (!parse_aob_pattern(entry.pattern, pat, pat_err)) {
            res.error = pat_err;
            return res;
        }
        auto matches = has_mod ? scan_module(proc, mod, pat, 1) : scan_all_memory(proc, pat, 1);
        if (matches.empty()) {
            res.error = "Pattern not found in " + res.module;
            return res;
        }
        res.match_address = matches.front();
        if (entry.kind == EntryKind::Aob) {
            res.base_address = static_cast<uint64_t>(static_cast<int64_t>(res.match_address) + entry.add_offset);
        } else {
            int32_t rel32 = 0;
            uint64_t disp_addr = static_cast<uint64_t>(static_cast<int64_t>(res.match_address) + entry.opcode_offset);
            if (!proc.read<int32_t>(disp_addr, rel32)) {
                res.error = "Failed to read RIP-relative displacement at " + format_hex(disp_addr);
                return res;
            }
            int64_t target = static_cast<int64_t>(res.match_address) + entry.instruction_length + rel32 + entry.add_offset;
            res.base_address = static_cast<uint64_t>(target);
        }
        if (has_mod && res.base_address >= mod.base && res.base_address < mod.base + mod.size) {
            res.base_rva = res.base_address - mod.base;
        } else {
            res.base_rva = res.base_address;
        }
    }

    uint64_t current = res.base_address;
    for (size_t i = 0; i < entry.offsets.size(); ++i) {
        uint64_t ptr = 0;
        if (!read_pointer(proc, current, ptr) || ptr == 0) {
            res.error = "Null or unreadable pointer at chain step " + std::to_string(i) + " (" + format_hex(current) + ")";
            return res;
        }
        current = static_cast<uint64_t>(static_cast<int64_t>(ptr) + entry.offsets[i]);
    }

    res.final_address = current;
    std::string val_err;
    if (!read_typed_value(proc, res.final_address, entry.type, entry.length, res.value, val_err)) {
        res.error = val_err;
        return res;
    }

    res.ok = true;
    return res;
}

bool refresh_resolved_entry(const WinProcess& proc, ResolvedEntry& entry) {
    uint64_t current = entry.base_address;
    for (size_t i = 0; i < entry.offsets.size(); ++i) {
        uint64_t ptr = 0;
        if (!read_pointer(proc, current, ptr) || ptr == 0) {
            entry.ok = false;
            entry.error = "Null or unreadable pointer at chain step " + std::to_string(i) + " (" + format_hex(current) + ")";
            return false;
        }
        current = static_cast<uint64_t>(static_cast<int64_t>(ptr) + entry.offsets[i]);
    }
    entry.final_address = current;
    std::string val_err;
    if (!read_typed_value(proc, entry.final_address, entry.type, entry.length, entry.value, val_err)) {
        entry.ok = false;
        entry.error = val_err;
        return false;
    }
    entry.ok = true;
    entry.error.clear();
    return true;
}

}
