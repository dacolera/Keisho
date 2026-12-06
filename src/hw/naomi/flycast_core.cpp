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
// See flycast_core.h. The libretro API has no user pointer on most of its
// callbacks, so one core is live at a time (g_core).
#include "hw/naomi/flycast_core.h"

#include "core/log.h"

#include <libretro.h>
#include <libretro_vulkan.h>

#include <dlfcn.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

// Shader caches linked into the program for the core to start from (see
// ShaderCompiler::Compile and VulkanContext::init in the core): the SPIR-V of
// its shaders, the same on every machine, and the driver's pipeline cache,
// which only a console with one GPU and one driver can share. Both are
// optional and come from the build (SM2_FLYCAST_SEED_DIR).
#define SM2_SEED(symbol, file)                                                              \
    __asm__(".pushsection .rodata\n"                                                        \
            ".balign 16\n"                                                                  \
            ".globl " #symbol "\n" #symbol ":\n"                                            \
            ".incbin \"" file "\"\n"                                                        \
            #symbol "_end:\n"                                                               \
            ".balign 4\n"                                                                   \
            ".globl " #symbol "_size\n" #symbol "_size:\n"                                  \
            ".int " #symbol "_end - " #symbol "\n"                                          \
            ".popsection\n")
#if defined(SM2_FLYCAST_SPIRV_SEED)
SM2_SEED(keisho_spirv_seed, SM2_FLYCAST_SPIRV_SEED);
#endif
#if defined(SM2_FLYCAST_PIPELINE_SEED)
SM2_SEED(keisho_pipeline_seed, SM2_FLYCAST_PIPELINE_SEED);
#endif
#undef SM2_SEED

namespace sm2::hw::naomi {

namespace {
FlycastCore* g_core = nullptr;

void core_log(enum retro_log_level level, const char* format, ...)
{
    if (level < RETRO_LOG_INFO) {
        return;
    }
    char                     line[1024];
    va_list                  args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    std::size_t length = std::strlen(line);
    while (length != 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
        line[--length] = '\0';
    }
    // Through Keisho's log, so the core's messages reach the log file too: a
    // console has no stderr to read.
    switch (level) {
        case RETRO_LOG_ERROR: SM2_ERROR("flycast: %s", line); break;
        case RETRO_LOG_WARN:  SM2_WARN("flycast: %s", line); break;
        default:              SM2_INFO("flycast: %s", line); break;
    }
}
}  // namespace

struct FlycastCore::Api {
    void (*set_environment)(retro_environment_t);
    void (*set_video_refresh)(retro_video_refresh_t);
    void (*set_audio_sample)(retro_audio_sample_t);
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*set_input_poll)(retro_input_poll_t);
    void (*set_input_state)(retro_input_state_t);
    void (*init)();
    void (*deinit)();
    bool (*load_game)(const retro_game_info*);
    void (*unload_game)();
    void (*get_system_av_info)(retro_system_av_info*);
    void (*set_controller_port_device)(unsigned, unsigned);
    void (*run)();
    void (*reset)();
    std::size_t (*serialize_size)();
    bool (*serialize)(void*, std::size_t);
    bool (*unserialize)(const void*, std::size_t);

    retro_hw_render_callback                                     hw_render{};
    const retro_hw_render_context_negotiation_interface_vulkan* negotiation = nullptr;
    retro_hw_render_interface_vulkan                             vulkan{};
};

// The C callbacks, as static members so they reach the private state.
struct FlycastCore::Detail {
    static bool environment(unsigned cmd, void* data)
    {
        return g_core != nullptr && g_core->environment(cmd, data);
    }

    static void video(const void* data, unsigned width, unsigned height, std::size_t)
    {
        if (g_core == nullptr) {
            return;
        }
        // RETRO_HW_FRAME_BUFFER_VALID: the picture is the image of set_image.
        // Null: the core repeated the previous frame.
        g_core->m_frame.fresh = data != nullptr;
        if (data != nullptr) {
            g_core->m_frame.width  = width;
            g_core->m_frame.height = height;
        }
    }

    static void audio_sample(std::int16_t left, std::int16_t right)
    {
        if (g_core != nullptr) {
            g_core->m_audio.push_back(left);
            g_core->m_audio.push_back(right);
        }
    }

