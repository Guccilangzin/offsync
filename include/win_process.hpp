#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace offsync {

struct ProcessInfo {
    uint32_t pid = 0;
    std::string name;
};

struct ModuleInfo {
    std::string name;
    std::string path;
    uint64_t base = 0;
    uint64_t size = 0;
};

struct MemoryRegion {
    uint64_t base = 0;
    uint64_t size = 0;
    uint32_t protect = 0;
    uint32_t state = 0;
    uint32_t type = 0;
};

class WinProcess {
public:
    WinProcess();
    ~WinProcess();

    WinProcess(const WinProcess&) = delete;
    WinProcess& operator=(const WinProcess&) = delete;

    WinProcess(WinProcess&& other) noexcept;
    WinProcess& operator=(WinProcess&& other) noexcept;

    static std::vector<ProcessInfo> list_processes();
    static bool find_pid_by_name(const std::string& name, uint32_t& out_pid, std::string& out_name);

    bool open(uint32_t pid, std::string& error);
    bool open_by_name(const std::string& name, std::string& error);
    void close();

    bool is_open() const;
    uint32_t pid() const;
    const std::string& name() const;
    bool is_wow64() const;
    size_t pointer_size() const;

    std::vector<ModuleInfo> list_modules() const;
    bool find_module(const std::string& module_name, ModuleInfo& out) const;
    std::vector<MemoryRegion> list_memory_regions() const;

    bool read_bytes(uint64_t address, void* buffer, size_t size, size_t* bytes_read = nullptr) const;

    template <typename T>
    bool read(uint64_t address, T& out) const {
        size_t got = 0;
        return read_bytes(address, &out, sizeof(T), &got) && got == sizeof(T);
    }

private:
    void* handle_;
    uint32_t pid_;
    std::string name_;
    bool is_wow64_;
};

}
