#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "ct_codec.hpp"
#include "exporters.hpp"
#include "net_monitor.hpp"
#include "profile.hpp"
#include "scanner.hpp"
#include "win_process.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

std::atomic<bool> g_stop_watch(false);

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
        g_stop_watch.store(true);
        return TRUE;
    }
    return FALSE;
}

void print_usage() {
    std::cout
        << "offsync 0.1.0 - Read-only Windows offset sync, .CT/.hpp exporter, and per-PID network monitor\n\n"
        << "Usage:\n"
        << "  offsync init --process <name|pid> --out <profile.json> [--net]\n"
        << "  offsync init --from-ct <table.ct> [--process <name>] --out <profile.json>\n"
        << "  offsync sync --profile <profile.json> [options]\n"
        << "  offsync watch --profile <profile.json> [options]\n\n"
        << "Sync options:\n"
        << "  --profile <path>     Input JSON profile\n"
        << "  --pid <pid>          Override target process PID\n"
        << "  --process <name>     Override target process name\n"
        << "  --out-ct <path>      Export updated Cheat Engine .CT table\n"
        << "  --out-hpp <path>     Export C++17 constexpr offsets header\n"
        << "  --out-json <path>    Export resolved JSON snapshot\n"
        << "  --diff <prev.json>   Compare resolved RVAs against a previous JSON snapshot\n"
        << "  --net                Include active TCP/UDP endpoints for target PID\n"
        << "  --rdns               Perform reverse DNS lookup on remote endpoints\n"
        << "  --strict             Exit with code 2 if any entry fails to resolve\n\n"
        << "Watch options:\n"
        << "  --profile <path>     Input JSON profile\n"
        << "  --pid <pid>          Override target process PID\n"
        << "  --process <name>     Override target process name\n"
        << "  --interval <ms>      Poll interval in milliseconds (default: 1000)\n"
        << "  --cycles <n>         Stop after N poll cycles (default: 0 = unlimited)\n"
        << "  --net                Log new/closed TCP/UDP endpoints live\n"
        << "  --rdns               Perform reverse DNS lookup on remote endpoints\n\n"
        << "General:\n"
        << "  -h, --help           Show this help\n"
        << "  -v, --version        Show version\n";
}

bool parse_pid_arg(const std::string& s, uint32_t& out_pid) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    uint64_t val = 0;
    if (!offsync::parse_u64_hex_or_dec(s, val) || val == 0 || val > 0xFFFFFFFFULL) {
        return false;
    }
    out_pid = static_cast<uint32_t>(val);
    return true;
}

bool open_target(const std::string& process_arg, uint32_t pid_override, offsync::WinProcess& proc, std::string& error) {
    if (pid_override != 0) {
        return proc.open(pid_override, error);
    }
    uint32_t parsed_pid = 0;
    if (parse_pid_arg(process_arg, parsed_pid)) {
        return proc.open(parsed_pid, error);
    }
    if (process_arg.empty()) {
        error = "No target process name or PID provided";
        return false;
    }
    return proc.open_by_name(process_arg, error);
}

void print_entries_table(const std::vector<offsync::ResolvedEntry>& entries) {
    std::cout << "\nResolved Entries:\n";
    std::cout << std::left
              << std::setw(22) << "NAME"
              << std::setw(10) << "STATUS"
              << std::setw(16) << "BASE_RVA"
              << std::setw(18) << "FINAL_ADDR"
              << std::setw(10) << "TYPE"
              << "VALUE / ERROR\n";
    std::cout << std::string(90, '-') << "\n";
    for (const auto& e : entries) {
        std::cout << std::left
                  << std::setw(22) << e.name
                  << std::setw(10) << (e.ok ? "OK" : "FAIL")
                  << std::setw(16) << (e.ok ? offsync::format_hex(e.base_rva) : "-")
                  << std::setw(18) << (e.ok ? offsync::format_hex(e.final_address) : "-")
                  << std::setw(10) << offsync::value_type_to_string(e.type)
                  << (e.ok ? e.value : e.error) << "\n";
    }
}

