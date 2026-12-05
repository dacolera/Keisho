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

// The name this build shows: on the splash, the window title, the menus. Set
// with -DSM2_BRAND_NAME=... at configure time; PSModelX when left alone.

#include <string>
#include <string_view>

#ifndef SM2_BRAND
#define SM2_BRAND "PSModelX"
#endif

namespace sm2 {

/// `text` with every "PSModelX" replaced by this build's name. For translated
/// strings, whose catalogue entries are keyed on the default name.
[[nodiscard]] inline std::string branded(std::string text)
{
    constexpr std::string_view from = "PSModelX";
    constexpr std::string_view to   = SM2_BRAND;
    if (from == to) {
        return text;
    }
    for (std::string::size_type at = text.find(from); at != std::string::npos;
         at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
    return text;
}

}  // namespace sm2
