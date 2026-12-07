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
#pragma once

#include "core/types.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

/// HTTP(S) for everything in Keisho that talks to the network: the artwork
/// scraper, the updater and the library sync. A thin layer over libcurl, and
/// inert (available() is false, every call fails) in a build without it.
///
/// Every call blocks, so none belongs on the main thread. Calls are safe from
/// several threads at once; each one opens and closes its own connection.
namespace sm2::osd::http {

struct Options {
    std::vector<std::string> headers;       ///< "Name: value", sent as is.
    long connect_timeout_seconds = 8;
    long timeout_seconds         = 15;      ///< Whole transfer; 0 = no limit.
    /// When given, a get or a post gives up soon after this becomes true, so
    /// whoever waits for the calling thread (closing the program, say) is not
    /// kept until a slow server times out. A download has its Progress for that.
    const std::atomic<bool>* cancel = nullptr;
};

struct Result {
    bool        ok     = false;  ///< Transfer completed with a 2xx status.
    long        status = 0;      ///< HTTP status, 0 when none was received.
    std::string error;           ///< libcurl's reason when the transfer failed.
};

/// Called with the bytes on disk so far and the full size (0 if the server did
/// not say); return false to cancel the download.
using Progress = std::function<bool(u64 done, u64 total)>;

/// The DNS server to ask first, as a dotted IPv4 address (`dns_server` in the
/// configuration). Only the PS5 title resolves names itself; elsewhere the
/// system does and this is ignored.
void set_dns_server(const std::string& address);

/// Whether this build can reach the network at all.
[[nodiscard]] bool available();

/// GET `url` into `body`.
Result get(const std::string& url, std::string* body, const Options& options = {});

/// POST `payload` (sent as application/x-www-form-urlencoded unless a header
/// in `options` says otherwise) and collect the response in `body`.
Result post(const std::string& url, const std::string& payload, std::string* body,
            const Options& options = {});

/// GET `url` into the file at `path`. Bytes go to `path` + ".part", which is
/// renamed over `path` only when the transfer completes; a ".part" left by an
/// earlier attempt is resumed with a range request. No overall time limit
/// applies unless `options.timeout_seconds` was changed from its default; a
/// stalled transfer still times out.
Result download(const std::string& url, const std::string& path, const Options& options = {},
                const Progress& progress = {});

}  // namespace sm2::osd::http