void print_diff_table(const std::vector<offsync::DiffItem>& diffs) {
    std::cout << "\nOffset Diff:\n";
    std::cout << std::left
              << std::setw(22) << "NAME"
              << std::setw(12) << "STATUS"
              << std::setw(16) << "OLD_RVA"
              << std::setw(16) << "NEW_RVA"
              << "DELTA\n";
    std::cout << std::string(78, '-') << "\n";
    for (const auto& d : diffs) {
        std::cout << std::left
                  << std::setw(22) << d.name
                  << std::setw(12) << d.status
                  << std::setw(16) << (d.old_ok ? offsync::format_hex(d.old_rva) : "-")
                  << std::setw(16) << (d.new_ok ? offsync::format_hex(d.new_rva) : "-")
                  << (d.status == "CHANGED" ? offsync::format_signed_hex(d.delta) : "-") << "\n";
    }
}

void print_network_table(const std::vector<offsync::NetworkEndpoint>& endpoints) {
    std::cout << "\nActive Network Endpoints (" << endpoints.size() << "):\n";
    if (endpoints.empty()) {
        std::cout << "  (none)\n";
        return;
    }
    std::cout << std::left
              << std::setw(8) << "PROTO"
              << std::setw(24) << "LOCAL"
              << std::setw(24) << "REMOTE"
              << std::setw(14) << "STATE"
              << "HOST\n";
    std::cout << std::string(86, '-') << "\n";
    for (const auto& ep : endpoints) {
        std::string local = ep.local_addr + ":" + std::to_string(ep.local_port);
        std::string remote = ep.remote_port > 0
            ? (ep.remote_addr + ":" + std::to_string(ep.remote_port))
            : ep.remote_addr;
        std::cout << std::left
                  << std::setw(8) << ep.protocol
                  << std::setw(24) << local
                  << std::setw(24) << remote
                  << std::setw(14) << ep.state
                  << (ep.remote_host.empty() ? "-" : ep.remote_host) << "\n";
    }
}

int cmd_init(const std::vector<std::string>& args) {
    std::string process_arg;
    std::string from_ct;
    std::string out_path;
    bool show_net = false;
    bool rdns = false;

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--process" && i + 1 < args.size()) {
            process_arg = args[++i];
        } else if (args[i] == "--from-ct" && i + 1 < args.size()) {
            from_ct = args[++i];
        } else if (args[i] == "--out" && i + 1 < args.size()) {
            out_path = args[++i];
        } else if (args[i] == "--net") {
            show_net = true;
        } else if (args[i] == "--rdns") {
            rdns = true;
        } else {
            std::cerr << "Unknown or incomplete argument: " << args[i] << "\n";
            return 1;
        }
    }

    if (out_path.empty()) {
        std::cerr << "init requires --out <profile.json>\n";
        return 1;
    }

    offsync::Profile profile;
    std::string err;

    if (!from_ct.empty()) {
        if (!offsync::import_ct_file(from_ct, process_arg, profile, err)) {
            std::cerr << "Error: " << err << "\n";
            return 1;
        }
        if (!offsync::save_profile(out_path, profile, err)) {
            std::cerr << "Error: " << err << "\n";
            return 1;
        }
        std::cout << "Imported " << profile.entries.size() << " entries from " << from_ct << " -> " << out_path << "\n";
        return 0;
    }

    if (process_arg.empty()) {
        std::cerr << "init requires either --process <name|pid> or --from-ct <table.ct>\n";
        return 1;
    }

    offsync::WinProcess proc;
    if (!open_target(process_arg, 0, proc, err)) {
        std::cerr << "Error: " << err << "\n";
        return 1;
    }

    auto mods = proc.list_modules();
    std::string main_mod = mods.empty() ? proc.name() : mods.front().name;
    profile.process = proc.name().empty() ? main_mod : proc.name();
    profile.module = main_mod;

    if (!offsync::save_profile(out_path, profile, err)) {
        std::cerr << "Error: " << err << "\n";
        return 1;
    }

    std::cout << "Initialized profile for " << profile.process
              << " (PID " << proc.pid() << ", " << (proc.is_wow64() ? "x86" : "x64")
              << ", " << mods.size() << " modules) -> " << out_path << "\n";

    if (!mods.empty()) {
        std::cout << "Main module: " << mods.front().name
                  << " base=" << offsync::format_hex(mods.front().base)
                  << " size=" << offsync::format_hex(mods.front().size) << "\n";
    }

    if (show_net) {
        offsync::NetworkMonitor net;
        auto endpoints = net.snapshot(proc.pid(), rdns);
        print_network_table(endpoints);
    }

    return 0;
}