    static std::size_t audio_batch(const std::int16_t* data, std::size_t frames)
    {
        if (g_core != nullptr) {
            g_core->m_audio.insert(g_core->m_audio.end(), data, data + frames * 2);
        }
        return frames;
    }

    static void input_poll() {}

    static std::int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
    {
        if (g_core == nullptr || port >= kPorts) {
            return 0;
        }
        const Pad& pad = g_core->m_pads[port];
        switch (device & RETRO_DEVICE_MASK) {
            case RETRO_DEVICE_JOYPAD:
                if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
                    return static_cast<std::int16_t>(pad.buttons & 0xffff);
                }
                return static_cast<std::int16_t>((pad.buttons >> id) & 1);
            case RETRO_DEVICE_ANALOG:
                if (index == RETRO_DEVICE_INDEX_ANALOG_BUTTON) {
                    if (id == RETRO_DEVICE_ID_JOYPAD_L2) return pad.l2;
                    if (id == RETRO_DEVICE_ID_JOYPAD_R2) return pad.r2;
                    return 0;
                }
                if (index < 2 && id < 2) {
                    return pad.sticks[index][id];
                }
                return 0;
            default:
                return 0;
        }
    }

    // --- retro_hw_render_interface_vulkan ---
    static void set_image(void* handle, const retro_vulkan_image* image, std::uint32_t,
                          const VkSemaphore*, std::uint32_t)
    {
        auto* core = static_cast<FlycastCore*>(handle);
        if (image == nullptr) {
            core->m_frame.view = VK_NULL_HANDLE;
            return;
        }
        core->m_frame.view   = image->image_view;
        core->m_frame.image  = image->create_info.image;
        core->m_frame.layout = image->image_layout;
        core->m_frame.format = image->create_info.format;
    }
    static std::uint32_t sync_index(void* handle)
    {
        return static_cast<FlycastCore*>(handle)->m_sync_index;
    }
    static std::uint32_t sync_index_mask(void*) { return 0x3; }
    static void          set_command_buffers(void*, std::uint32_t, const VkCommandBuffer*) {}
    static void          wait_sync_index(void*) {}
    static void          lock_queue(void* handle)
    {
        static_cast<FlycastCore*>(handle)->m_queue_mutex.lock();
    }
    static void unlock_queue(void* handle)
    {
        static_cast<FlycastCore*>(handle)->m_queue_mutex.unlock();
    }
    static void set_signal_semaphore(void*, VkSemaphore) {}
};

FlycastCore::~FlycastCore()
{
    close();
}

void FlycastCore::set_option(const std::string& key, const std::string& value)
{
    m_options[key]  = value;
    m_options_dirty = true;
}

bool FlycastCore::open(const std::string& library)
{
    if (g_core != nullptr) {
        std::fprintf(stderr, "flycast: a core is already running\n");
        return false;
    }
#if defined(SM2_FLYCAST_STATIC)
    // The core is part of the executable: its entry points are plain symbols.
    static_cast<void>(library);
    m_api                             = new Api();
    m_api->set_environment            = &retro_set_environment;
    m_api->set_video_refresh          = &retro_set_video_refresh;
    m_api->set_audio_sample           = &retro_set_audio_sample;
    m_api->set_audio_sample_batch     = &retro_set_audio_sample_batch;
    m_api->set_input_poll             = &retro_set_input_poll;
    m_api->set_input_state            = &retro_set_input_state;
    m_api->init                       = &retro_init;
    m_api->deinit                     = &retro_deinit;
    m_api->load_game                  = &retro_load_game;
    m_api->unload_game                = &retro_unload_game;
    m_api->get_system_av_info         = &retro_get_system_av_info;
    m_api->set_controller_port_device = &retro_set_controller_port_device;
    m_api->run                        = &retro_run;
    m_api->reset                      = &retro_reset;
    m_api->serialize_size             = &retro_serialize_size;
    m_api->serialize                  = &retro_serialize;
    m_api->unserialize                = &retro_unserialize;
    g_core                            = this;
    return true;
#else
    m_library = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (m_library == nullptr) {
        std::fprintf(stderr, "flycast: cannot load %s: %s\n", library.c_str(), dlerror());
        return false;
    }
    m_api   = new Api();
    bool ok = true;
    const auto bind = [&](auto& target, const char* name) {
        target = reinterpret_cast<std::remove_reference_t<decltype(target)>>(dlsym(m_library, name));
        if (target == nullptr) {
            std::fprintf(stderr, "flycast: %s has no %s\n", library.c_str(), name);
            ok = false;
        }
    };
    bind(m_api->set_environment, "retro_set_environment");
    bind(m_api->set_video_refresh, "retro_set_video_refresh");
    bind(m_api->set_audio_sample, "retro_set_audio_sample");
    bind(m_api->set_audio_sample_batch, "retro_set_audio_sample_batch");
    bind(m_api->set_input_poll, "retro_set_input_poll");
    bind(m_api->set_input_state, "retro_set_input_state");
    bind(m_api->init, "retro_init");
    bind(m_api->deinit, "retro_deinit");
    bind(m_api->load_game, "retro_load_game");
    bind(m_api->unload_game, "retro_unload_game");
    bind(m_api->get_system_av_info, "retro_get_system_av_info");
    bind(m_api->set_controller_port_device, "retro_set_controller_port_device");
    bind(m_api->run, "retro_run");
    bind(m_api->reset, "retro_reset");
    bind(m_api->serialize_size, "retro_serialize_size");
    bind(m_api->serialize, "retro_serialize");
    bind(m_api->unserialize, "retro_unserialize");
    if (!ok) {
        close();
        return false;
    }
    g_core = this;
    return true;
#endif
}

