// ██╗  ██╗███████╗██╗███████╗██╗  ██╗ ██████╗
// ██║ ██╔╝██╔════╝██║██╔════╝██║  ██║██╔═══██╗
// █████╔╝ █████╗  ██║███████╗███████║██║   ██║
// ██╔═██╗ ██╔══╝  ██║╚════██║██╔══██║██║   ██║
// ██║  ██╗███████╗██║███████║██║  ██║╚██████╔╝
// ╚═╝  ╚═╝╚══════╝╚═╝╚══════╝╚═╝  ╚═╝ ╚═════╝
//            継 承  ( k e i s h ō )
//
// A Sega Model 1, 2 & 3 arcade emulator.
// Copyright (c) 2025+ Daniel Martin (dmanlfc)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This header must not be removed. Keisho is licensed under the GNU General
// Public License, version 3 or later, with additional terms under section 7 of
// that licence. See LICENSE and NOTICE.
//
#include "osd/dns.h"

#include "core/log.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <random>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#if defined(__PROSPERO__)
// The console's resolver, which asks the DNS server of its network settings.
// The SDK ships no header for it; these are libSceNet's exports.
extern "C" {
int sceNetPoolCreate(const char* name, int size, int flags);
int sceNetPoolDestroy(int pool);
int sceNetResolverCreate(const char* name, int pool, int flags);
int sceNetResolverStartNtoa(int resolver, const char* hostname, in_addr* address,
                            int timeout_microseconds, int retries, int flags);
int sceNetResolverDestroy(int resolver);
}
#endif

