#include "ct_codec.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <unordered_set>

namespace offsync {

namespace {

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower_copy(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string xml_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string xml_unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (s.compare(i, 5, "&amp;") == 0) { out.push_back('&'); i += 4; continue; }
            if (s.compare(i, 4, "&lt;") == 0) { out.push_back('<'); i += 3; continue; }
            if (s.compare(i, 4, "&gt;") == 0) { out.push_back('>'); i += 3; continue; }
            if (s.compare(i, 6, "&quot;") == 0) { out.push_back('"'); i += 5; continue; }
            if (s.compare(i, 6, "&apos;") == 0) { out.push_back('\''); i += 5; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string strip_nested_blocks(const std::string& xml, const std::string& tag) {
    std::string open_tag = "<" + tag;
    std::string close_tag = "</" + tag + ">";
    std::string out;
    size_t pos = 0;
    while (pos < xml.size()) {
        size_t start = xml.find(open_tag, pos);
        if (start == std::string::npos) {
            out.append(xml, pos, std::string::npos);
            break;
        }
        out.append(xml, pos, start - pos);
        size_t open_end = xml.find('>', start);
        if (open_end == std::string::npos) break;
        if (xml[open_end - 1] == '/') {
            pos = open_end + 1;
            continue;
        }
        int depth = 1;
        size_t cur = open_end + 1;
        while (cur < xml.size() && depth > 0) {
            size_t next_open = xml.find(open_tag, cur);
            size_t next_close = xml.find(close_tag, cur);
            if (next_close == std::string::npos) {
                cur = xml.size();
                break;
            }
            if (next_open != std::string::npos && next_open < next_close) {
                size_t end_gt = xml.find('>', next_open);
                if (end_gt == std::string::npos) {
                    cur = xml.size();
                    break;
                }
                if (xml[end_gt - 1] != '/') {
                    ++depth;
                }
                cur = end_gt + 1;
            } else {
                --depth;
                cur = next_close + close_tag.size();
            }
        }
        pos = cur;
    }
    return out;
}

bool extract_tag_value(const std::string& xml, const std::string& tag, std::string& out) {
    std::string open_prefix = "<" + tag;
    std::string close_tag = "</" + tag + ">";
    size_t pos = 0;
    while (true) {
        size_t start = xml.find(open_prefix, pos);
        if (start == std::string::npos) return false;
        size_t after_name = start + open_prefix.size();
        if (after_name >= xml.size()) return false;
        char next_ch = xml[after_name];
        if (next_ch != '>' && next_ch != ' ' && next_ch != '/' && next_ch != '\t' && next_ch != '\r' && next_ch != '\n') {
            pos = after_name;
            continue;
        }
        size_t gt = xml.find('>', start);
        if (gt == std::string::npos) return false;
        if (xml[gt - 1] == '/') {
            out.clear();
            return true;
        }
        size_t end = xml.find(close_tag, gt + 1);
        if (end == std::string::npos) return false;
        out = xml_unescape(trim(xml.substr(gt + 1, end - (gt + 1))));
        return true;
    }
}

bool parse_ce_hex_u64(const std::string& text, uint64_t& out) {
    std::string t = trim(text);
    if (t.empty()) return false;
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        t = t.substr(2);
    }
    char* endp = nullptr;
    unsigned long long val = std::strtoull(t.c_str(), &endp, 16);
    if (!endp || *endp != '\0') return false;
    out = static_cast<uint64_t>(val);
    return true;
}

bool parse_ce_hex_i64(const std::string& text, int64_t& out) {
    std::string t = trim(text);
    if (t.empty()) return false;
    bool neg = false;
    if (t[0] == '-') {
        neg = true;
        t = t.substr(1);
    } else if (t[0] == '+') {
        t = t.substr(1);
    }
    uint64_t mag = 0;
    if (!parse_ce_hex_u64(t, mag)) return false;
    out = neg ? -static_cast<int64_t>(mag) : static_cast<int64_t>(mag);
    return true;
}

ValueType ce_type_to_value_type(const std::string& ce_type) {
    std::string t = lower_copy(trim(ce_type));
    if (t == "4 bytes" || t == "2 bytes" || t == "byte") return ValueType::Int32;
    if (t == "8 bytes") return ValueType::Int64;
    if (t == "float") return ValueType::Float;
    if (t == "double") return ValueType::Double;
    if (t == "string") return ValueType::String;
    if (t == "array of byte") return ValueType::Bytes;
    return ValueType::Int32;
}

std::string value_type_to_ce_type(ValueType type) {
    switch (type) {
        case ValueType::Int32:
        case ValueType::UInt32:
            return "4 Bytes";
        case ValueType::Int64:
        case ValueType::UInt64:
            return "8 Bytes";
        case ValueType::Float:
            return "Float";
        case ValueType::Double:
            return "Double";
        case ValueType::String:
            return "String";
        case ValueType::Bytes:
            return "Array of byte";
    }
    return "4 Bytes";
}

std::string format_ce_hex(uint64_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%llX", static_cast<unsigned long long>(v));
    return std::string(buf);
}

std::string format_ce_signed_hex(int64_t v) {
    if (v < 0) {
        uint64_t mag = static_cast<uint64_t>(-(v + 1)) + 1ULL;
        return "-" + format_ce_hex(mag);
    }
    return format_ce_hex(static_cast<uint64_t>(v));
}

void collect_cheat_entries(const std::string& xml, std::vector<std::string>& blocks) {
    const std::string open_tag = "<CheatEntry";
    const std::string close_tag = "</CheatEntry>";
    size_t pos = 0;
    while (pos < xml.size()) {
        size_t start = xml.find(open_tag, pos);
        if (start == std::string::npos) break;
        size_t gt = xml.find('>', start);
        if (gt == std::string::npos) break;
        if (xml[gt - 1] == '/') {
            pos = gt + 1;
            continue;
        }
        int depth = 1;
        size_t cur = gt + 1;
        size_t block_end = std::string::npos;
        while (cur < xml.size() && depth > 0) {
            size_t next_open = xml.find(open_tag, cur);
            size_t next_close = xml.find(close_tag, cur);
            if (next_close == std::string::npos) break;
            if (next_open != std::string::npos && next_open < next_close) {
                size_t end_gt = xml.find('>', next_open);
                if (end_gt == std::string::npos) break;
                if (xml[end_gt - 1] != '/') ++depth;
                cur = end_gt + 1;
            } else {
                --depth;
                if (depth == 0) {
                    block_end = next_close;
                }
                cur = next_close + close_tag.size();
            }
        }
        if (block_end == std::string::npos) break;
        std::string inner = xml.substr(gt + 1, block_end - (gt + 1));
        blocks.push_back(inner);
        size_t nested_pos = inner.find("<CheatEntries");
        if (nested_pos != std::string::npos) {
            collect_cheat_entries(inner.substr(nested_pos), blocks);
        }
        pos = block_end + close_tag.size();
    }
}

}

bool import_ct_file(const std::string& ct_path, const std::string& process_override, Profile& out_profile, std::string& error) {
    std::string raw;
    if (!read_file_text(ct_path, raw, error)) return false;
    if (raw.find("<CheatTable") == std::string::npos && raw.find("<CheatEntry") == std::string::npos) {
        error = "Input file does not look like a Cheat Engine .CT XML table";
        return false;
    }

    Profile p;
    p.process = process_override;
    p.module = process_override;

    std::vector<std::string> blocks;
    collect_cheat_entries(raw, blocks);
    std::unordered_set<std::string> used_names;

    for (const std::string& block : blocks) {
        std::string own = strip_nested_blocks(block, "CheatEntries");
        std::string addr_str;
        if (!extract_tag_value(own, "Address", addr_str) || addr_str.empty()) {
            continue;
        }
        std::string desc;
        extract_tag_value(own, "Description", desc);
        if (desc.size() >= 2 && desc.front() == '"' && desc.back() == '"') {
            desc = desc.substr(1, desc.size() - 2);
        }

        std::string var_type;
        extract_tag_value(own, "VariableType", var_type);
        if (lower_copy(var_type) == "auto assembler script") {
            continue;
        }

        EntrySpec entry;
        entry.kind = EntryKind::PointerChain;
        entry.description = desc;
        entry.type = ce_type_to_value_type(var_type);

        std::string len_str;
        if (entry.type == ValueType::String && extract_tag_value(own, "Length", len_str)) {
            uint64_t l = 0;
            if (parse_u64_hex_or_dec(len_str, l) && l > 0) entry.length = static_cast<size_t>(l);
        } else if (entry.type == ValueType::Bytes && extract_tag_value(own, "ByteLength", len_str)) {
            uint64_t l = 0;
            if (parse_u64_hex_or_dec(len_str, l) && l > 0) entry.length = static_cast<size_t>(l);
        }

        size_t plus = addr_str.find('+');
        if (plus != std::string::npos) {
            std::string mod = trim(addr_str.substr(0, plus));
            if (mod.size() >= 2 && mod.front() == '"' && mod.back() == '"') {
                mod = mod.substr(1, mod.size() - 2);
            }
            std::string rva_part = trim(addr_str.substr(plus + 1));
            uint64_t rva = 0;
            if (!parse_ce_hex_u64(rva_part, rva)) {
                continue;
            }
            entry.module = mod;
            entry.base_rva = rva;
            if (p.process.empty()) {
                p.process = mod;
            }
            if (p.module.empty()) {
                p.module = mod;
            }
        } else {
            uint64_t rva = 0;
            if (!parse_ce_hex_u64(addr_str, rva)) {
                continue;
            }
            entry.base_rva = rva;
        }

        std::string offsets_block;
        if (extract_tag_value(own, "Offsets", offsets_block)) {
            std::vector<int64_t> ce_offsets;
            size_t opos = 0;
            while (opos < offsets_block.size()) {
                size_t os = offsets_block.find("<Offset>", opos);
                if (os == std::string::npos) break;
                size_t oe = offsets_block.find("</Offset>", os + 8);
                if (oe == std::string::npos) break;
                std::string oval = trim(offsets_block.substr(os + 8, oe - (os + 8)));
                int64_t parsed = 0;
                if (parse_ce_hex_i64(oval, parsed)) {
                    ce_offsets.push_back(parsed);
                }
                opos = oe + 9;
            }
            std::reverse(ce_offsets.begin(), ce_offsets.end());
            entry.offsets = std::move(ce_offsets);
        }

        std::string base_name = desc.empty() ? ("entry_" + std::to_string(p.entries.size())) : sanitize_identifier(desc);
        std::string unique_name = base_name;
        int suffix = 2;
        while (used_names.count(unique_name) > 0) {
            unique_name = base_name + "_" + std::to_string(suffix++);
        }
        used_names.insert(unique_name);
        entry.name = unique_name;

        if (!entry.module.empty() && lower_copy(entry.module) == lower_copy(p.module)) {
            entry.module.clear();
        }
        p.entries.push_back(std::move(entry));
    }

    out_profile = std::move(p);
    return true;
}

bool export_ct_file(const std::string& ct_path, const Snapshot& snapshot, std::string& error) {
    std::ostringstream oss;
    oss << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
    oss << "<CheatTable CheatEngineTableVersion=\"45\">\n";
    oss << "  <CheatEntries>\n";

    int id = 0;
    for (const auto& e : snapshot.entries) {
        if (!e.ok) continue;
        oss << "    <CheatEntry>\n";
        oss << "      <ID>" << id++ << "</ID>\n";
        std::string desc = e.description.empty() ? e.name : e.description;
        oss << "      <Description>\"" << xml_escape(desc) << "\"</Description>\n";
        oss << "      <VariableType>" << value_type_to_ce_type(e.type) << "</VariableType>\n";
        if (e.type == ValueType::String) {
            oss << "      <Length>" << e.length << "</Length>\n";
            oss << "      <Unicode>0</Unicode>\n";
            oss << "      <CodePage>0</CodePage>\n";
            oss << "      <ZeroTerminate>1</ZeroTerminate>\n";
        } else if (e.type == ValueType::Bytes) {
            oss << "      <ByteLength>" << e.length << "</ByteLength>\n";
        }

        if (!e.module.empty() && e.module != "*") {
            oss << "      <Address>\"" << xml_escape(e.module) << "\"+" << format_ce_hex(e.base_rva) << "</Address>\n";
        } else {
            oss << "      <Address>" << format_ce_hex(e.base_address) << "</Address>\n";
        }

        if (!e.offsets.empty()) {
            oss << "      <Offsets>\n";
            for (auto it = e.offsets.rbegin(); it != e.offsets.rend(); ++it) {
                oss << "        <Offset>" << format_ce_signed_hex(*it) << "</Offset>\n";
            }
            oss << "      </Offsets>\n";
        }
        oss << "    </CheatEntry>\n";
    }

    oss << "  </CheatEntries>\n";
    oss << "</CheatTable>\n";
    return write_file_text(ct_path, oss.str(), error);
}

}
