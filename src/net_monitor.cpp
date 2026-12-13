#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include "net_monitor.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace offsync {

namespace {

std::string tcp_state_to_string(DWORD state) {
    switch (state) {
        case MIB_TCP_STATE_CLOSED: return "CLOSED";
        case MIB_TCP_STATE_LISTEN: return "LISTEN";
        case MIB_TCP_STATE_SYN_SENT: return "SYN_SENT";
        case MIB_TCP_STATE_SYN_RCVD: return "SYN_RCVD";
        case MIB_TCP_STATE_ESTAB: return "ESTABLISHED";
        case MIB_TCP_STATE_FIN_WAIT1: return "FIN_WAIT1";
        case MIB_TCP_STATE_FIN_WAIT2: return "FIN_WAIT2";
        case MIB_TCP_STATE_CLOSE_WAIT: return "CLOSE_WAIT";
        case MIB_TCP_STATE_CLOSING: return "CLOSING";
        case MIB_TCP_STATE_LAST_ACK: return "LAST_ACK";
        case MIB_TCP_STATE_TIME_WAIT: return "TIME_WAIT";
        case MIB_TCP_STATE_DELETE_TCB: return "DELETE_TCB";
        default: return "UNKNOWN";
    }
}

std::string format_ipv4(DWORD addr_net_order) {
    IN_ADDR addr{};
    addr.S_un.S_addr = addr_net_order;
    char buf[INET_ADDRSTRLEN] = {};
    if (inet_ntop(AF_INET, &addr, buf, sizeof(buf))) {
        return std::string(buf);
    }
    return "0.0.0.0";
}

std::string format_ipv6(const UCHAR bytes[16]) {
    IN6_ADDR addr{};
    std::memcpy(&addr, bytes, 16);
    char buf[INET6_ADDRSTRLEN] = {};
    if (inet_ntop(AF_INET6, &addr, buf, sizeof(buf))) {
        return std::string(buf);
    }
    return "::";
}

uint16_t port_from_dw(DWORD raw_port) {
    return ntohs(static_cast<u_short>(raw_port & 0xFFFF));
}

}

NetworkMonitor::NetworkMonitor() : wsa_ready_(false) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
        wsa_ready_ = true;
    }
}

NetworkMonitor::~NetworkMonitor() {
    if (wsa_ready_) {
        WSACleanup();
    }
}

std::string NetworkMonitor::lookup_rdns_ipv4(uint32_t ipv4_net_order, const std::string& ip_str) {
    if (!wsa_ready_ || ipv4_net_order == 0 || ip_str == "0.0.0.0") return {};
    auto it = rdns_cache_.find(ip_str);
    if (it != rdns_cache_.end()) return it->second;

    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_addr.S_un.S_addr = ipv4_net_order;
    char host[NI_MAXHOST] = {};
    std::string resolved;
    if (getnameinfo(reinterpret_cast<const sockaddr*>(&sa), sizeof(sa), host, sizeof(host), nullptr, 0, NI_NAMEREQD) == 0) {
        resolved = host;
    }
    rdns_cache_[ip_str] = resolved;
    return resolved;
}

std::string NetworkMonitor::lookup_rdns_ipv6(const uint8_t ipv6_bytes[16], const std::string& ip_str) {
    if (!wsa_ready_ || ip_str == "::") return {};
    bool all_zero = true;
    for (int i = 0; i < 16; ++i) {
        if (ipv6_bytes[i] != 0) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) return {};
    auto it = rdns_cache_.find(ip_str);
    if (it != rdns_cache_.end()) return it->second;

    sockaddr_in6 sa{};
    sa.sin6_family = AF_INET6;
    std::memcpy(&sa.sin6_addr, ipv6_bytes, 16);
    char host[NI_MAXHOST] = {};
    std::string resolved;
    if (getnameinfo(reinterpret_cast<const sockaddr*>(&sa), sizeof(sa), host, sizeof(host), nullptr, 0, NI_NAMEREQD) == 0) {
        resolved = host;
    }
    rdns_cache_[ip_str] = resolved;
    return resolved;
}