bool FlycastCore::load_game(const Paths& paths)
{
    if (m_api == nullptr) {
        return false;
    }
    m_paths = paths;

    m_api->set_environment(&Detail::environment);
    m_api->set_video_refresh(&Detail::video);
    m_api->set_audio_sample(&Detail::audio_sample);
    m_api->set_audio_sample_batch(&Detail::audio_batch);
    m_api->set_input_poll(&Detail::input_poll);
    m_api->set_input_state(&Detail::input_state);
    m_api->init();
    m_initialised = true;

    retro_game_info info{};
    info.path = m_paths.game.c_str();
    if (!m_api->load_game(&info)) {
        std::fprintf(stderr, "flycast: could not load %s\n", m_paths.game.c_str());
        return false;
    }
    m_game_loaded = true;
    if (m_api->hw_render.context_type != RETRO_HW_CONTEXT_VULKAN) {
        std::fprintf(stderr, "flycast: the core did not ask for Vulkan\n");
        return false;
    }

    retro_system_av_info av{};
    m_api->get_system_av_info(&av);
    m_fps          = av.timing.fps > 0.0 ? av.timing.fps : 60.0;
    m_sample_rate  = av.timing.sample_rate > 0.0 ? av.timing.sample_rate : 44100.0;
    m_frame.width  = av.geometry.base_width;
    m_frame.height = av.geometry.base_height;
    for (unsigned port = 0; port < kPorts; ++port) {
        m_api->set_controller_port_device(port, RETRO_DEVICE_JOYPAD);
    }
    return true;
}

bool FlycastCore::create_device(VkInstance instance, VulkanDevice& out)
{
    if (m_api == nullptr || m_api->negotiation == nullptr
        || m_api->negotiation->create_device == nullptr) {
        return false;
    }
    retro_vulkan_context context{};
    if (!m_api->negotiation->create_device(&context, instance, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                           vkGetInstanceProcAddr, nullptr, 0, nullptr, 0,
                                           nullptr)) {
        return false;
    }
    out.instance     = instance;
    out.gpu          = context.gpu;
    out.device       = context.device;
    out.queue        = context.queue;
    out.queue_family = context.queue_family_index;
    return true;
}

bool FlycastCore::attach(const VulkanDevice& device)
{
    if (!m_game_loaded || m_api->hw_render.context_reset == nullptr) {
        return false;
    }
    m_device = device;

    auto& vk                  = m_api->vulkan;
    vk.interface_type         = RETRO_HW_RENDER_INTERFACE_VULKAN;
    vk.interface_version      = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
    vk.handle                 = this;
    vk.instance               = device.instance;
    vk.gpu                    = device.gpu;
    vk.device                 = device.device;
    vk.get_device_proc_addr   = vkGetDeviceProcAddr;
    vk.get_instance_proc_addr = vkGetInstanceProcAddr;
    vk.queue                  = device.queue;
    vk.queue_index            = device.queue_family;
    vk.set_image              = &Detail::set_image;
    vk.get_sync_index         = &Detail::sync_index;
    vk.get_sync_index_mask    = &Detail::sync_index_mask;
    vk.set_command_buffers    = &Detail::set_command_buffers;
    vk.wait_sync_index        = &Detail::wait_sync_index;
    vk.lock_queue             = &Detail::lock_queue;
    vk.unlock_queue           = &Detail::unlock_queue;
    vk.set_signal_semaphore   = &Detail::set_signal_semaphore;

    m_attached = true;
    m_api->hw_render.context_reset();
    return true;
}

