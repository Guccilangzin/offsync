#include "exporters.hpp"
#include "json_lite.hpp"

#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace offsync {

bool export_hpp_file(const std::string& hpp_path, const Snapshot& snapshot, std::string& error) {
    std::string ns = sanitize_identifier(snapshot.module.empty() ? snapshot.process : snapshot.module);
    std::ostringstream oss;
    oss << "#pragma once\n\n";
    oss << "#include <array>\n";
    oss << "#include <cstddef>\n";
    oss << "#include <cstdint>\n\n";
    oss << "namespace offsync::" << ns << " {\n\n";

    std::unordered_set<std::string> emitted;
    for (const auto& e : snapshot.entries) {
        if (!e.ok) continue;
        std::string ident = sanitize_identifier(e.name);
        if (emitted.count(ident) > 0) continue;
        emitted.insert(ident);

        oss << "inline constexpr std::uintptr_t " << ident << "_rva = " << format_hex(e.base_rva) << ";\n";
        if (!e.offsets.empty()) {
            oss << "inline constexpr std::array<std::ptrdiff_t, " << e.offsets.size() << "> " << ident << "_offsets = { ";
            for (size_t i = 0; i < e.offsets.size(); ++i) {
                if (i > 0) oss << ", ";
                oss << format_signed_hex(e.offsets[i]);
            }
            oss << " };\n";
        }
    }

    oss << "\n}\n";
    return write_file_text(hpp_path, oss.str(), error);
}

bool export_json_snapshot(
    const std::string& json_path,
    const Snapshot& snapshot,
    const std::vector<DiffItem>& diffs,
    bool include_diff,
    std::string& error
) {
    JsonValue root = JsonValue::make_object();
    root.set("timestamp_utc", JsonValue(snapshot.timestamp_utc));
    root.set("process", JsonValue(snapshot.process));
    root.set("pid", JsonValue(static_cast<uint64_t>(snapshot.pid)));
    root.set("module", JsonValue(snapshot.module));
    root.set("module_base", JsonValue(format_hex(snapshot.module_base)));
    root.set("module_size", JsonValue(format_hex(snapshot.module_size)));

    JsonValue entries = JsonValue::make_array();
    for (const auto& e : snapshot.entries) {
        JsonValue item = JsonValue::make_object();
        item.set("name", JsonValue(e.name));
        item.set("module", JsonValue(e.module));
        item.set("kind", JsonValue(entry_kind_to_string(e.kind)));
        item.set("type", JsonValue(value_type_to_string(e.type)));
        item.set("ok", JsonValue(e.ok));
        if (!e.ok) {
            item.set("error", JsonValue(e.error));
        } else {
            item.set("base_rva", JsonValue(format_hex(e.base_rva)));
            item.set("base_address", JsonValue(format_hex(e.base_address)));
            item.set("final_address", JsonValue(format_hex(e.final_address)));
            if (e.match_address != 0) {
                item.set("match_address", JsonValue(format_hex(e.match_address)));
            }
            JsonValue offs = JsonValue::make_array();
            for (int64_t o : e.offsets) {
                offs.push_back(JsonValue(format_signed_hex(o)));
            }
            item.set("offsets", std::move(offs));
            item.set("value", JsonValue(e.value));
        }
        entries.push_back(std::move(item));
    }
    root.set("entries", std::move(entries));

    JsonValue net = JsonValue::make_array();
    for (const auto& ep : snapshot.network) {
        JsonValue n = JsonValue::make_object();
        n.set("protocol", JsonValue(ep.protocol));
        n.set("local_addr", JsonValue(ep.local_addr));
        n.set("local_port", JsonValue(static_cast<int64_t>(ep.local_port)));
        n.set("remote_addr", JsonValue(ep.remote_addr));
        n.set("remote_port", JsonValue(static_cast<int64_t>(ep.remote_port)));
        n.set("state", JsonValue(ep.state));
        if (!ep.remote_host.empty()) {
            n.set("remote_host", JsonValue(ep.remote_host));
        }
        net.push_back(std::move(n));
    }
    root.set("network", std::move(net));

    if (include_diff) {
        JsonValue diff_arr = JsonValue::make_array();
        for (const auto& d : diffs) {
            JsonValue di = JsonValue::make_object();
            di.set("name", JsonValue(d.name));
            di.set("status", JsonValue(d.status));
            di.set("old_rva", JsonValue(format_hex(d.old_rva)));
            di.set("new_rva", JsonValue(format_hex(d.new_rva)));
            di.set("delta", JsonValue(format_signed_hex(d.delta)));
            diff_arr.push_back(std::move(di));
        }
        root.set("diff", std::move(diff_arr));
    }

    return write_file_text(json_path, root.dump(2) + "\n", error);
}

