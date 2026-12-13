# offsync

Zero-dependency, read-only C++17 CLI companion tool for Windows reverse engineering and desktop application research.

`offsync` automates offset maintenance across updates for known processes: it resolves IDA-style AOB signatures, x64 RIP-relative targets, and multi-level pointer chains in one command, exports updated Cheat Engine tables (`.CT`), C++17 offset headers (`.hpp`), and diffable JSON snapshots, and correlates live per-PID TCP/UDP network endpoints via native Win32 APIs (zero drivers, zero admin privileges).

## Features

- **100% Read-Only Memory Access** — opens target processes strictly with `PROCESS_VM_READ | PROCESS_QUERY_INFORMATION`.
- **Zero External Dependencies** — built-in JSON parser/serializer, `.CT` XML codec, and Win32 API bindings (`iphlpapi`, `ws2_32`).
- **Signature & Pointer Resolution** — supports `aob`, x64 `aob_rip` (`match + insn_len + rel32`), and `pointer_chain` entries across x64 and WoW64 processes.
- **Cheat Engine Round-Trip** — bootstrap profiles from an existing Cheat Engine table (`init --from-ct`) and export freshly synced `.CT` files (`sync --out-ct`) with Cheat Engine's offset ordering preserved.
- **C++17 Header & Version Diffing** — emit `#pragma once` `constexpr` offset headers (`--out-hpp`) and compare snapshots across binary updates (`--diff prev.json`).
- **Native Per-PID Network Monitor** — inspects active IPv4/IPv6 TCP and UDP endpoints via `GetExtendedTcpTable` / `GetExtendedUdpTable`, with optional cached reverse DNS (`--rdns`) and live connect/close tracking in `watch` mode.

## Build

Requires Windows with `g++` (MSYS2/MinGW), `clang++`, or MSVC + CMake.

### PowerShell (`g++` or `clang++`)

```powershell
.\build.ps1
```

### Make

```bash
make
```

### CMake

```powershell
cmake -B build
cmake --build build --config Release
```

## Usage

### 1. Bootstrap a Profile

From a running process:

```powershell
.\build\offsync.exe init --process target.exe --out target.json --net
```

Or import an existing Cheat Engine `.CT` table:

```powershell
.\build\offsync.exe init --from-ct old_table.ct --process target.exe --out target.json
```

### 2. Resolve Offsets & Export Artifacts

```powershell
.\build\offsync.exe sync `
  --profile target.json `
  --out-ct updated.ct `
  --out-hpp offsets.hpp `
  --out-json snapshot.json `
  --diff previous_snapshot.json `
  --net --rdns
```

### 3. Watch Live Memory & Network Activity

```powershell
.\build\offsync.exe watch --profile target.json --interval 500 --net --rdns
```

Example live output:

```text
[2026-12-13T06:00:01Z] [MEM ~] player_hp: 1337 -> 2026 (0x7FF7A1204020)
[2026-12-13T06:00:02Z] [NET +] TCP4 127.0.0.1:51420 -> 93.184.216.34:443 [ESTABLISHED]
```

## Profile Schema

See [examples/sample_profile.json](examples/sample_profile.json):

```json
{
  "process": "target.exe",
  "module": "target.exe",
  "entries": [
    {
      "name": "player_hp",
      "description": "Player Health via RIP-relative signature",
      "kind": "aob_rip",
      "pattern": "48 8B 05 ? ? ? ? 8B 40 10",
      "opcode_offset": 3,
      "instruction_length": 7,
      "offsets": ["0x18", "0x20"],
      "type": "int32"
    }
  ]
}
```

Supported `kind` values: `aob`, `aob_rip`, `pointer_chain`.
Supported `type` values: `int32`, `uint32`, `int64`, `uint64`, `float`, `double`, `string`, `bytes`.

## Testing

The repository includes a controlled local test binary (`tests/dummy_target.cpp`) and an end-to-end verification suite:

```powershell
.\build.ps1
.\tests\run_tests.ps1
```

## Disclaimer

`offsync` is a read-only research and diagnostic utility intended solely for authorized security testing, reverse engineering labs, and software owned or explicitly authorized by the user.

## License

MIT
