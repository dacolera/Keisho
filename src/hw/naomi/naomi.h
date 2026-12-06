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
// Sega NAOMI and NAOMI 2 as a Keisho machine. The emulation is the Flycast
// core (3rdparty/flycast), driven through FlycastCore; this class gives it the
// board-agnostic interface main.cpp runs every machine through.
#pragma once

#include "hw/comm_board.h"
#include "hw/machine.h"
#include "hw/naomi/flycast_core.h"
#include "hw/sound_board.h"

#include <string>
#include <vector>

namespace sm2::hw::naomi {

class Naomi final : public Machine, public SoundBoard {
public:
    /// Where the core, the BIOS sets and the saves live. Set once at startup,
    /// before any NAOMI machine is created.
    struct Host {
        std::string library;     ///< flycast_libretro.so
        std::string system_dir;  ///< BIOS sets are read from <system_dir>/dc
        std::string save_dir;
    };
    static void set_host(Host host);
    [[nodiscard]] static const Host& host();

    Naomi() = default;
    ~Naomi() override;

    [[nodiscard]] MachineFamily family() const override { return MachineFamily::Naomi; }
    [[nodiscard]] Naomi*        as_naomi() override { return this; }
    [[nodiscard]] const Naomi*  as_naomi() const override { return this; }

    /// Loads the core and the game. Nothing runs until attach_video().
    [[nodiscard]] bool init(const rom::GameSpec& game, rom::RomSet roms) override;

    /// Hand the core the device it draws on (the Vulkan backend's own).
    [[nodiscard]] bool attach_video(const FlycastCore::VulkanDevice& device);

    [[nodiscard]] bool video_attached() const { return m_video_attached; }

    /// Stop the core and free everything it holds on the video device. Must
    /// run before that device is destroyed; the machine is inert afterwards.
    void release_video();

    /// Internal resolution as a multiple of 640x480.
    void set_render_scale(u32 scale);

    /// Draw the 3D beyond the 4:3 screen: 0 off, 1 for 16:9, 2 for 16:10. The
    /// picture follows a frame or two later (wide_picture()). A game whose
    /// monitor stands on its side stays as it is.
    void set_widescreen(u32 mode);

    /// Quarter turns counter-clockwise the picture is shown with.
    [[nodiscard]] u32  rotation() const { return static_cast<u32>(m_core.rotation()); }
    /// Whether the last picture is wider than the game's own 4:3.
    [[nodiscard]] bool wide_picture() const
    {
        const FlycastCore::Frame& picture = m_core.frame();
        return picture.height != 0 && picture.width * 2 > picture.height * 3;
    }

    // The loader resets every machine once before the first frame; the core
    // has only just booted then, and has no video device yet.
    void reset() override
    {
        if (m_frames != 0) m_core.reset();
    }
    void run_frame() override;

    [[nodiscard]] Inputs&          inputs() override { return m_inputs; }
    [[nodiscard]] const Inputs&    inputs() const override { return m_inputs; }
    [[nodiscard]] CommBoard&       comm() override { return m_comm; }
    [[nodiscard]] const CommBoard& comm() const override { return m_comm; }

    // The core keeps its own NVRAM and EEPROM files in the save directory.
    void set_nvram_directory(const std::string& /*directory*/) override {}
    void load_nvram() override {}
    void save_nvram() const override {}

    [[nodiscard]] bool save_state_data(std::vector<u8>& out) const override;
    [[nodiscard]] bool load_state_data(std::span<const u8> data) override;

    [[nodiscard]] CpuStatus main_cpu_status() const override;
    [[nodiscard]] u64       cycles() const override { return m_frames * kCyclesPerFrame; }
    [[nodiscard]] u64       frames() const override { return m_frames; }
    void                    set_log_unmapped(bool /*enable*/) override {}

    /// The finished picture of the last run_frame().
    [[nodiscard]] const FlycastCore::Frame& video_frame() const { return m_core.frame(); }
    [[nodiscard]] double                    refresh_rate() const { return m_core.refresh_rate(); }
    [[nodiscard]] bool                      wants_exit() const { return m_core.shutdown_requested(); }

    // -- SoundBoard: the AICA output of the last run_frame() -----------------
    [[nodiscard]] std::span<const s16> pending_samples() const override { return m_audio; }
    void                               clear_pending_samples() override { m_audio.clear(); }
    [[nodiscard]] u32  sample_rate() const override { return static_cast<u32>(m_core.sample_rate()); }
    [[nodiscard]] bool present() const override { return true; }
    [[nodiscard]] u32  active_voices() const override { return 0; }

private:
    class NullComm final : public CommBoard {
    public:
        void               set_transport(std::unique_ptr<CommTransport>) override {}
        [[nodiscard]] bool link_alive() const override { return false; }
        [[nodiscard]] u8   link_id() const override { return 0; }
        [[nodiscard]] u8   link_count() const override { return 0; }
        [[nodiscard]] bool enabled() const override { return false; }
    };

    /// SH-4 at 200 MHz over a 60 Hz frame; only a figure for the status line.
    static constexpr u64 kCyclesPerFrame = 200'000'000 / 60;

    void apply_inputs();

    // The core has no const entry points; saving a state does not change it.
    mutable FlycastCore m_core;
    rom::GameSpec       m_game;
    Inputs              m_inputs;
    NullComm            m_comm;
    std::vector<s16>    m_audio;
    u64                 m_frames = 0;
    bool                m_video_attached = false;
    u32                 m_wide_mode = ~0U;  ///< last set_widescreen(); none yet
    std::array<u32, 2>  m_traced{};  ///< last pad state logged by KEISHO_NAOMI_TRACE
};

}  // namespace sm2::hw::naomi
