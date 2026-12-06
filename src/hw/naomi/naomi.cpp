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
// See naomi.h.
#include "hw/naomi/naomi.h"

#include "core/log.h"

#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>

namespace sm2::hw::naomi {

namespace {
Naomi::Host g_host;

// RetroPad button numbers (libretro.h), as the core's arcade mapping reads
// them: B, A, Y, X, R, L are buttons 1 to 6.
// The switch bits of hw::Inputs, as osd::Input fills them (osd/input.h).
struct Input {
    static constexpr u8 kCoin1 = 0x01, kCoin2 = 0x02, kTest = 0x04, kService = 0x08,
                        kStart1 = 0x10, kStart2 = 0x20;
    static constexpr u8 kButton1 = 0x01, kButton2 = 0x02, kButton3 = 0x04, kButton4 = 0x08,
                        kDown = 0x10, kUp = 0x20, kRight = 0x40, kLeft = 0x80;
};

constexpr u32 kPadL = 10, kPadR = 11;
constexpr u32 kPadB = 0, kPadY = 1, kPadSelect = 2, kPadStart = 3, kPadUp = 4, kPadDown = 5,
              kPadLeft = 6, kPadRight = 7, kPadA = 8, kPadX = 9, kPadL3 = 14, kPadR3 = 15;

// Core options forced from <system dir>/options.txt, one key=value a line: a
// way to try a setting on a machine without a terminal or a rebuild.
std::map<std::string, std::string> g_forced;

void load_forced_options()
{
    g_forced.clear();
    std::ifstream file(std::filesystem::path(g_host.system_dir) / "options.txt");
    std::string   line;
    while (std::getline(file, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.pop_back();
        }
        const std::size_t equals = line.find('=');
        if (line.empty() || line[0] == '#' || equals == std::string::npos) {
            continue;
        }
        g_forced[line.substr(0, equals)] = line.substr(equals + 1);
        SM2_INFO("naomi: options.txt forces %s", line.c_str());
    }
}

void set_option(FlycastCore& core, const std::string& key, const std::string& value)
{
    const auto forced = g_forced.find(key);
    core.set_option(key.c_str(), forced != g_forced.end() ? forced->second.c_str() : value.c_str());
}
}  // namespace

void Naomi::set_host(Host host)
{
    g_host = std::move(host);
}

const Naomi::Host& Naomi::host()
{
    return g_host;
}

Naomi::~Naomi()
{
    m_core.close();
}

bool Naomi::init(const rom::GameSpec& game, rom::RomSet /*roms*/)
{
    m_game = game;
    if (g_host.library.empty() || game.archive_path.empty()) {
        SM2_ERROR("naomi: no Flycast core or no ROM archive for '%s'", game.name.c_str());
        return false;
    }
    std::error_code ignored;
    std::filesystem::create_directories(g_host.save_dir, ignored);

    load_forced_options();
    for (const auto& [key, value] : g_forced) {
        m_core.set_option(key.c_str(), value.c_str());
    }
    // The settings Keisho owns. Everything else keeps the core's default.
    set_option(m_core, "reicast_threaded_rendering", "disabled");
    set_option(m_core, "reicast_auto_skip_frame", "disabled");
    // One run_frame() is one field of the 60 Hz display. Without this the
    // core runs until the game hands over a picture, which is two fields or
    // more in a game drawing at 30 Hz, and the game plays too fast.
    set_option(m_core, "reicast_vblank_pacing", "enabled");
    // The frame is drawn on a second thread while the game computes the next
    // one; run_frame() still returns with it finished.
    set_option(m_core, "reicast_keisho_async_render", "enabled");
    set_option(m_core, "reicast_per_content_vmus", "disabled");

    if (!m_core.open(g_host.library)) {
        return false;
    }
    if (!m_core.load_game({game.archive_path, g_host.system_dir, g_host.save_dir})) {
        SM2_ERROR("naomi: the core could not start '%s' (%s); the BIOS sets are read from %s/dc",
                  game.name.c_str(), game.archive_path.c_str(), g_host.system_dir.c_str());
        return false;
    }
    SM2_INFO("naomi: '%s' loaded, %.3f Hz, %.0f Hz audio", game.name.c_str(),
             m_core.refresh_rate(), m_core.sample_rate());
    return true;
}

bool Naomi::attach_video(const FlycastCore::VulkanDevice& device)
{
    m_video_attached = m_core.attach(device);
    return m_video_attached;
}

void Naomi::release_video()
{
    m_core.close();
    m_video_attached = false;
}

void Naomi::set_render_scale(u32 scale)
{
    scale = scale < 1 ? 1 : scale;
    set_option(m_core, "reicast_internal_resolution",
                      std::to_string(640 * scale) + "x" + std::to_string(480 * scale));
}

void Naomi::set_widescreen(u32 mode)
{
    if (mode == m_wide_mode) {
        return;
    }
    m_wide_mode = mode;
    set_option(m_core, "reicast_widescreen_hack", mode != 0 ? "enabled" : "disabled");
    set_option(m_core, "reicast_keisho_wide_aspect", mode == 2 ? "16:10" : "16:9");
}

void Naomi::run_frame()
{
    if (!m_video_attached) {
        return;
    }
    apply_inputs();
    const auto started = std::chrono::steady_clock::now();
    m_core.run_frame();
    // A few early reports of what the core hands over, for a port where the
    // picture cannot be watched from a terminal.
    {
        static u64    fresh = 0;
        static double spent_ms = 0.0;
        const FlycastCore::Frame& frame = m_core.frame();
        const u64 count = m_frames + 1;
        if (count == 1) {
            fresh    = 0;
            spent_ms = 0.0;
        }
        fresh += frame.fresh ? 1 : 0;
        spent_ms += std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - started).count();
        if (count == 60 || count == 600 || count == 3600) {
            SM2_INFO("naomi: %llu frames run, %llu with a new picture, %ux%u, image %s, "
                     "format %d, layout %d, %.2f ms per frame",
                     static_cast<unsigned long long>(count),
                     static_cast<unsigned long long>(fresh), frame.width, frame.height,
                     frame.view != VK_NULL_HANDLE ? "yes" : "no", static_cast<int>(frame.format),
                     static_cast<int>(frame.layout), spent_ms / static_cast<double>(count));
        }
    }
    // main.cpp takes the frame's audio after run_frame() and clears it.
    std::vector<std::int16_t>& produced = m_core.audio();
    m_audio.insert(m_audio.end(), produced.begin(), produced.end());
    produced.clear();
    ++m_frames;
}

