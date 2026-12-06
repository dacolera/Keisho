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
// Host side of the Flycast core (Sega NAOMI, NAOMI 2, Atomiswave).
//
// Flycast is built unmodified as its libretro library, which has no window,
// no menus and no audio device of its own: it asks the host for a Vulkan
// device, hands back the finished picture as an image on that device, and
// pushes audio and pulls input through callbacks. This class is that host.
// It depends on nothing else in Keisho, so the headless probe can use it too.
#pragma once

#if defined(SM2_VK_USE_VOLK)
// The Vulkan commands are volk's function pointers (VK_NO_PROTOTYPES).
#  include <volk.h>
#else
#  include <vulkan/vulkan.h>
#endif

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace sm2::hw::naomi {

class FlycastCore {
public:
    /// The device the core draws on. Keisho passes its own; the probe lets
    /// the core create one (create_device).
    struct VulkanDevice {
        VkInstance       instance     = VK_NULL_HANDLE;
        VkPhysicalDevice gpu          = VK_NULL_HANDLE;
        VkDevice         device       = VK_NULL_HANDLE;
        VkQueue          queue        = VK_NULL_HANDLE;
        std::uint32_t    queue_family = 0;
    };

    struct Paths {
        std::string game;        ///< ROM set archive (zip or 7z)
        std::string system_dir;  ///< holds dc/naomi.zip and the other BIOS sets
        std::string save_dir;    ///< NVRAM, EEPROM and save states
    };

    /// The picture of the last run_frame(), owned by the core. It stays valid
    /// until the frame after next (the core keeps two images in rotation).
    struct Frame {
        VkImageView   view   = VK_NULL_HANDLE;
        VkImage       image  = VK_NULL_HANDLE;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkFormat      format = VK_FORMAT_UNDEFINED;
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
        bool          fresh  = false;  ///< false when the core repeated a frame
    };

    static constexpr unsigned kPorts = 4;

    FlycastCore() = default;
    ~FlycastCore();
    FlycastCore(const FlycastCore&)            = delete;
    FlycastCore& operator=(const FlycastCore&) = delete;

    /// A core option ("reicast_internal_resolution" = "1280x960": the prefix is the core's old name), read by the
    /// core at load time and whenever it is changed afterwards.
    void set_option(const std::string& key, const std::string& value);

    /// Load the library, then the game. No drawing happens until attach().
    [[nodiscard]] bool open(const std::string& library);
    [[nodiscard]] bool load_game(const Paths& paths);

    /// Let the core create a device on `instance` with the features it wants.
    [[nodiscard]] bool create_device(VkInstance instance, VulkanDevice& out);

    /// Give the core its device. The queue must not be used by another thread
    /// during run_frame().
    [[nodiscard]] bool attach(const VulkanDevice& device);

    /// Emulate one video frame: polls input(), fills audio() and frame().
    void run_frame();

    [[nodiscard]] const Frame& frame() const { return m_frame; }

    /// Interleaved stereo, signed 16 bit, at sample_rate(). The caller takes
    /// what it wants and clears it.
    [[nodiscard]] std::vector<std::int16_t>& audio() { return m_audio; }

    /// RetroPad state per port: a bit per RETRO_DEVICE_ID_JOYPAD_*, and the
    /// two sticks ([stick][axis], -32768..32767).
    struct Pad {
        std::uint32_t                             buttons = 0;
        std::array<std::array<std::int16_t, 2>, 2> sticks{};
        std::int16_t                              l2 = 0;
        std::int16_t                              r2 = 0;
    };
    [[nodiscard]] Pad& pad(unsigned port) { return m_pads[port % kPorts]; }

    [[nodiscard]] double refresh_rate() const { return m_fps; }
    [[nodiscard]] double sample_rate() const { return m_sample_rate; }
    [[nodiscard]] bool   shutdown_requested() const { return m_shutdown; }

    /// Quarter turns counter-clockwise the host must give the picture before
    /// showing it: 1 for the games whose monitor stands on its side.
    [[nodiscard]] unsigned rotation() const { return m_rotation; }

    [[nodiscard]] bool save_state(std::vector<std::uint8_t>& out);
    [[nodiscard]] bool load_state(const std::uint8_t* data, std::size_t size);
    void               reset();

    /// Tear everything down, in the order the core needs.
    void close();

private:
    struct Api;
    struct Detail;
    friend struct Detail;

    bool environment(unsigned cmd, void* data);

    Api*                               m_api = nullptr;
    void*                              m_library = nullptr;
    Paths                              m_paths;
    std::map<std::string, std::string> m_options;
    bool                               m_options_dirty = false;

    VulkanDevice  m_device;
    Frame         m_frame;
    std::uint32_t m_sync_index = 0;
    std::mutex    m_queue_mutex;

    std::vector<std::int16_t> m_audio;
    std::array<Pad, kPorts>   m_pads{};

    double m_fps          = 60.0;
    double m_sample_rate  = 44100.0;
    bool   m_game_loaded  = false;
    bool   m_attached     = false;
    bool   m_initialised  = false;
    bool   m_shutdown     = false;
    unsigned m_rotation   = 0;
};

}  // namespace sm2::hw::naomi