namespace sm2::osd::dns {
namespace {

constexpr const char* kPublicServers[] = {"1.1.1.1", "8.8.8.8"};
constexpr int         kAttemptsPerServer = 2;
constexpr int         kTimeoutMilliseconds = 1500;
constexpr auto        kCacheLifetime = std::chrono::minutes(5);
constexpr size_t      kMaxAddresses = 8;

struct Cached {
    std::vector<u32>                      addresses;
    std::chrono::steady_clock::time_point expires;
};

std::mutex                    g_mutex;
std::string                   g_user_server;
std::map<std::string, Cached> g_cache;

[[nodiscard]] u16 random_id()
{
    static std::mt19937 engine{std::random_device{}()};
    return static_cast<u16>(engine());
}

/// The query for `host`'s A records; empty if the name is not a valid one.
[[nodiscard]] std::vector<u8> build_query(const std::string& host, u16 id)
{
    std::vector<u8> packet = {static_cast<u8>(id >> 8), static_cast<u8>(id & 0xff),
                              0x01, 0x00,   // recursion desired
                              0x00, 0x01,   // one question
                              0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    size_t start = 0;
    while (start < host.size()) {
        size_t dot = host.find('.', start);
        if (dot == std::string::npos) dot = host.size();
        const size_t length = dot - start;
        if (length == 0 || length > 63) return {};
        packet.push_back(static_cast<u8>(length));
        packet.insert(packet.end(), host.begin() + static_cast<std::ptrdiff_t>(start),
                      host.begin() + static_cast<std::ptrdiff_t>(dot));
        start = dot + 1;
    }
    packet.push_back(0);
    packet.insert(packet.end(), {0x00, 0x01, 0x00, 0x01});  // type A, class IN
    return packet.size() <= 512 ? packet : std::vector<u8>{};
}

/// Steps over the name at `at`; false if it runs off the packet.
[[nodiscard]] bool skip_name(const u8* data, size_t size, size_t* at)
{
    while (*at < size) {
        const u8 length = data[*at];
        if ((length & 0xc0) == 0xc0) {  // a pointer ends the name
            *at += 2;
            return *at <= size;
        }
        *at += 1;
        if (length == 0) return true;
        *at += length;
    }
    return false;
}

/// The A records in the response to query `id`. `answered` is set when the
/// server gave a definite reply, including "no such name".
[[nodiscard]] std::vector<u32> parse_response(const u8* data, size_t size, u16 id, bool* answered)
{
    std::vector<u32> addresses;
    if (size < 12 || data[0] != (id >> 8) || data[1] != (id & 0xff)) return addresses;
    if ((data[2] & 0x80) == 0) return addresses;  // not a response
    const int code = data[3] & 0x0f;
    if (code == 3) {  // NXDOMAIN
        *answered = true;
        return addresses;
    }
    if (code != 0) return addresses;

    const unsigned questions = (data[4] << 8) | data[5];
    const unsigned answers   = (data[6] << 8) | data[7];
    size_t at = 12;
    for (unsigned i = 0; i < questions; ++i) {
        if (!skip_name(data, size, &at)) return addresses;
        at += 4;
    }
    for (unsigned i = 0; i < answers; ++i) {
        if (!skip_name(data, size, &at) || at + 10 > size) return addresses;
        const unsigned type   = (data[at] << 8) | data[at + 1];
        const unsigned klass  = (data[at + 2] << 8) | data[at + 3];
        const unsigned length = (data[at + 8] << 8) | data[at + 9];
        at += 10;
        if (at + length > size) return addresses;
        if (type == 1 && klass == 1 && length == 4 && addresses.size() < kMaxAddresses) {
            u32 address = 0;
            std::memcpy(&address, data + at, 4);
            addresses.push_back(address);
        }
        at += length;
    }
    *answered = true;
    return addresses;
}

/// Asks one server; `answered` as in parse_response.
[[nodiscard]] std::vector<u32> ask(const std::string& server, const std::string& host,
                                   bool* answered)
{
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port   = htons(53);
    if (inet_pton(AF_INET, server.c_str(), &to.sin_addr) != 1) return {};

    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        SM2_DEBUG("dns: socket: %s", std::strerror(errno));
        return {};
    }
    std::vector<u32> addresses;
    // connect() makes the kernel drop datagrams from anyone but the server.
    if (connect(fd, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0) {
        for (int attempt = 0; attempt < kAttemptsPerServer && !*answered; ++attempt) {
            const u16 id = random_id();
            const std::vector<u8> query = build_query(host, id);
            if (query.empty()) break;
            if (send(fd, query.data(), query.size(), 0) != static_cast<ssize_t>(query.size())) break;

            pollfd waiting{fd, POLLIN, 0};
            if (poll(&waiting, 1, kTimeoutMilliseconds) <= 0) continue;
            u8 reply[1500];
            const ssize_t received = recv(fd, reply, sizeof(reply), 0);
            if (received <= 0) continue;
            addresses = parse_response(reply, static_cast<size_t>(received), id, answered);
        }
    }
    close(fd);
    return addresses;
}

/// Asks the system's own resolver, where a title can reach one.
[[nodiscard]] std::vector<u32> ask_system(const std::string& host)
{
    std::vector<u32> addresses;
#if defined(__PROSPERO__)
    const int pool = sceNetPoolCreate("keisho_dns", 16 * 1024, 0);
    if (pool < 0) {
        SM2_DEBUG("dns: sceNetPoolCreate: 0x%08x", static_cast<unsigned>(pool));
        return addresses;
    }
    const int resolver = sceNetResolverCreate("keisho_dns", pool, 0);
    if (resolver >= 0) {
        in_addr address{};
        // 3 s a try, one retry.
        const int rc = sceNetResolverStartNtoa(resolver, host.c_str(), &address, 3000000, 1, 0);
        if (rc >= 0) {
            addresses.push_back(address.s_addr);
        } else {
            SM2_DEBUG("dns: %s: system resolver: 0x%08x", host.c_str(), static_cast<unsigned>(rc));
        }
        sceNetResolverDestroy(resolver);
    } else {
        SM2_DEBUG("dns: sceNetResolverCreate: 0x%08x", static_cast<unsigned>(resolver));
    }
    sceNetPoolDestroy(pool);
#else
    (void)host;
#endif
    return addresses;
}

}  // namespace

void set_server(const std::string& address)
{
    in_addr parsed{};
    const bool valid = !address.empty() && inet_pton(AF_INET, address.c_str(), &parsed) == 1;
    if (!address.empty() && !valid) {
        SM2_WARN("dns: dns_server '%s' is not an IPv4 address; ignored", address.c_str());
    }
    const std::lock_guard<std::mutex> lock(g_mutex);
    g_user_server = valid ? address : std::string();
    g_cache.clear();
}

std::vector<u32> resolve(const std::string& host)
{
    in_addr literal{};
    if (inet_pton(AF_INET, host.c_str(), &literal) == 1) return {literal.s_addr};

    std::string user_server;
    {
        const std::lock_guard<std::mutex> lock(g_mutex);
        const auto found = g_cache.find(host);
        if (found != g_cache.end() && found->second.expires > std::chrono::steady_clock::now()) {
            return found->second.addresses;
        }
        user_server = g_user_server;
    }

    // The user's server when one is set, then the system's resolver, then the
    // public servers: each later step is for when the one before said nothing.
    std::vector<u32> addresses;
    bool             answered = false;
    const auto ask_server = [&](const std::string& server) {
        addresses = ask(server, host, &answered);
        SM2_DEBUG("dns: %s: %s from %s", host.c_str(), answered ? "an answer" : "no answer",
                  server.c_str());
    };
    if (!user_server.empty()) ask_server(user_server);
    if (!answered) {
        addresses = ask_system(host);
        // A filtering server answers a name it blocks with nowhere (0.0.0.0)
        // or with this machine (127.x): no answer, as far as connecting goes.
        std::erase_if(addresses, [](u32 address) {
            const u32 host_order = ntohl(address);
            return host_order == 0 || (host_order >> 24) == 127;
        });
        const bool system_answered = !addresses.empty();
        if (!system_answered) SM2_DEBUG("dns: %s: nothing usable from the system", host.c_str());
        if (system_answered) {
            answered = true;
            SM2_DEBUG("dns: %s: resolved by the system", host.c_str());
            // The system's resolver gives one address, and the network's
            // server may give one that leads nowhere (a filtering server
            // does). A public server's answers go after it, for the
            // connection to move on to when the first address fails.
            bool                   seconded = false;
            const std::vector<u32> more     = ask(kPublicServers[0], host, &seconded);
            for (const u32 address : more) {
                if (addresses.size() < kMaxAddresses
                    && std::find(addresses.begin(), addresses.end(), address) == addresses.end()) {
                    addresses.push_back(address);
                }
            }
        }
    }
    for (const char* server : kPublicServers) {
        if (answered) break;
        ask_server(server);
    }
    if (!addresses.empty()) {
        std::string listed;
        for (const u32 address : addresses) {
            char    text[INET_ADDRSTRLEN] = "";
            in_addr in{};
            in.s_addr = address;
            inet_ntop(AF_INET, &in, text, sizeof(text));
            listed += listed.empty() ? "" : ", ";
            listed += text;
        }
        SM2_INFO("dns: %s is at %s", host.c_str(), listed.c_str());
        const std::lock_guard<std::mutex> lock(g_mutex);
        g_cache[host] = {addresses, std::chrono::steady_clock::now() + kCacheLifetime};
    }
    return addresses;
}

}  // namespace sm2::osd::dns
