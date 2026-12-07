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
#include "osd/http.h"

#include "core/brand.h"
#include "core/log.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string_view>
#include <system_error>

#if defined(SM2_HAVE_CURL)
#include <curl/curl.h>
#include <miniz.h>
#endif

#if defined(SM2_HTTP_CA_BUNDLE)
#include "osd/dns.h"

#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

// The CA bundle, embedded: the console offers a title no certificate store.
__asm__(".pushsection .rodata\n"
        ".globl sm2_http_ca\n"
        "sm2_http_ca:\n"
        ".incbin \"" SM2_HTTP_CA_BUNDLE "\"\n"
        "sm2_http_ca_end:\n"
        ".byte 0\n"
        ".balign 4\n"
        ".globl sm2_http_ca_size\n"
        "sm2_http_ca_size:\n"
        ".int sm2_http_ca_end - sm2_http_ca\n"
        ".popsection\n");
extern "C" {
extern const char     sm2_http_ca[];
extern const unsigned sm2_http_ca_size;

/// mbedTLS's entropy source on the PS5 (MBEDTLS_ENTROPY_HARDWARE_ALT).
int mbedtls_hardware_poll(void*, unsigned char* output, size_t len, size_t* olen)
{
    arc4random_buf(output, len);
    *olen = len;
    return 0;
}

// In a sandboxed title the console's libc refuses fcntl() on a socket with
// EINVAL, so every connection libcurl opens would fail at its first step
// (found on hardware by BlackBearReloaded's ps5-native-app-boilerplate, as
// used in louro2023/HLDRIVE). libcurl is compiled to call this in fcntl's
// place: a refused call is taken to be on a socket and answered with the
// console's own non-blocking socket option.
constexpr int kPs5SoNbio = 0x1200;

int sm2_ps5_fcntl(int descriptor, int command, ...)
{
    va_list arguments;
    va_start(arguments, command);
    // Every command libcurl uses takes an int or a pointer.
    const intptr_t argument = va_arg(arguments, intptr_t);
    va_end(arguments);

    const int result = fcntl(descriptor, command, argument);
    if (result >= 0 || errno != EINVAL) return result;
    switch (command) {
    case F_GETFD:
    case F_SETFD:
        return 0;  // a title never execs another program
    case F_SETFL: {
        const int on = (argument & O_NONBLOCK) != 0;
        return setsockopt(descriptor, SOL_SOCKET, kPs5SoNbio, &on, sizeof(on));
    }
    case F_GETFL: {
        int       on     = 0;
        socklen_t length = sizeof(on);
        if (getsockopt(descriptor, SOL_SOCKET, kPs5SoNbio, &on, &length) < 0) return -1;
        return O_RDWR | (on ? O_NONBLOCK : 0);
    }
    default:
        errno = EINVAL;
        return -1;
    }
}

// A title's getaddrinfo() resolves nothing, so libcurl is compiled to call
// these in its place (ps5/net/PS5Net.cmake); they resolve through osd/dns.
// One allocation holds each entry and its address.
struct Sm2AddressEntry {
    addrinfo    info;
    sockaddr_in address;
};

int sm2_ps5_getaddrinfo(const char* node, const char* service, const addrinfo* hints,
                        addrinfo** result)
{
    if (result == nullptr) return EAI_FAIL;
    *result = nullptr;
    if (node == nullptr) return EAI_NONAME;
    if (hints != nullptr && hints->ai_family != AF_UNSPEC && hints->ai_family != AF_INET) {
        return EAI_FAMILY;
    }
    const std::vector<sm2::u32> addresses = sm2::osd::dns::resolve(node);
    if (addresses.empty()) return EAI_NONAME;

    const unsigned long port = service != nullptr ? std::strtoul(service, nullptr, 10) : 0;
    addrinfo** link = result;
    for (const sm2::u32 address : addresses) {
        auto* entry = static_cast<Sm2AddressEntry*>(std::calloc(1, sizeof(Sm2AddressEntry)));
        if (entry == nullptr) break;
        entry->address.sin_family      = AF_INET;
        entry->address.sin_port        = htons(static_cast<uint16_t>(port));
        entry->address.sin_addr.s_addr = address;
#if defined(__FreeBSD__) || defined(__PROSPERO__)
        entry->address.sin_len = sizeof(sockaddr_in);
#endif
        entry->info.ai_family   = AF_INET;
        entry->info.ai_socktype = hints != nullptr ? hints->ai_socktype : SOCK_STREAM;
        entry->info.ai_protocol = hints != nullptr ? hints->ai_protocol : 0;
        entry->info.ai_addrlen  = sizeof(sockaddr_in);
        entry->info.ai_addr     = reinterpret_cast<sockaddr*>(&entry->address);
        *link = &entry->info;
        link  = &entry->info.ai_next;
    }
    return *result != nullptr ? 0 : EAI_MEMORY;
}

void sm2_ps5_freeaddrinfo(addrinfo* info)
{
    while (info != nullptr) {
        addrinfo* next = info->ai_next;
        std::free(info);  // the entry starts with its addrinfo
        info = next;
    }
}
}
#endif

