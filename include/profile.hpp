#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace offsync {

enum class EntryKind {
    Aob,
    AobRip,
    PointerChain
};

enum class ValueType {
    Int32,
    UInt32,
    Int64,
    UInt64,
    Float,
    Double,
    String,
    Bytes
};

struct EntrySpec {
    std::string name;
    EntryKind kind = EntryKind::PointerChain;
    std::string module;
    std::string pattern;
    int32_t opcode_offset = 3;
    int32_t instruction_length = 7;
    int64_t add_offset = 0;
    uint64_t base_rva = 0;
    std::vector<int64_t> offsets;
    ValueType type = ValueType::Int32;
    size_t length = 32;
    std::string description;
};

struct Profile {
    std::string process;
    std::string module;
    std::vector<EntrySpec> entries;
};

struct NetworkEndpoint {
    std::string protocol;
    std::string local_addr;
    uint16_t local_port = 0;
    std::string remote_addr;
    uint16_t remote_port = 0;
    std::string state;
    std::string remote_host;

    std::string key() const;
};

struct ResolvedEntry {
    std::string name;
    std::string description;
    std::string module;
    EntryKind kind = EntryKind::PointerChain;
    ValueType type = ValueType::Int32;
    size_t length = 32;
    bool ok = false;
    std::string error;
    uint64_t match_address = 0;
    uint64_t base_address = 0;
    uint64_t base_rva = 0;
    uint64_t final_address = 0;
    std::vector<int64_t> offsets;
    std::string value;
};

struct Snapshot {
    std::string timestamp_utc;
    std::string process;
    uint32_t pid = 0;
    std::string module;
    uint64_t module_base = 0;
    uint64_t module_size = 0;
    std::vector<ResolvedEntry> entries;
    std::vector<NetworkEndpoint> network;
};

struct DiffItem {
    std::string name;
    std::string status;
    uint64_t old_rva = 0;
    uint64_t new_rva = 0;
    int64_t delta = 0;
    bool old_ok = false;
    bool new_ok = false;
};

std::string entry_kind_to_string(EntryKind kind);
bool entry_kind_from_string(const std::string& s, EntryKind& out);

std::string value_type_to_string(ValueType type);
bool value_type_from_string(const std::string& s, ValueType& out);

std::string format_hex(uint64_t value);
std::string format_signed_hex(int64_t value);
bool parse_u64_hex_or_dec(const std::string& text, uint64_t& out);
bool parse_i64_hex_or_dec(const std::string& text, int64_t& out);

bool load_profile(const std::string& path, Profile& out, std::string& error);
bool save_profile(const std::string& path, const Profile& profile, std::string& error);

bool read_file_text(const std::string& path, std::string& out, std::string& error);
bool write_file_text(const std::string& path, const std::string& content, std::string& error);

std::string current_utc_timestamp();
std::string sanitize_identifier(const std::string& input);

}