void Naomi::apply_inputs()
{
    // Keisho's inputs are in Model 2 polarity: a clear bit is a pressed switch.
    const auto held = [](u8 port, u8 bit) { return (port & bit) == 0; };
    const auto pad_for = [&](u8 port, bool start, bool coin) {
        u32 buttons = 0;
        buttons |= held(port, Input::kUp) ? 1u << kPadUp : 0;
        buttons |= held(port, Input::kDown) ? 1u << kPadDown : 0;
        buttons |= held(port, Input::kLeft) ? 1u << kPadLeft : 0;
        buttons |= held(port, Input::kRight) ? 1u << kPadRight : 0;
        buttons |= held(port, Input::kButton1) ? 1u << kPadB : 0;
        buttons |= held(port, Input::kButton2) ? 1u << kPadA : 0;
        buttons |= held(port, Input::kButton3) ? 1u << kPadY : 0;
        buttons |= held(port, Input::kButton4) ? 1u << kPadX : 0;
        buttons |= start ? 1u << kPadStart : 0;
        buttons |= coin ? 1u << kPadSelect : 0;
        return buttons;
    };

    FlycastCore::Pad& p1 = m_core.pad(0);
    FlycastCore::Pad& p2 = m_core.pad(1);
    p1.buttons = pad_for(m_inputs.in1, held(m_inputs.in0, Input::kStart1),
                         held(m_inputs.in0, Input::kCoin1));
    p2.buttons = pad_for(m_inputs.in2, held(m_inputs.in0, Input::kStart2),
                         held(m_inputs.in0, Input::kCoin2));
    // Buttons 5 and 6 of a six-button panel.
    p1.buttons |= held(m_inputs.extra_buttons[0], 0x01) ? 1u << kPadR : 0;
    p1.buttons |= held(m_inputs.extra_buttons[0], 0x02) ? 1u << kPadL : 0;
    p2.buttons |= held(m_inputs.extra_buttons[1], 0x01) ? 1u << kPadR : 0;
    p2.buttons |= held(m_inputs.extra_buttons[1], 0x02) ? 1u << kPadL : 0;
    p1.buttons |= held(m_inputs.in0, Input::kTest) ? 1u << kPadL3 : 0;
    p1.buttons |= held(m_inputs.in0, Input::kService) ? 1u << kPadR3 : 0;

    // KEISHO_NAOMI_TRACE=1 logs what reaches the core whenever it changes.
    static const bool trace = std::getenv("KEISHO_NAOMI_TRACE") != nullptr;
    if (trace && (p1.buttons != m_traced[0] || p2.buttons != m_traced[1])) {
        SM2_INFO("naomi: pads p1=%04x p2=%04x at frame %llu", p1.buttons, p2.buttons,
                 static_cast<unsigned long long>(m_frames));
        m_traced = {p1.buttons, p2.buttons};
    }

    // Driving cabinets: the wheel is the left stick, the pedals the triggers.
    p1.sticks = {};
    p1.l2 = p1.r2 = 0;
    for (usize channel = 0; channel < m_game.analog.size() && channel < m_inputs.analog.size();
         ++channel) {
        const s32 value = m_inputs.analog[channel];
        switch (m_game.analog[channel].control) {
            case rom::AnalogControl::Steer:
                p1.sticks[0][0] = static_cast<s16>(std::clamp((value - 0x80) * 258, -32767, 32767));
                break;
            case rom::AnalogControl::Accel:
                p1.r2 = static_cast<s16>(value * 128);
                break;
            case rom::AnalogControl::Brake:
                p1.l2 = static_cast<s16>(value * 128);
                break;
            default:
                break;
        }
    }
}

bool Naomi::save_state_data(std::vector<u8>& out) const
{
    return m_core.save_state(out);
}

bool Naomi::load_state_data(std::span<const u8> data)
{
    return m_core.load_state(data.data(), data.size());
}

CpuStatus Naomi::main_cpu_status() const
{
    CpuStatus status;
    status.state_string = "SH-4 (Flycast core)";
    status.instructions = cycles();
    return status;
}

}  // namespace sm2::hw::naomi