namespace sm2::osd::http {

void set_dns_server(const std::string& address)
{
#if defined(SM2_HTTP_CA_BUNDLE)
    dns::set_server(address);
#else
    (void)address;
#endif
}

#if defined(SM2_HAVE_CURL)
namespace {

constexpr const char* kUserAgent = SM2_BRAND "/1.0 (Sega arcade emulator)";
// A download has no overall limit, but one that moves under 1 KB/s for this
// long is given up on (and resumed by the next attempt).
constexpr long kStallSeconds = 30;

[[nodiscard]] bool global_init()
{
    static std::once_flag once;
    static bool           ok = false;
    std::call_once(once, [] {
        ok = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
        if (!ok) {
            SM2_WARN("http: curl_global_init failed; the network is unavailable");
            return;
        }
        const curl_version_info_data* info = curl_version_info(CURLVERSION_NOW);
        SM2_INFO("http: libcurl %s, %s", info->version,
                 info->ssl_version != nullptr ? info->ssl_version : "no TLS");
    });
    return ok;
}

#if defined(__PROSPERO__)
/// Every socket libcurl opens on the console. The stack's default receive
/// window is small enough to cap a transfer over a long route, so a larger one
/// is asked for (the kernel may clamp it); and the socket is made non-blocking
/// the console's way, in case fcntl could not.
int prepare_socket(void*, curl_socket_t socket, curlsocktype)
{
    const int receive_buffer = 2 * 1024 * 1024;
    (void)setsockopt(socket, SOL_SOCKET, SO_RCVBUF, &receive_buffer, sizeof(receive_buffer));
    const int on = 1;
    (void)setsockopt(socket, SOL_SOCKET, kPs5SoNbio, &on, sizeof(on));
    return CURL_SOCKOPT_OK;
}
#endif

size_t append_to_string(char* ptr, size_t size, size_t nmemb, void* userdata)
{
    static_cast<std::string*>(userdata)->append(ptr, size * nmemb);
    return size * nmemb;
}

/// How the server says it encoded the body.
enum class Encoding { Identity, Gzip, Deflate };

/// Notes a Content-Encoding header. The last response's counts: a redirect's
/// headers come first and each response starts with its status line.
size_t note_header(char* data, size_t size, size_t count, void* userdata)
{
    auto*                  encoding = static_cast<Encoding*>(userdata);
    const std::string_view line(data, size * count);
    if (line.substr(0, 5) == "HTTP/") *encoding = Encoding::Identity;
    static constexpr std::string_view kName = "content-encoding:";
    if (line.size() > kName.size()) {
        bool named = true;
        for (size_t i = 0; i < kName.size(); ++i) {
            const char c = line[i] >= 'A' && line[i] <= 'Z' ? static_cast<char>(line[i] + 32) : line[i];
            if (c != kName[i]) named = false;
        }
        if (named) {
            const std::string_view value = line.substr(kName.size());
            if (value.find("gzip") != std::string_view::npos) *encoding = Encoding::Gzip;
            else if (value.find("deflate") != std::string_view::npos) *encoding = Encoding::Deflate;
        }
    }
    return size * count;
}

/// Undoes a gzip or deflate Content-Encoding in place. Some servers compress
/// whether asked to or not (ArcadeDB does), and libcurl only decodes what it
/// asked for, which a build without zlib never does.
[[nodiscard]] bool decode_body(std::string* body, Encoding encoding)
{
    if (encoding == Encoding::Identity || body->empty()) return true;
    const auto* data = reinterpret_cast<const unsigned char*>(body->data());
    size_t      size = body->size();
    int         flags = TINFL_FLAG_PARSE_ZLIB_HEADER;
    if (encoding == Encoding::Gzip) {
        // RFC 1952: a 10-byte header, optional fields, raw deflate, 8-byte trailer.
        if (size < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 8) return false;
        const unsigned field_flags = data[3];
        size_t         at = 10;
        if ((field_flags & 0x04) != 0) {  // extra field
            if (at + 2 > size) return false;
            at += 2 + (data[at] | (static_cast<size_t>(data[at + 1]) << 8));
        }
        for (const unsigned bit : {0x08u, 0x10u}) {  // file name, comment
            if ((field_flags & bit) == 0) continue;
            while (at < size && data[at] != 0) ++at;
            ++at;
        }
        if ((field_flags & 0x02) != 0) at += 2;  // header checksum
        if (at + 8 > size) return false;
        data += at;
        size -= at + 8;
        flags = 0;
    } else if (size >= 2 && ((data[0] & 0x0f) != 8 || ((data[0] << 8) | data[1]) % 31 != 0)) {
        flags = 0;  // "deflate" sent without its zlib wrapper, as some servers do
    }
    size_t out_size = 0;
    void*  out = tinfl_decompress_mem_to_heap(data, size, &out_size, flags);
    if (out == nullptr) return false;
    body->assign(static_cast<const char*>(out), out_size);
    mz_free(out);
    return true;
}

/// libcurl's progress callback for Options::cancel: a non-zero return aborts
/// the transfer. It is called about once a second, connecting included.
int stop_if_cancelled(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<const std::atomic<bool>*>(user)->load() ? 1 : 0;
}

struct Transfer {
    CURL*       curl    = nullptr;
    curl_slist* headers = nullptr;
    Encoding    encoding = Encoding::Identity;
    char        error[CURL_ERROR_SIZE] = {};