bool load_snapshot(const std::string& json_path, Snapshot& out_snapshot, std::string& error) {
    std::string raw;
    if (!read_file_text(json_path, raw, error)) return false;
    JsonValue root;
    if (!JsonValue::parse(raw, root, error)) return false;
    if (!root.is_object()) {
        error = "Snapshot root must be a JSON object";
        return false;
    }

    Snapshot s;
    if (const JsonValue* v = root.get("timestamp_utc"); v && v->is_string()) s.timestamp_utc = v->as_string();
    if (const JsonValue* v = root.get("process"); v && v->is_string()) s.process = v->as_string();
    if (const JsonValue* v = root.get("pid"); v && v->is_number()) s.pid = static_cast<uint32_t>(v->as_int());
    if (const JsonValue* v = root.get("module"); v && v->is_string()) s.module = v->as_string();
    if (const JsonValue* v = root.get("module_base"); v && v->is_string()) parse_u64_hex_or_dec(v->as_string(), s.module_base);
    if (const JsonValue* v = root.get("module_size"); v && v->is_string()) parse_u64_hex_or_dec(v->as_string(), s.module_size);

    if (const JsonValue* entries = root.get("entries"); entries && entries->is_array()) {
        for (const JsonValue& item : entries->as_array()) {
            if (!item.is_object()) continue;
            ResolvedEntry e;
            if (const JsonValue* v = item.get("name"); v && v->is_string()) e.name = v->as_string();
            if (const JsonValue* v = item.get("module"); v && v->is_string()) e.module = v->as_string();
            if (const JsonValue* v = item.get("ok"); v && v->is_bool()) e.ok = v->as_bool();
            if (const JsonValue* v = item.get("error"); v && v->is_string()) e.error = v->as_string();
            if (const JsonValue* v = item.get("base_rva"); v && v->is_string()) parse_u64_hex_or_dec(v->as_string(), e.base_rva);
            if (const JsonValue* v = item.get("base_address"); v && v->is_string()) parse_u64_hex_or_dec(v->as_string(), e.base_address);
            if (const JsonValue* v = item.get("final_address"); v && v->is_string()) parse_u64_hex_or_dec(v->as_string(), e.final_address);
            if (const JsonValue* v = item.get("value"); v && v->is_string()) e.value = v->as_string();
            s.entries.push_back(std::move(e));
        }
    }

    out_snapshot = std::move(s);
    return true;
}

std::vector<DiffItem> compute_diff(const Snapshot& previous, const Snapshot& current) {
    std::unordered_map<std::string, const ResolvedEntry*> prev_map;
    for (const auto& e : previous.entries) {
        prev_map[e.name] = &e;
    }

    std::vector<DiffItem> out;
    std::unordered_set<std::string> seen;

    for (const auto& curr : current.entries) {
        seen.insert(curr.name);
        DiffItem d;
        d.name = curr.name;
        d.new_ok = curr.ok;
        d.new_rva = curr.base_rva;

        auto it = prev_map.find(curr.name);
        if (it == prev_map.end()) {
            d.status = "ADDED";
        } else {
            const ResolvedEntry* prev = it->second;
            d.old_ok = prev->ok;
            d.old_rva = prev->base_rva;
            if (prev->ok && !curr.ok) {
                d.status = "BROKEN";
            } else if (!prev->ok && curr.ok) {
                d.status = "FIXED";
            } else if (!prev->ok && !curr.ok) {
                d.status = "BROKEN";
            } else if (prev->base_rva == curr.base_rva) {
                d.status = "UNCHANGED";
            } else {
                d.status = "CHANGED";
                d.delta = static_cast<int64_t>(curr.base_rva) - static_cast<int64_t>(prev->base_rva);
            }
        }
        out.push_back(std::move(d));
    }

    for (const auto& prev : previous.entries) {
        if (seen.count(prev.name) == 0) {
            DiffItem d;
            d.name = prev.name;
            d.status = "REMOVED";
            d.old_ok = prev.ok;
            d.old_rva = prev.base_rva;
            out.push_back(std::move(d));
        }
    }

    return out;
}

}
