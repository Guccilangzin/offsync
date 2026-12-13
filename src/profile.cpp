#include "profile.hpp"
#include "json_lite.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

namespace offsync {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string trim_ascii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

}

std::string NetworkEndpoint::key() const {
    return protocol + "|" + local_addr + ":" + std::to_string(local_port) +
           "->" + remote_addr + ":" + std::to_string(remote_port) + "|" + state;
}

std::string entry_kind_to_string(EntryKind kind) {
    switch (kind) {
        case EntryKind::Aob: return "aob";
        case EntryKind::AobRip: return "aob_rip";
        case EntryKind::PointerChain: return "pointer_chain";
    }
    return "pointer_chain";
}

bool entry_kind_from_string(const std::string& s, EntryKind& out) {
    std::string k = to_lower_ascii(trim_ascii(s));
    if (k == "aob") {
        out = EntryKind::Aob;
        return true;
    }
    if (k == "aob_rip") {
        out = EntryKind::AobRip;
        return true;
    }
    if (k == "pointer_chain" || k == "pointer" || k == "rva") {
        out = EntryKind::PointerChain;
        return true;
    }
    return false;
}

std::string value_type_to_string(ValueType type) {
    switch (type) {
        case ValueType::Int32: return "int32";
        case ValueType::UInt32: return "uint32";
        case ValueType::Int64: return "int64";
        case ValueType::UInt64: return "uint64";
        case ValueType::Float: return "float";
        case ValueType::Double: return "double";
        case ValueType::String: return "string";
        case ValueType::Bytes: return "bytes";
    }
    return "int32";
}

bool value_type_from_string(const std::string& s, ValueType& out) {
    std::string t = to_lower_ascii(trim_ascii(s));
    if (t == "int32" || t == "i32" || t == "int") { out = ValueType::Int32; return true; }
    if (t == "uint32" || t == "u32" || t == "dword") { out = ValueType::UInt32; return true; }
    if (t == "int64" || t == "i64") { out = ValueType::Int64; return true; }
    if (t == "uint64" || t == "u64" || t == "qword" || t == "ptr") { out = ValueType::UInt64; return true; }
    if (t == "float" || t == "f32") { out = ValueType::Float; return true; }
    if (t == "double" || t == "f64") { out = ValueType::Double; return true; }
    if (t == "string" || t == "ascii" || t == "str") { out = ValueType::String; return true; }
    if (t == "bytes" || t == "aob") { out = ValueType::Bytes; return true; }
    return false;
}

std::string format_hex(uint64_t value) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(value));
    return std::string(buf);
}

std::string format_signed_hex(int64_t value) {
    if (value < 0) {
        uint64_t mag = static_cast<uint64_t>(-(value + 1)) + 1ULL;
        return "-" + format_hex(mag);
    }
    return format_hex(static_cast<uint64_t>(value));
}

bool parse_u64_hex_or_dec(const std::string& text, uint64_t& out) {
    std::string t = trim_ascii(text);
    if (t.empty()) return false;
    int base = 10;
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        base = 16;
        t = t.substr(2);
    }
    char* endp = nullptr;
    unsigned long long val = std::strtoull(t.c_str(), &endp, base);
    if (!endp || *endp != '\0') return false;
    out = static_cast<uint64_t>(val);
    return true;
}

bool parse_i64_hex_or_dec(const std::string& text, int64_t& out) {
    std::string t = trim_ascii(text);
    if (t.empty()) return false;
    bool neg = false;
    if (t[0] == '-') {
        neg = true;
        t = t.substr(1);
    } else if (t[0] == '+') {
        t = t.substr(1);
    }
    uint64_t mag = 0;
    if (!parse_u64_hex_or_dec(t, mag)) return false;
    if (neg) {
        out = -static_cast<int64_t>(mag);
    } else {
        out = static_cast<int64_t>(mag);
    }
    return true;
}

bool read_file_text(const std::string& path, std::string& out, std::string& error) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        error = "Failed to open file for reading: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out = oss.str();
    return true;
}

bool write_file_text(const std::string& path, const std::string& content, std::string& error) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        error = "Failed to open file for writing: " + path;
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!ofs.good()) {
        error = "Failed to write file: " + path;
        return false;
    }
    return true;
}