    Transfer(const std::string& url, const Options& options)
    {
        if (!global_init()) return;
        curl = curl_easy_init();
        if (curl == nullptr) return;
        for (const std::string& header : options.headers) {
            headers = curl_slist_append(headers, header.c_str());
        }
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, kUserAgent);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, options.connect_timeout_seconds);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, options.timeout_seconds);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);  // thread-safe timeouts
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, note_header);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &encoding);
        if (headers != nullptr) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        if (options.cancel != nullptr) {
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, stop_if_cancelled);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(options.cancel));
        }
#if defined(SM2_HTTP_CA_BUNDLE)
        curl_blob blob;
        blob.data  = const_cast<char*>(sm2_http_ca);
        blob.len   = sm2_http_ca_size;
        blob.flags = CURL_BLOB_NOCOPY;
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
#endif
#if defined(__PROSPERO__)
        curl_easy_setopt(curl, CURLOPT_SOCKOPTFUNCTION, prepare_socket);
#endif
    }
    ~Transfer()
    {
        if (headers != nullptr) curl_slist_free_all(headers);
        if (curl != nullptr) curl_easy_cleanup(curl);
    }
    Transfer(const Transfer&)            = delete;
    Transfer& operator=(const Transfer&) = delete;

    /// Runs the transfer; `body`, when given, is what it collected, and is
    /// decoded here if the server encoded it.
    Result perform(const std::string& url, std::string* body = nullptr)
    {
        Result result;
        CURLcode rc = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.status);
        if (rc == CURLE_OK && body != nullptr && !decode_body(body, encoding)) {
            rc = CURLE_BAD_CONTENT_ENCODING;
        }
        if (rc != CURLE_OK) {
            result.error = error[0] != '\0' ? error : curl_easy_strerror(rc);
            while (!result.error.empty() && (result.error.back() == '\n' || result.error.back() == ' ')) {
                result.error.pop_back();
            }
        } else if (result.status < 200 || result.status >= 300) {
            result.error = "HTTP " + std::to_string(result.status);
        } else {
            result.ok = true;
        }
        // The first outcome of each kind goes to the log at a level a release
        // build keeps: it says whether this machine reaches the network at all.
        static std::atomic<bool> reported_ok{false};
        static std::atomic<bool> reported_failure{false};
        if (result.ok) {
            if (!reported_ok.exchange(true)) SM2_INFO("http: first transfer completed");
        } else if (!reported_failure.exchange(true)) {
            SM2_WARN("http: %s failed: %s", url.c_str(), result.error.c_str());
        } else {
            SM2_DEBUG("http: %s failed: %s", url.c_str(), result.error.c_str());
        }
        return result;
    }
};

Result unavailable()
{
    Result result;
    result.error = "the network is unavailable";
    return result;
}

struct Download {
    std::FILE*      file    = nullptr;
    u64             resumed = 0;  ///< Bytes already in the .part file.
    const Progress* progress = nullptr;
};

size_t write_to_file(char* ptr, size_t size, size_t nmemb, void* userdata)
{
    return std::fwrite(ptr, size, nmemb, static_cast<Download*>(userdata)->file) * size;
}