int cmd_sync(const std::vector<std::string>& args) {
    std::string profile_path;
    std::string process_override;
    uint32_t pid_override = 0;
    std::string out_ct;
    std::string out_hpp;
    std::string out_json;
    std::string diff_path;
    bool include_net = false;
    bool rdns = false;
    bool strict = false;

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--profile" && i + 1 < args.size()) {
            profile_path = args[++i];
        } else if (args[i] == "--process" && i + 1 < args.size()) {
            process_override = args[++i];
        } else if (args[i] == "--pid" && i + 1 < args.size()) {
            if (!parse_pid_arg(args[++i], pid_override)) {
                std::cerr << "Invalid --pid value\n";
                return 1;
            }
        } else if (args[i] == "--out-ct" && i + 1 < args.size()) {
            out_ct = args[++i];
        } else if (args[i] == "--out-hpp" && i + 1 < args.size()) {
            out_hpp = args[++i];
        } else if (args[i] == "--out-json" && i + 1 < args.size()) {
            out_json = args[++i];
        } else if (args[i] == "--diff" && i + 1 < args.size()) {
            diff_path = args[++i];
        } else if (args[i] == "--net") {
            include_net = true;
        } else if (args[i] == "--rdns") {
            rdns = true;
        } else if (args[i] == "--strict") {
            strict = true;
        } else {
            std::cerr << "Unknown or incomplete argument: " << args[i] << "\n";
            return 1;
        }
    }

    if (profile_path.empty()) {
        std::cerr << "sync requires --profile <profile.json>\n";
        return 1;
    }

    offsync::Profile profile;
    std::string err;
    if (!offsync::load_profile(profile_path, profile, err)) {
        std::cerr << "Error loading profile: " << err << "\n";
        return 1;
    }

    std::string target_proc = process_override.empty() ? profile.process : process_override;
    offsync::WinProcess proc;
    if (!open_target(target_proc, pid_override, proc, err)) {
        std::cerr << "Error opening target: " << err << "\n";
        return 1;
    }

    offsync::ModuleInfo main_mod{};
    proc.find_module(profile.module, main_mod);

    offsync::Snapshot snap;
    snap.timestamp_utc = offsync::current_utc_timestamp();
    snap.process = proc.name().empty() ? target_proc : proc.name();
    snap.pid = proc.pid();
    snap.module = main_mod.name.empty() ? profile.module : main_mod.name;
    snap.module_base = main_mod.base;
    snap.module_size = main_mod.size;

    size_t ok_count = 0;
    for (const auto& entry : profile.entries) {
        auto resolved = offsync::resolve_entry(proc, profile, entry);
        if (resolved.ok) ++ok_count;
        snap.entries.push_back(std::move(resolved));
    }

    if (include_net) {
        offsync::NetworkMonitor net;
        snap.network = net.snapshot(proc.pid(), rdns);
    }

    std::cout << "Target: " << snap.process << " (PID " << snap.pid << ", "
              << (proc.is_wow64() ? "x86" : "x64") << ") | Module: " << snap.module
              << " @ " << offsync::format_hex(snap.module_base)
              << " (" << ok_count << "/" << snap.entries.size() << " resolved)\n";

    print_entries_table(snap.entries);

    std::vector<offsync::DiffItem> diffs;
    bool has_diff = false;
    if (!diff_path.empty()) {
        offsync::Snapshot prev;
        if (!offsync::load_snapshot(diff_path, prev, err)) {
            std::cerr << "Error loading diff baseline: " << err << "\n";
            return 1;
        }
        diffs = offsync::compute_diff(prev, snap);
        has_diff = true;
        print_diff_table(diffs);
    }

    if (include_net) {
        print_network_table(snap.network);
    }

    if (!out_ct.empty()) {
        if (!offsync::export_ct_file(out_ct, snap, err)) {
            std::cerr << "Error exporting .CT: " << err << "\n";
            return 1;
        }
        std::cout << "\nExported Cheat Engine table -> " << out_ct << "\n";
    }

    if (!out_hpp.empty()) {
        if (!offsync::export_hpp_file(out_hpp, snap, err)) {
            std::cerr << "Error exporting .hpp: " << err << "\n";
            return 1;
        }
        std::cout << "Exported C++ header -> " << out_hpp << "\n";
    }

    if (!out_json.empty()) {
        if (!offsync::export_json_snapshot(out_json, snap, diffs, has_diff, err)) {
            std::cerr << "Error exporting JSON snapshot: " << err << "\n";
            return 1;
        }
        std::cout << "Exported JSON snapshot -> " << out_json << "\n";
    }

    if (strict && ok_count != snap.entries.size()) {
        return 2;
    }
    return 0;
}