bool load_profile(const std::string& path, Profile& out, std::string& error) {
    std::string raw;
    if (!read_file_text(path, raw, error)) return false;
    JsonValue root;
    if (!JsonValue::parse(raw, root, error)) return false;
    if (!root.is_object()) {
        error = "Profile root must be a JSON object";
        return false;
    }

    Profile p;
    if (const JsonValue* v = root.get("process"); v && v->is_string()) {
        p.process = v->as_string();
    }
    if (const JsonValue* v = root.get("module"); v && v->is_string()) {
        p.module = v->as_string();
    }
    if (p.module.empty()) {
        p.module = p.process;
    }

    if (const JsonValue* entries = root.get("entries")) {
        if (!entries->is_array()) {
            error = "Profile 'entries' must be an array";
            return false;
        }
        for (size_t i = 0; i < entries->as_array().size(); ++i) {
            const JsonValue& item = entries->as_array()[i];
            if (!item.is_object()) {
                error = "Entry at index " + std::to_string(i) + " must be an object";
                return false;
            }
            EntrySpec e;
            if (const JsonValue* v = item.get("name"); v && v->is_string()) {
                e.name = v->as_string();
            } else {
                error = "Entry at index " + std::to_string(i) + " missing string 'name'";
                return false;
            }
            if (const JsonValue* v = item.get("description"); v && v->is_string()) {
                e.description = v->as_string();
            }
            if (const JsonValue* v = item.get("module"); v && v->is_string()) {
                e.module = v->as_string();
            }
            if (const JsonValue* v = item.get("kind"); v && v->is_string()) {
                if (!entry_kind_from_string(v->as_string(), e.kind)) {
                    error = "Unknown entry kind '" + v->as_string() + "' for entry '" + e.name + "'";
                    return false;
                }
            }
            if (const JsonValue* v = item.get("pattern"); v && v->is_string()) {
                e.pattern = v->as_string();
            }
            if (const JsonValue* v = item.get("opcode_offset"); v && v->is_number()) {
                e.opcode_offset = static_cast<int32_t>(v->as_int());
            }
            if (const JsonValue* v = item.get("instruction_length"); v && v->is_number()) {
                e.instruction_length = static_cast<int32_t>(v->as_int());
            }
            if (const JsonValue* v = item.get("add_offset")) {
                if (v->is_number()) {
                    e.add_offset = v->as_int();
                } else if (v->is_string()) {
                    if (!parse_i64_hex_or_dec(v->as_string(), e.add_offset)) {
                        error = "Invalid add_offset for entry '" + e.name + "'";
                        return false;
                    }
                }
            }
            if (const JsonValue* v = item.get("base_rva")) {
                if (v->is_number()) {
                    e.base_rva = static_cast<uint64_t>(v->as_int());
                } else if (v->is_string()) {
                    if (!parse_u64_hex_or_dec(v->as_string(), e.base_rva)) {
                        error = "Invalid base_rva for entry '" + e.name + "'";
                        return false;
                    }
                }
            }
            if (const JsonValue* v = item.get("offsets"); v && v->is_array()) {
                for (const JsonValue& ov : v->as_array()) {
                    int64_t off = 0;
                    if (ov.is_number()) {
                        off = ov.as_int();
                    } else if (ov.is_string()) {
                        if (!parse_i64_hex_or_dec(ov.as_string(), off)) {
                            error = "Invalid offset value for entry '" + e.name + "'";
                            return false;
                        }
                    } else {
                        error = "Offset must be integer or hex string for entry '" + e.name + "'";
                        return false;
                    }
                    e.offsets.push_back(off);
                }
            }
            if (const JsonValue* v = item.get("type"); v && v->is_string()) {
                if (!value_type_from_string(v->as_string(), e.type)) {
                    error = "Unknown value type '" + v->as_string() + "' for entry '" + e.name + "'";
                    return false;
                }
            }
            if (const JsonValue* v = item.get("length"); v && v->is_number()) {
                int64_t len = v->as_int();
                if (len > 0) e.length = static_cast<size_t>(len);
            }
            p.entries.push_back(std::move(e));
        }
    }

    out = std::move(p);
    return true;
}

bool save_profile(const std::string& path, const Profile& profile, std::string& error) {
    JsonValue root = JsonValue::make_object();
    root.set("process", JsonValue(profile.process));
    root.set("module", JsonValue(profile.module.empty() ? profile.process : profile.module));
    JsonValue entries = JsonValue::make_array();
    for (const auto& e : profile.entries) {
        JsonValue item = JsonValue::make_object();
        item.set("name", JsonValue(e.name));
        if (!e.description.empty()) {
            item.set("description", JsonValue(e.description));
        }
        item.set("kind", JsonValue(entry_kind_to_string(e.kind)));
        if (!e.module.empty()) {
            item.set("module", JsonValue(e.module));
        }
        if (e.kind == EntryKind::Aob || e.kind == EntryKind::AobRip) {
            item.set("pattern", JsonValue(e.pattern));
            if (e.kind == EntryKind::AobRip) {
                item.set("opcode_offset", JsonValue(static_cast<int64_t>(e.opcode_offset)));
                item.set("instruction_length", JsonValue(static_cast<int64_t>(e.instruction_length)));
            }
            if (e.add_offset != 0) {
                item.set("add_offset", JsonValue(format_signed_hex(e.add_offset)));
            }
        } else {
            item.set("base_rva", JsonValue(format_hex(e.base_rva)));
        }
        JsonValue offs = JsonValue::make_array();
        for (int64_t o : e.offsets) {
            offs.push_back(JsonValue(format_signed_hex(o)));
        }
        item.set("offsets", std::move(offs));
        item.set("type", JsonValue(value_type_to_string(e.type)));
        if (e.type == ValueType::String || e.type == ValueType::Bytes) {
            item.set("length", JsonValue(static_cast<uint64_t>(e.length)));
        }
        entries.push_back(std::move(item));
    }
    root.set("entries", std::move(entries));
    return write_file_text(path, root.dump(2) + "\n", error);
}

std::string current_utc_timestamp() {
    std::time_t now = std::time(nullptr);
    std::tm utc_tm{};
#if defined(_WIN32)
    gmtime_s(&utc_tm, &now);
#else
    gmtime_r(&now, &utc_tm);
#endif
    char buf[32];
    std::snprintf(
        buf,
        sizeof(buf),
        "%04d-%02d-%02dT%02d:%02d:%02dZ",
        utc_tm.tm_year + 1900,
        utc_tm.tm_mon + 1,
        utc_tm.tm_mday,
        utc_tm.tm_hour,
        utc_tm.tm_min,
        utc_tm.tm_sec
    );
    return std::string(buf);
}

std::string sanitize_identifier(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 2);
    for (unsigned char c : input) {
        if (std::isalnum(c) || c == '_') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('_');
        }
    }
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) {
        out.insert(out.begin(), '_');
    }
    return out;
}

}
