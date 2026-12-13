#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

namespace {

struct Stats {
    uint8_t pad[0x20];
    int32_t hp;
    float speed;
    char tag[16];
};

struct Player {
    uint8_t pad[0x18];
    Stats* stats;
};

struct AnchorBlock {
    uint8_t magic[16];
    Player* root_ptr;
};

static_assert(offsetof(AnchorBlock, root_ptr) == 0x10, "Unexpected root_ptr offset");
static_assert(offsetof(Player, stats) == 0x18, "Unexpected stats offset");
static_assert(offsetof(Stats, hp) == 0x20, "Unexpected hp offset");
static_assert(offsetof(Stats, speed) == 0x24, "Unexpected speed offset");
static_assert(offsetof(Stats, tag) == 0x28, "Unexpected tag offset");

Stats g_stats{};
Player g_player{};

alignas(16) AnchorBlock g_anchor = {
    { 0xAE, 0x51, 0xF3, 0x19, 0x84, 0x2B, 0x77, 0xC1, 0x09, 0xE2, 0x4D, 0x6A, 0x91, 0x3C, 0xB8, 0x55 },
    nullptr
};

alignas(16) uint8_t g_rip_stub[16] = {
    0xB7, 0x8B, 0x05, 0x00, 0x00, 0x00, 0x00,
    0x90, 0xDE, 0xAD, 0xC0, 0xDE, 0x55, 0xAA, 0x77, 0x33
};

}

int main(int argc, char** argv) {
    bool mutate = false;
    int duration_ms = 15000;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--mutate") {
            mutate = true;
        } else if (arg == "--duration" && i + 1 < argc) {
            duration_ms = std::stoi(argv[++i]);
        }
    }

    g_stats.hp = 1337;
    g_stats.speed = 9.5f;
    std::strncpy(g_stats.tag, "OFFSYNC_OK", sizeof(g_stats.tag) - 1);
    g_player.stats = &g_stats;
    g_anchor.root_ptr = &g_player;

    g_anchor.magic[0] ^= 0xFF;
    g_rip_stub[0] ^= 0xFF;

    intptr_t diff = reinterpret_cast<intptr_t>(&g_anchor.root_ptr) - reinterpret_cast<intptr_t>(g_rip_stub + 7);
    int32_t disp32 = static_cast<int32_t>(diff);
    std::memcpy(g_rip_stub + 3, &disp32, sizeof(disp32));

    WSADATA wsa{};
    SOCKET sock = INVALID_SOCKET;
    uint16_t bound_port = 0;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
        sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock != INVALID_SOCKET) {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.S_un.S_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = 0;
            if (bind(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0 &&
                listen(sock, 4) == 0) {
                sockaddr_in bound{};
                int len = sizeof(bound);
                if (getsockname(sock, reinterpret_cast<sockaddr*>(&bound), &len) == 0) {
                    bound_port = ntohs(bound.sin_port);
                }
            }
        }
    }

    HMODULE base = GetModuleHandleW(nullptr);
    uint64_t root_rva = reinterpret_cast<uint64_t>(&g_anchor.root_ptr) - reinterpret_cast<uint64_t>(base);

    char line[256];
    std::snprintf(
        line,
        sizeof(line),
        "READY PID=%lu PORT=%u ROOT_RVA=0x%llX\n",
        static_cast<unsigned long>(GetCurrentProcessId()),
        static_cast<unsigned int>(bound_port),
        static_cast<unsigned long long>(root_rva)
    );
    std::cout << line << std::flush;

    if (mutate) {
        std::this_thread::sleep_for(std::chrono::milliseconds(350));
        g_stats.hp = 2026;
        g_stats.speed = 12.25f;
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(duration_ms));

    if (sock != INVALID_SOCKET) {
        closesocket(sock);
    }
    WSACleanup();
    return 0;
}