std::vector<NetworkEndpoint> NetworkMonitor::snapshot(uint32_t pid, bool resolve_rdns) {
    std::vector<NetworkEndpoint> endpoints;

    {
        DWORD size = 0;
        if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) == ERROR_INSUFFICIENT_BUFFER && size > 0) {
            std::vector<uint8_t> buf(size);
            if (GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
                auto* table = reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(buf.data());
                for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                    const auto& row = table->table[i];
                    if (row.dwOwningPid != pid) continue;
                    NetworkEndpoint ep;
                    ep.protocol = "TCP4";
                    ep.local_addr = format_ipv4(row.dwLocalAddr);
                    ep.local_port = port_from_dw(row.dwLocalPort);
                    ep.remote_addr = format_ipv4(row.dwRemoteAddr);
                    ep.remote_port = row.dwState == MIB_TCP_STATE_LISTEN ? 0 : port_from_dw(row.dwRemotePort);
                    ep.state = tcp_state_to_string(row.dwState);
                    if (resolve_rdns && row.dwState != MIB_TCP_STATE_LISTEN) {
                        ep.remote_host = lookup_rdns_ipv4(row.dwRemoteAddr, ep.remote_addr);
                    }
                    endpoints.push_back(std::move(ep));
                }
            }
        }
    }

    {
        DWORD size = 0;
        if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0) == ERROR_INSUFFICIENT_BUFFER && size > 0) {
            std::vector<uint8_t> buf(size);
            if (GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
                auto* table = reinterpret_cast<MIB_TCP6TABLE_OWNER_PID*>(buf.data());
                for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                    const auto& row = table->table[i];
                    if (row.dwOwningPid != pid) continue;
                    NetworkEndpoint ep;
                    ep.protocol = "TCP6";
                    ep.local_addr = format_ipv6(row.ucLocalAddr);
                    ep.local_port = port_from_dw(row.dwLocalPort);
                    ep.remote_addr = format_ipv6(row.ucRemoteAddr);
                    ep.remote_port = row.dwState == MIB_TCP_STATE_LISTEN ? 0 : port_from_dw(row.dwRemotePort);
                    ep.state = tcp_state_to_string(row.dwState);
                    if (resolve_rdns && row.dwState != MIB_TCP_STATE_LISTEN) {
                        ep.remote_host = lookup_rdns_ipv6(row.ucRemoteAddr, ep.remote_addr);
                    }
                    endpoints.push_back(std::move(ep));
                }
            }
        }
    }

    {
        DWORD size = 0;
        if (GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) == ERROR_INSUFFICIENT_BUFFER && size > 0) {
            std::vector<uint8_t> buf(size);
            if (GetExtendedUdpTable(buf.data(), &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
                auto* table = reinterpret_cast<MIB_UDPTABLE_OWNER_PID*>(buf.data());
                for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                    const auto& row = table->table[i];
                    if (row.dwOwningPid != pid) continue;
                    NetworkEndpoint ep;
                    ep.protocol = "UDP4";
                    ep.local_addr = format_ipv4(row.dwLocalAddr);
                    ep.local_port = port_from_dw(row.dwLocalPort);
                    ep.remote_addr = "*";
                    ep.remote_port = 0;
                    ep.state = "BOUND";
                    endpoints.push_back(std::move(ep));
                }
            }
        }
    }

    {
        DWORD size = 0;
        if (GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0) == ERROR_INSUFFICIENT_BUFFER && size > 0) {
            std::vector<uint8_t> buf(size);
            if (GetExtendedUdpTable(buf.data(), &size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
                auto* table = reinterpret_cast<MIB_UDP6TABLE_OWNER_PID*>(buf.data());
                for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                    const auto& row = table->table[i];
                    if (row.dwOwningPid != pid) continue;
                    NetworkEndpoint ep;
                    ep.protocol = "UDP6";
                    ep.local_addr = format_ipv6(row.ucLocalAddr);
                    ep.local_port = port_from_dw(row.dwLocalPort);
                    ep.remote_addr = "*";
                    ep.remote_port = 0;
                    ep.state = "BOUND";
                    endpoints.push_back(std::move(ep));
                }
            }
        }
    }

    std::sort(endpoints.begin(), endpoints.end(), [](const NetworkEndpoint& a, const NetworkEndpoint& b) {
        return a.key() < b.key();
    });
    return endpoints;
}

NetworkDelta NetworkMonitor::diff(const std::vector<NetworkEndpoint>& previous, const std::vector<NetworkEndpoint>& current) {
    NetworkDelta delta;
    std::unordered_set<std::string> prev_keys;
    std::unordered_set<std::string> curr_keys;
    for (const auto& ep : previous) prev_keys.insert(ep.key());
    for (const auto& ep : current) curr_keys.insert(ep.key());
    for (const auto& ep : current) {
        if (prev_keys.find(ep.key()) == prev_keys.end()) {
            delta.added.push_back(ep);
        }
    }
    for (const auto& ep : previous) {
        if (curr_keys.find(ep.key()) == curr_keys.end()) {
            delta.removed.push_back(ep);
        }
    }
    return delta;
}

}
