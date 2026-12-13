#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <tlhelp32.h>

#include "win_process.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace offsync {

namespace {

std::string wide_to_utf8(const wchar_t* wstr) {
    if (!wstr || wstr[0] == L'\0') return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::string lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool equals_ci(const std::string& a, const std::string& b) {
    return lower_ascii(a) == lower_ascii(b);
}

std::string format_win32_error(DWORD code) {
    char* msg = nullptr;
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD len = FormatMessageA(flags, nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<LPSTR>(&msg), 0, nullptr);
    std::string res = "Win32 error " + std::to_string(code);
    if (len > 0 && msg) {
        std::string text(msg, len);
        while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) {
            text.pop_back();
        }
        res += ": " + text;
        LocalFree(msg);
    }
    return res;
}

}

WinProcess::WinProcess() : handle_(nullptr), pid_(0), is_wow64_(false) {}

WinProcess::~WinProcess() {
    close();
}

WinProcess::WinProcess(WinProcess&& other) noexcept
    : handle_(other.handle_),
      pid_(other.pid_),
      name_(std::move(other.name_)),
      is_wow64_(other.is_wow64_) {
    other.handle_ = nullptr;
    other.pid_ = 0;
    other.is_wow64_ = false;
}

WinProcess& WinProcess::operator=(WinProcess&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        pid_ = other.pid_;
        name_ = std::move(other.name_);
        is_wow64_ = other.is_wow64_;
        other.handle_ = nullptr;
        other.pid_ = 0;
        other.is_wow64_ = false;
    }
    return *this;
}

std::vector<ProcessInfo> WinProcess::list_processes() {
    std::vector<ProcessInfo> result;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return result;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            ProcessInfo info;
            info.pid = static_cast<uint32_t>(entry.th32ProcessID);
            info.name = wide_to_utf8(entry.szExeFile);
            result.push_back(std::move(info));
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return result;
}

bool WinProcess::find_pid_by_name(const std::string& name, uint32_t& out_pid, std::string& out_name) {
    std::string target = lower_ascii(name);
    std::string target_exe = target;
    if (target_exe.size() < 4 || target_exe.substr(target_exe.size() - 4) != ".exe") {
        target_exe += ".exe";
    }
    auto procs = list_processes();
    for (const auto& p : procs) {
        std::string lp = lower_ascii(p.name);
        if (lp == target || lp == target_exe) {
            out_pid = p.pid;
            out_name = p.name;
            return true;
        }
    }
    return false;
}

bool WinProcess::open(uint32_t pid, std::string& error) {
    close();
    DWORD access = PROCESS_VM_READ | PROCESS_QUERY_INFORMATION;
    HANDLE h = OpenProcess(access, FALSE, static_cast<DWORD>(pid));
    if (!h) {
        error = "OpenProcess failed for PID " + std::to_string(pid) + " (" + format_win32_error(GetLastError()) + ")";
        return false;
    }
    handle_ = h;
    pid_ = pid;
    name_.clear();
    for (const auto& p : list_processes()) {
        if (p.pid == pid) {
            name_ = p.name;
            break;
        }
    }
    BOOL wow64 = FALSE;
    if (IsWow64Process(h, &wow64)) {
        is_wow64_ = (wow64 == TRUE);
    } else {
        is_wow64_ = false;
    }
    return true;
}

bool WinProcess::open_by_name(const std::string& name, std::string& error) {
    uint32_t found_pid = 0;
    std::string found_name;
    if (!find_pid_by_name(name, found_pid, found_name)) {
        error = "Process not found: " + name;
        return false;
    }
    if (!open(found_pid, error)) {
        return false;
    }
    if (name_.empty()) {
        name_ = found_name;
    }
    return true;
}

void WinProcess::close() {
    if (handle_) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
    pid_ = 0;
    name_.clear();
    is_wow64_ = false;
}

bool WinProcess::is_open() const { return handle_ != nullptr; }
uint32_t WinProcess::pid() const { return pid_; }
const std::string& WinProcess::name() const { return name_; }
bool WinProcess::is_wow64() const { return is_wow64_; }

size_t WinProcess::pointer_size() const {
    if (is_wow64_) return 4;
    return sizeof(void*);
}

std::vector<ModuleInfo> WinProcess::list_modules() const {
    std::vector<ModuleInfo> result;
    if (pid_ == 0) return result;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, static_cast<DWORD>(pid_));
    if (snap == INVALID_HANDLE_VALUE) {
        return result;
    }
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Module32FirstW(snap, &entry)) {
        do {
            ModuleInfo mod;
            mod.name = wide_to_utf8(entry.szModule);
            mod.path = wide_to_utf8(entry.szExePath);
            mod.base = reinterpret_cast<uint64_t>(entry.modBaseAddr);
            mod.size = static_cast<uint64_t>(entry.modBaseSize);
            result.push_back(std::move(mod));
        } while (Module32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return result;
}

bool WinProcess::find_module(const std::string& module_name, ModuleInfo& out) const {
    auto mods = list_modules();
    if (mods.empty()) return false;
    if (module_name.empty()) {
        out = mods.front();
        return true;
    }
    for (const auto& m : mods) {
        if (equals_ci(m.name, module_name)) {
            out = m;
            return true;
        }
    }
    std::string with_exe = module_name + ".exe";
    for (const auto& m : mods) {
        if (equals_ci(m.name, with_exe)) {
            out = m;
            return true;
        }
    }
    return false;
}

std::vector<MemoryRegion> WinProcess::list_memory_regions() const {
    std::vector<MemoryRegion> regions;
    if (!handle_) return regions;
    uintptr_t addr = 0;
    MEMORY_BASIC_INFORMATION mbi{};
    while (VirtualQueryEx(static_cast<HANDLE>(handle_), reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        MemoryRegion r;
        r.base = reinterpret_cast<uint64_t>(mbi.BaseAddress);
        r.size = static_cast<uint64_t>(mbi.RegionSize);
        r.protect = static_cast<uint32_t>(mbi.Protect);
        r.state = static_cast<uint32_t>(mbi.State);
        r.type = static_cast<uint32_t>(mbi.Type);
        regions.push_back(r);
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr) break;
        addr = next;
    }
    return regions;
}

bool WinProcess::read_bytes(uint64_t address, void* buffer, size_t size, size_t* bytes_read) const {
    if (!handle_ || !buffer || size == 0) return false;
    SIZE_T read_count = 0;
    BOOL ok = ReadProcessMemory(
        static_cast<HANDLE>(handle_),
        reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(address)),
        buffer,
        size,
        &read_count
    );
    if (bytes_read) {
        *bytes_read = static_cast<size_t>(read_count);
    }
    return ok != FALSE && read_count > 0;
}

}