int cmd_watch(const std::vector<std::string>& args) {
    std::string profile_path;
    std::string process_override;
    uint32_t pid_override = 0;
    uint32_t interval_ms = 1000;
    uint32_t max_cycles = 0;
    bool include_net = false;
    bool rdns = false;

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--profile" && i + 1 < args.size()) {
            profile_path = args[++i];
        } else if (args[i] == "--process" && i + 1 < args.size()) {
            process_override = args[++i];
        } else if (args[i] == "--pid" && i + 1 < args.size()) {
            if (!parse_pid_arg(args[++i], pid_override)) {
                std::cerr << "Invalid --pid value\n";
                return 1;
            }
        } else if (args[i] == "--interval" && i + 1 < args.size()) {
            uint64_t ms = 0;
            if (!offsync::parse_u64_hex_or_dec(args[++i], ms) || ms < 50) {
                std::cerr << "Invalid --interval value (minimum 50ms)\n";
                return 1;
            }
            interval_ms = static_cast<uint32_t>(ms);
        } else if (args[i] == "--cycles" && i + 1 < args.size()) {
            uint64_t cyc = 0;
            if (!offsync::parse_u64_hex_or_dec(args[++i], cyc)) {
                std::cerr << "Invalid --cycles value\n";
                return 1;
            }
            max_cycles = static_cast<uint32_t>(cyc);
        } else if (args[i] == "--net") {
            include_net = true;
        } else if (args[i] == "--rdns") {
            rdns = true;
        } else {
            std::cerr << "Unknown or incomplete argument: " << args[i] << "\n";
            return 1;
        }
    }

    if (profile_path.empty()) {
        std::cerr << "watch requires --profile <profile.json>\n";
        return 1;
    }

    offsync::Profile profile;
    std::string err;
    if (!offsync::load_profile(profile_path, profile, err)) {
        std::cerr << "Error loading profile: " << err << "\n";
        return 1;
    }

    std::string target_proc = process_override.empty() ? profile.process : process_override;
    offsync::WinProcess proc;
    if (!open_target(target_proc, pid_override, proc, err)) {
        std::cerr << "Error opening target: " << err << "\n";
        return 1;
    }

    g_stop_watch.store(false);
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);

    std::cout << "Watching " << (proc.name().empty() ? target_proc : proc.name())
              << " (PID " << proc.pid() << ") every " << interval_ms << "ms. Press Ctrl+C to stop.\n";

    std::vector<offsync::ResolvedEntry> resolved;
    for (const auto& entry : profile.entries) {
        resolved.push_back(offsync::resolve_entry(proc, profile, entry));
    }
    print_entries_table(resolved);

    std::unordered_map<std::string, std::string> last_values;
    for (const auto& r : resolved) {
        if (r.ok) last_values[r.name] = r.value;
    }

    offsync::NetworkMonitor net;
    std::vector<offsync::NetworkEndpoint> last_net;
    if (include_net) {
        last_net = net.snapshot(proc.pid(), rdns);
        print_network_table(last_net);
    }

    uint32_t cycle = 0;
    while (!g_stop_watch.load()) {
        if (max_cycles > 0 && cycle >= max_cycles) break;
        ++cycle;

        std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        if (g_stop_watch.load()) break;

        std::string ts = offsync::current_utc_timestamp();

        for (size_t i = 0; i < profile.entries.size(); ++i) {
            if (resolved[i].base_address != 0) {
                offsync::refresh_resolved_entry(proc, resolved[i]);
            } else {
                resolved[i] = offsync::resolve_entry(proc, profile, profile.entries[i]);
            }
            const auto& updated = resolved[i];
            if (!updated.ok) {
                if (last_values.count(updated.name) > 0) {
                    std::cout << "[" << ts << "] [MEM !] " << updated.name << ": " << updated.error << "\n";
                    last_values.erase(updated.name);
                }
                continue;
            }
            auto it = last_values.find(updated.name);
            if (it == last_values.end()) {
                std::cout << "[" << ts << "] [MEM +] " << updated.name << " = " << updated.value
                          << " (" << offsync::format_hex(updated.final_address) << ")\n";
                last_values[updated.name] = updated.value;
            } else if (it->second != updated.value) {
                std::cout << "[" << ts << "] [MEM ~] " << updated.name << ": " << it->second
                          << " -> " << updated.value << " (" << offsync::format_hex(updated.final_address) << ")\n";
                it->second = updated.value;
            }
        }

        if (include_net) {
            auto curr_net = net.snapshot(proc.pid(), rdns);
            auto delta = offsync::NetworkMonitor::diff(last_net, curr_net);
            for (const auto& ep : delta.added) {
                std::string host_part = ep.remote_host.empty() ? "" : (" (" + ep.remote_host + ")");
                std::cout << "[" << ts << "] [NET +] " << ep.protocol << " "
                          << ep.local_addr << ":" << ep.local_port << " -> "
                          << ep.remote_addr << ":" << ep.remote_port << " [" << ep.state << "]" << host_part << "\n";
            }
            for (const auto& ep : delta.removed) {
                std::cout << "[" << ts << "] [NET -] " << ep.protocol << " "
                          << ep.local_addr << ":" << ep.local_port << " -> "
                          << ep.remote_addr << ":" << ep.remote_port << " [" << ep.state << "]\n";
            }
            last_net = std::move(curr_net);
        }
        std::cout.flush();
    }

    return 0;
}

}

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    std::string cmd = argv[1];
    std::vector<std::string> args;
    for (int i = 2; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }

    if (cmd == "-h" || cmd == "--help" || cmd == "help") {
        print_usage();
        return 0;
    }
    if (cmd == "-v" || cmd == "--version") {
        std::cout << "offsync 0.1.0\n";
        return 0;
    }
    if (cmd == "init") {
        return cmd_init(args);
    }
    if (cmd == "sync") {
        return cmd_sync(args);
    }
    if (cmd == "watch") {
        return cmd_watch(args);
    }

    std::cerr << "Unknown command: " << cmd << "\n\n";
    print_usage();
    return 1;
}