void FlycastCore::run_frame()
{
    if (!m_attached) {
        return;
    }
    m_sync_index  = (m_sync_index + 1) & 1;
    m_frame.fresh = false;
    m_api->run();
}

bool FlycastCore::save_state(std::vector<std::uint8_t>& out)
{
    if (!m_game_loaded) {
        return false;
    }
    out.resize(m_api->serialize_size());
    return !out.empty() && m_api->serialize(out.data(), out.size());
}

bool FlycastCore::load_state(const std::uint8_t* data, std::size_t size)
{
    return m_game_loaded && m_api->unserialize(data, size);
}

void FlycastCore::reset()
{
    if (m_game_loaded) {
        m_api->reset();
    }
}

void FlycastCore::close()
{
    if (m_api != nullptr) {
        if (m_attached && m_api->hw_render.context_destroy != nullptr) {
            m_api->hw_render.context_destroy();
        }
        if (m_game_loaded) {
            m_api->unload_game();
        }
        if (m_initialised) {
            m_api->deinit();
        }
        delete m_api;
        m_api = nullptr;
    }
    m_attached    = false;
    m_game_loaded = false;
    m_initialised = false;
    m_frame       = {};
    if (m_library != nullptr) {
        dlclose(m_library);
        m_library = nullptr;
    }
    if (g_core == this) {
        g_core = nullptr;
    }
}

bool FlycastCore::environment(unsigned cmd, void* data)
{
    switch (cmd) {
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
            *static_cast<const char**>(data) = m_paths.system_dir.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *static_cast<const char**>(data) = m_paths.save_dir.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            static_cast<retro_log_callback*>(data)->log = &core_log;
            return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        case RETRO_ENVIRONMENT_SET_ROTATION:
            m_rotation = *static_cast<const unsigned*>(data) & 3U;
            return true;
        case RETRO_ENVIRONMENT_SET_GEOMETRY:
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
            return true;
        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
            return true;
        case RETRO_ENVIRONMENT_GET_JIT_CAPABLE:
            *static_cast<bool*>(data) = true;
            return true;
        case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
            *static_cast<unsigned*>(data) = RETRO_HW_CONTEXT_VULKAN;
            return true;
        case RETRO_ENVIRONMENT_SET_HW_RENDER: {
            auto* callback = static_cast<retro_hw_render_callback*>(data);
            if (callback->context_type != RETRO_HW_CONTEXT_VULKAN) {
                return false;
            }
            m_api->hw_render = *callback;
            return true;
        }
        case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
            m_api->negotiation =
                static_cast<const retro_hw_render_context_negotiation_interface_vulkan*>(data);
            return true;
        case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
            if (!m_attached) {
                return false;
            }
            *static_cast<const retro_hw_render_interface**>(data) =
                reinterpret_cast<const retro_hw_render_interface*>(&m_api->vulkan);
            return true;
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
            const auto* av = static_cast<const retro_system_av_info*>(data);
            if (av->timing.fps > 0.0) m_fps = av->timing.fps;
            if (av->timing.sample_rate > 0.0) m_sample_rate = av->timing.sample_rate;
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            auto*      variable = static_cast<retro_variable*>(data);
            const auto found    = variable->key != nullptr ? m_options.find(variable->key)
                                                           : m_options.end();
            if (found == m_options.end()) {
                variable->value = nullptr;
                return false;
            }
            variable->value = found->second.c_str();
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            *static_cast<bool*>(data) = m_options_dirty;
            m_options_dirty           = false;
            return true;
        case RETRO_ENVIRONMENT_SET_MESSAGE: {
            const auto* message = static_cast<const retro_message*>(data);
            if (message != nullptr && message->msg != nullptr) {
                std::fprintf(stderr, "[flycast] %s\n", message->msg);
            }
            return true;
        }
        case RETRO_ENVIRONMENT_SHUTDOWN:
            m_shutdown = true;
            return true;
        default:
            return false;
    }
}

}  // namespace sm2::hw::naomi