int report_progress(void* userdata, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
    const auto* download = static_cast<const Download*>(userdata);
    if (download->progress == nullptr || !*download->progress) return 0;
    const u64 done = download->resumed + static_cast<u64>(now);
    const u64 full = total > 0 ? download->resumed + static_cast<u64>(total) : 0;
    return (*download->progress)(done, full) ? 0 : 1;
}

}  // namespace

bool available()
{
    return global_init();
}

Result get(const std::string& url, std::string* body, const Options& options)
{
    Transfer transfer(url, options);
    if (transfer.curl == nullptr) return unavailable();
    body->clear();
    curl_easy_setopt(transfer.curl, CURLOPT_WRITEFUNCTION, append_to_string);
    curl_easy_setopt(transfer.curl, CURLOPT_WRITEDATA, body);
    return transfer.perform(url, body);
}

Result post(const std::string& url, const std::string& payload, std::string* body,
            const Options& options)
{
    Transfer transfer(url, options);
    if (transfer.curl == nullptr) return unavailable();
    body->clear();
    curl_easy_setopt(transfer.curl, CURLOPT_POSTFIELDS, payload.c_str());
    curl_easy_setopt(transfer.curl, CURLOPT_POSTFIELDSIZE_LARGE,
                     static_cast<curl_off_t>(payload.size()));
    curl_easy_setopt(transfer.curl, CURLOPT_WRITEFUNCTION, append_to_string);
    curl_easy_setopt(transfer.curl, CURLOPT_WRITEDATA, body);
    return transfer.perform(url, body);
}

Result download(const std::string& url, const std::string& path, const Options& options,
                const Progress& progress)
{
    // A download runs for as long as it keeps moving, unless the caller asked
    // for a limit of its own.
    Options effective = options;
    if (effective.timeout_seconds == Options{}.timeout_seconds) effective.timeout_seconds = 0;

    Transfer transfer(url, effective);
    if (transfer.curl == nullptr) return unavailable();

    const std::string part = path + ".part";
    std::error_code   ec;
    Download          state;
    state.progress = &progress;
    const auto existing = std::filesystem::file_size(part, ec);
    if (!ec) state.resumed = existing;

    state.file = std::fopen(part.c_str(), state.resumed > 0 ? "ab" : "wb");
    if (state.file == nullptr) {
        Result result;
        result.error = "cannot write " + part + ": " + std::strerror(errno);
        return result;
    }

    curl_easy_setopt(transfer.curl, CURLOPT_WRITEFUNCTION, write_to_file);
    curl_easy_setopt(transfer.curl, CURLOPT_WRITEDATA, &state);
    curl_easy_setopt(transfer.curl, CURLOPT_FAILONERROR, 1L);  // no error page in the file
    curl_easy_setopt(transfer.curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(transfer.curl, CURLOPT_LOW_SPEED_TIME, kStallSeconds);
    curl_easy_setopt(transfer.curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(transfer.curl, CURLOPT_XFERINFOFUNCTION, report_progress);
    curl_easy_setopt(transfer.curl, CURLOPT_XFERINFODATA, &state);
    if (state.resumed > 0) {
        curl_easy_setopt(transfer.curl, CURLOPT_RESUME_FROM_LARGE,
                         static_cast<curl_off_t>(state.resumed));
    }

    Result result = transfer.perform(url);
    const bool flushed = std::fclose(state.file) == 0;

    // 416: the range starts past the end, so the .part is not a prefix of this
    // file (or is already all of it). Start over on the next attempt.
    if (result.status == 416) std::filesystem::remove(part, ec);
    // A server that ignored the range sent the whole file after our prefix.
    if (result.ok && state.resumed > 0 && result.status != 206) {
        std::filesystem::remove(part, ec);
        result.ok    = false;
        result.error = "the server did not resume the download";
    }
    if (!result.ok) return result;

    if (!flushed) {
        result.ok    = false;
        result.error = "cannot write " + part;
        return result;
    }
    std::filesystem::rename(part, path, ec);
    if (ec) {
        result.ok    = false;
        result.error = "cannot rename " + part + ": " + ec.message();
    }
    return result;
}

#else  // no libcurl

bool available()
{
    return false;
}

namespace {
Result unavailable()
{
    Result result;
    result.error = "built without libcurl";
    return result;
}
}  // namespace

Result get(const std::string&, std::string*, const Options&)
{
    return unavailable();
}

Result post(const std::string&, const std::string&, std::string*, const Options&)
{
    return unavailable();
}

Result download(const std::string&, const std::string&, const Options&, const Progress&)
{
    return unavailable();
}

#endif  // SM2_HAVE_CURL

}  // namespace sm2::osd::http
