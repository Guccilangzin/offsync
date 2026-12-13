#pragma once

#include "profile.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace offsync {

struct NetworkDelta {
    std::vector<NetworkEndpoint> added;
    std::vector<NetworkEndpoint> removed;
};

class NetworkMonitor {
public:
    NetworkMonitor();
    ~NetworkMonitor();

    NetworkMonitor(const NetworkMonitor&) = delete;
    NetworkMonitor& operator=(const NetworkMonitor&) = delete;

    std::vector<NetworkEndpoint> snapshot(uint32_t pid, bool resolve_rdns = false);
    static NetworkDelta diff(const std::vector<NetworkEndpoint>& previous, const std::vector<NetworkEndpoint>& current);

private:
    bool wsa_ready_;
    std::unordered_map<std::string, std::string> rdns_cache_;

    std::string lookup_rdns_ipv4(uint32_t ipv4_net_order, const std::string& ip_str);
    std::string lookup_rdns_ipv6(const uint8_t ipv6_bytes[16], const std::string& ip_str);
};

}
