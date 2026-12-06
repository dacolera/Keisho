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
//
// A jailbroken PS5, running as a homebrew launched by the websrv homebrew
// loader (a foreground "bigapp", so it owns the screen and the gamepad).
//
// The loader starts the program with its working directory at "/" and no
// HOME, so before anything else this points the config and data directories
// at /data/keisho (writable) and moves into the folder holding games.xml.

#pragma once

#include <string>

namespace sm2::osd {

/// Where configuration, saves and ROMs live on the console.
inline constexpr const char* kPs5DataDir = "/data/keisho";
inline constexpr const char* kPs5RomDir  = "/data/keisho/roms";

/// Call first thing in main(). `argv0` may be null or relative.
void ps5_prepare_environment(const char* argv0);

/// The folder the title is installed in, as a path it can write: where
/// ShadowMountPlus keeps a folder install (/app0 is that folder mounted, and
/// not writable). Empty when it is not found; `update_install_dir` in the
/// configuration then says where it is.
[[nodiscard]] std::string ps5_title_dir();

/// The folder games.xml was found in, or empty.
[[nodiscard]] const std::string& ps5_install_dir();

/// The ROM folder to use when none is configured: /data/keisho/roms on a
/// folder install, else the roms packed in the title (/app0/roms), or empty
/// when neither applies.
[[nodiscard]] const std::string& ps5_default_rom_dir();

/// True when ROMs are packed in the package at /app0/roms: a fixed location
/// the app must use as is, with no folder browsing or "Find my ROMs".
[[nodiscard]] bool ps5_roms_baked();

/// What ps5_prepare_environment() saw and did, one line per step, for the log
/// (which is not open yet when it runs).
[[nodiscard]] const std::string& ps5_environment_report();

}  // namespace sm2::osd
