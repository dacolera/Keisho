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

#include <string>
#include <vector>

/// A small DNS client (A records over UDP) for the platform whose own resolver
/// a title cannot use: on the PS5, getaddrinfo() answers nothing. libcurl is
/// built there to resolve through this instead (see osd/http.cpp).
///
/// Tried in order: the server set by the user (`dns_server` in the
/// configuration), the console's own resolver (sceNetResolver, which asks the
/// DNS server of the network settings), then public servers, so that a
/// firmware where one of them is out of a title's reach still resolves.
/// The console's resolver gives a single address, so a public server's
/// answers follow it: a connection that fails on the first moves on to them.
/// Answers are cached for a few minutes. Thread-safe.
namespace sm2::osd::dns {

/// The user's resolver, as a dotted IPv4 address; empty for none.
void set_server(const std::string& address);

/// The IPv4 addresses of `host`, in network byte order; empty when no server
/// answered or the name does not exist. A dotted address resolves to itself.
[[nodiscard]] std::vector<u32> resolve(const std::string& host);

}  // namespace sm2::osd::dns
