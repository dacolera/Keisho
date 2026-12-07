# ██╗  ██╗███████╗██╗███████╗██╗  ██╗ ██████╗
# ██║ ██╔╝██╔════╝██║██╔════╝██║  ██║██╔═══██╗
# █████╔╝ █████╗  ██║███████╗███████║██║   ██║
# ██╔═██╗ ██╔══╝  ██║╚════██║██╔══██║██║   ██║
# ██║  ██╗███████╗██║███████║██║  ██║╚██████╔╝
# ╚═╝  ╚═╝╚══════╝╚═╝╚══════╝╚═╝  ╚═╝ ╚═════╝
#            継 承  ( k e i s h ō )
#
# A Sega Model 1, 2 & 3 arcade emulator.
# Copyright (c) 2025+ Daniel Martin (dmanlfc)
# SPDX-License-Identifier: GPL-3.0-or-later
#
# This header must not be removed. Keisho is licensed under the GNU General
# Public License, version 3 or later, with additional terms under section 7 of
# that licence. See LICENSE and NOTICE.
#

# ---------------------------------------------------------------------------
# sm2_core — types, logging, small utilities
# ---------------------------------------------------------------------------

add_library(sm2_core STATIC
    core/archive.cpp
    core/config.cpp
    core/json.cpp
    core/cpu_topology.cpp
    core/log.cpp
    core/net.cpp
)
target_include_directories(sm2_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sm2_core PRIVATE sm2_warnings)
# Winsock for core/net.cpp. net.cpp also names these via #pragma comment(lib),
# but that is MSVC-only; naming them here covers clang-cl and MinGW too.
if(WIN32)
    target_link_libraries(sm2_core PUBLIC ws2_32 iphlpapi)
endif()

# ---------------------------------------------------------------------------
# sm2_render — backend-neutral render support
# ---------------------------------------------------------------------------
# Every backend needs render/geometry.cpp, so it lives here rather than in a
# GPU backend target.

add_library(sm2_render STATIC
    render/geometry.cpp
    render/image_write.cpp
    render/model3/frame_plan.cpp
    render/model3/model3_frame.cpp
    render/model3/r3d_math.cpp
    render/model3/r3d_model.cpp
    render/model3/scene.cpp
    render/model3/soft_backend.cpp
    render/model3/soft_render.cpp
    render/model3/texture_dump.cpp
    render/model3/texture_key.cpp
    render/model3/textures.cpp
    render/model3/tilegen.cpp
    render/panorama.cpp
    render/texture_dump.cpp
    render/texture_key.cpp
    render/texture_replace.cpp
)
target_link_libraries(sm2_render
    PUBLIC
        sm2_core
    PRIVATE
        sm2_warnings
        sm2_hw
        sm2_miniz
        sm2_stb
)

# ---------------------------------------------------------------------------
# sm2_render_vk — Vulkan backend (opt-in: SM2_BUILD_VULKAN)
# ---------------------------------------------------------------------------

if(SM2_BUILD_VULKAN)
    add_library(sm2_render_vk STATIC
        render/vk/context.cpp
        render/vk/frame_capture.cpp
        render/vk/model3_pass.cpp
        render/vk/poly3d_pass.cpp
        render/vk/present_pass.cpp
        render/vk/tilemap_pass.cpp
        render/vk/vk_common.cpp
        render/vk/vma_impl.cpp
        render/vk/vulkan_backend.cpp
    )
    # sm2_hw is needed only by the 3D pass, and no header here exposes its
    # types by value, so it is private.
    target_link_libraries(sm2_render_vk
        PUBLIC
            sm2_core
            sm2_render
            sm2_shaders
            Vulkan::Vulkan
            GPUOpen::VulkanMemoryAllocator
        PRIVATE
            sm2_warnings
            sm2_hw
            sm2_imgui_vk
            SDL3::SDL3
    )
    # GCC 12-14 emit a spurious -Wfree-nonheap-object inside std::vector when it
    # over-inlines allocate/deallocate at -O2+.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(sm2_render_vk PRIVATE -Wno-free-nonheap-object)
    endif()
endif()

# ---------------------------------------------------------------------------
# sm2_render_gl — OpenGL 4.3 core desktop backend
# ---------------------------------------------------------------------------

if(SM2_BUILD_OPENGL_DESKTOP OR SM2_BUILD_OPENGL_ES)
    if(SM2_BUILD_OPENGL_DESKTOP AND SM2_BUILD_OPENGL_ES)
        message(FATAL_ERROR
            "SM2_BUILD_OPENGL_DESKTOP and SM2_BUILD_OPENGL_ES are mutually "
            "exclusive. Enable one or the other, not both.")
    endif()

    add_library(sm2_render_gl STATIC
        render/gl/gl_backend.cpp
        render/gl/gl_common.cpp
        render/gl/gl_context.cpp
        render/gl/gl_frame_capture.cpp
        render/gl/gl_poly3d_pass.cpp
        render/gl/gl_present_pass.cpp
        render/gl/gl_tilemap_pass.cpp
        render/gl/model3_pass.cpp
    )
    # sm2_hw is used through forward declarations only; keisho's own link line
    # supplies it.
    target_link_libraries(sm2_render_gl
        PUBLIC
            sm2_core
            sm2_shaders
        PRIVATE
            sm2_warnings
            sm2_render
            $<$<BOOL:${SM2_BUILD_OPENGL_ES}>:sm2_imgui_gles>
            $<$<BOOL:${SM2_BUILD_OPENGL_DESKTOP}>:sm2_imgui_gl>
            SDL3::SDL3
    )
    if(SM2_BUILD_OPENGL_ES)
        target_compile_definitions(sm2_render_gl PRIVATE SM2_FORCE_GLES=1)
    endif()
endif()

# ---------------------------------------------------------------------------
# sm2_render_sdl: SDL_Renderer presenter (opt-in: SM2_BUILD_SDL_RENDERER)
# ---------------------------------------------------------------------------

if(SM2_BUILD_SDL_RENDERER)
    add_library(sm2_render_sdl STATIC render/sdl/sdl_backend.cpp)
    target_link_libraries(sm2_render_sdl
        PUBLIC
            sm2_core
        PRIVATE
            sm2_warnings
            sm2_render
            sm2_imgui_sdlr
            SDL3::SDL3
    )
endif()

# ---------------------------------------------------------------------------
# sm2_cpu — CPU cores ported from MAME
# ---------------------------------------------------------------------------
# Held to the relaxed warning profile: these files stay textually close to
# their MAME originals so upstream fixes remain diffable.

add_library(sm2_cpu STATIC
    cpu/i960/i960.cpp
    cpu/mb86233/mb86233.cpp
    cpu/mb86235/mb86235.cpp
    cpu/sharc/sharc.cpp
    cpu/v60/v60.cpp
    cpu/z80/z80.cpp
)
target_link_libraries(sm2_cpu
    PUBLIC
        sm2_core
    PRIVATE
        sm2_warnings_ported
)

# ---------------------------------------------------------------------------
# sm2_cpu_m68000 — the sound board's 68000
# ---------------------------------------------------------------------------
# Separate from sm2_cpu because the core is Musashi (MIT) rather than MAME and
# the glue is ours, so it is held to the strict warning profile.

add_library(sm2_cpu_m68000 STATIC
    cpu/m68000/m68000.cpp
)
target_link_libraries(sm2_cpu_m68000
    PUBLIC
        sm2_core
        sm2_musashi
    PRIVATE
        sm2_warnings
)

# ---------------------------------------------------------------------------
# sm2_cpu_jit — JIT infrastructure shared by the dynamically recompiled cores
# ---------------------------------------------------------------------------
# Both emitters are built on every host, whichever one it runs.

add_library(sm2_cpu_jit STATIC
    cpu/jit/arm64_emitter.cpp
    cpu/jit/block_cache.cpp
    cpu/jit/code_buffer.cpp
    cpu/jit/dispatcher.cpp
    cpu/jit/guest_memory.cpp
    cpu/jit/x64_emitter.cpp
)
target_link_libraries(sm2_cpu_jit
    PUBLIC
        sm2_core
    PRIVATE
        sm2_warnings
)

# ---------------------------------------------------------------------------
# sm2_cpu_ppc — the Model 3 PowerPC 603e / 603ev
# ---------------------------------------------------------------------------

add_library(sm2_cpu_ppc STATIC
    cpu/ppc/ppc.cpp
    cpu/ppc/ppc_decode.cpp
    cpu/ppc/ppc_helper.cpp
    cpu/ppc/ppc_interp.cpp
    cpu/ppc/ppc_jit_arm64.cpp
    cpu/ppc/ppc_jit_x64.cpp
)
target_link_libraries(sm2_cpu_ppc
    PUBLIC
        sm2_core
    PRIVATE
        sm2_cpu_jit
        sm2_warnings
)

# ---------------------------------------------------------------------------
# sm2_rom — game database and ROM loading
# ---------------------------------------------------------------------------

add_library(sm2_rom STATIC
    rom/game.cpp
    rom/game_db.cpp
    rom/rom_loader.cpp
    rom/rom_set.cpp
)
target_link_libraries(sm2_rom
    PUBLIC
        sm2_core
    PRIVATE
        sm2_warnings
        sm2_miniz
        sm2_7z
        pugixml::static
)

# ---------------------------------------------------------------------------
# sm2_hw_ported — hardware emulation kept textually close to its MAME original
# ---------------------------------------------------------------------------
# Relaxed warning profile, for the same reason as sm2_cpu.

add_library(sm2_hw_ported STATIC
    hw/geometrizer.cpp
    hw/mpeg_audio.cpp
    hw/multipcm.cpp
    hw/scsp.cpp
    hw/scsp_dsp.cpp
)
target_link_libraries(sm2_hw_ported
    PUBLIC
        sm2_core
    PRIVATE
        sm2_warnings_ported
)

# ---------------------------------------------------------------------------
# sm2_hw — the machine: memory map, timers, interrupts, I/O
# ---------------------------------------------------------------------------

add_library(sm2_hw STATIC
    hw/comm_udp.cpp
    hw/copro_fifo.cpp
    hw/copro_tgp.cpp
    hw/dsb2.cpp
    hw/dsbz80.cpp
    hw/eeprom_93c46.cpp
    hw/i8251.cpp
    hw/io_315_5649.cpp
    hw/m1audio.cpp
    hw/m1comm.cpp
    hw/m2comm.cpp
    hw/mb8421.cpp
    hw/model1io.cpp
    hw/model1io2.cpp
    hw/model2.cpp
    hw/model2b.cpp
    hw/model2c.cpp
    hw/model2_debug.cpp
    hw/model1.cpp
    hw/model1_geometry.cpp
    hw/model1_tgp.cpp
    hw/model2_original.cpp
    hw/model2_sound.cpp
    hw/model2_softrender.cpp
    hw/model2_softrender_async.cpp
    hw/model2_video.cpp
    hw/msm6253.cpp
    hw/rewind.cpp
    hw/save_state_io.cpp
    hw/sega_315_5338a.cpp
    hw/sega_315_5838_comp.cpp
    hw/sega_315_5881_crypt.cpp
    hw/segaic24.cpp
    hw/ym3438.cpp
    hw/z80ctc.cpp
    hw/z80pio.cpp
)
target_link_libraries(sm2_hw
    PUBLIC
        sm2_core
        sm2_cpu
        sm2_cpu_m68000
        sm2_hw_ported
        sm2_rom
        # ymfm is the FM synthesis behind hw/ym3438; PUBLIC because ym3438.h
        # exposes ymfm::ym3438 by value.
        sm2_ymfm
    PRIVATE
        sm2_warnings
        sm2_miniz
)

# ---------------------------------------------------------------------------
# sm2_hw_model3 — the Sega Model 3 machine, its chips and its sound board
# ---------------------------------------------------------------------------
# Builds on sm2_hw (EEPROM, 315-5881, link board). create_machine lives in
# sm2_machines below so the two do not depend on each other.

add_library(sm2_hw_model3 STATIC
    hw/model3/drive_board.cpp
    hw/model3/jtag.cpp
    hw/model3/model3.cpp
    hw/model3/model3_cpu_ppc.cpp
    hw/model3/model3_sound.cpp
    hw/model3/mpc10x.cpp
    hw/model3/net_board.cpp
    hw/model3/real3d.cpp
    hw/model3/rtc72421.cpp
    hw/model3/scheduler.cpp
    hw/model3/scsi_53c810.cpp
    hw/model3/tilegen.cpp
)
target_link_libraries(sm2_hw_model3
    PUBLIC
        sm2_core
        sm2_hw
        sm2_rom
    PRIVATE
        sm2_warnings
        sm2_miniz
)

# sm2_machines — create_machine(), which constructs every board
add_library(sm2_machines STATIC hw/machine_factory.cpp)
target_link_libraries(sm2_machines
    PUBLIC
        sm2_hw
        sm2_hw_model3
    PRIVATE
        sm2_warnings
)

# sm2_hw_naomi: NAOMI and NAOMI 2 (opt-in: SM2_BUILD_FLYCAST)
#
# The emulation is Flycast, built unmodified from 3rdparty/flycast as its
# libretro library by its own CMake project and loaded at run time, so none of
# its targets, options or bundled libraries meet Keisho's. The library lands
# beside the executable.
if(SM2_BUILD_FLYCAST)
    if(NOT SM2_BUILD_VULKAN)
        message(FATAL_ERROR "SM2_BUILD_FLYCAST needs SM2_BUILD_VULKAN: the core draws on the Vulkan backend's device")
    endif()
    include(ExternalProject)
    if(SM2_FLYCAST_STATIC)
        # No library to load: the core's archives are folded into one object
        # that shows only the libretro entry points (see the script).
        set(SM2_FLYCAST_OBJECT "${CMAKE_BINARY_DIR}/flycast/flycast_core.o")
        set(SM2_FLYCAST_LINKER "${CMAKE_LINKER}")
        set(SM2_FLYCAST_NM "${CMAKE_NM}")
        set(SM2_FLYCAST_EXTRA_ARGS "")
        if(PROSPERO)
            # The partial link needs --force-group-allocation, which the SDK's
            # LLD 18 does not have: GNU ld does it, the objects being plain
            # x86-64 ELF. No OpenGL on the console, and the link checks of a
            # cross build find C11 Annex K functions that the console's libc
            # does not have.
            find_program(SM2_FLYCAST_GNU_LD NAMES ld.bfd REQUIRED)
            set(SM2_FLYCAST_LINKER "${SM2_FLYCAST_GNU_LD}")
            set(SM2_FLYCAST_NM "${PS5_PAYLOAD_SDK}/bin/llvm-nm")
            set(SM2_FLYCAST_EXTRA_ARGS
                -DUSE_OPENGL=OFF
                -DCMAKE_CXX_SCAN_FOR_MODULES=OFF
                -DHAVE_MEMCPY_S=OFF -DHAVE_STRNCPY_S=OFF -DHAVE_STRERROR_S=OFF
                -DHAVE_STRERRORLEN_S=OFF -DHAVE_SNPRINTF_S=OFF)
        endif()
        ExternalProject_Add(flycast_core
            SOURCE_DIR "${CMAKE_SOURCE_DIR}/3rdparty/flycast"
            BINARY_DIR "${CMAKE_BINARY_DIR}/flycast"
            CMAKE_GENERATOR "${CMAKE_GENERATOR}"
            CMAKE_ARGS
                -DCMAKE_BUILD_TYPE=Release
                -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
                -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
                -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
                -DLIBRETRO=ON
                -DUSE_VULKAN=ON
                -DUSE_OPENMP=OFF
                -DKEISHO_STATIC_CORE=ON
                ${SM2_FLYCAST_EXTRA_ARGS}
            BUILD_ALWAYS ON
            BUILD_BYPRODUCTS "${SM2_FLYCAST_OBJECT}"
            INSTALL_COMMAND "${CMAKE_COMMAND}"
                "-DBUILD_DIR=${CMAKE_BINARY_DIR}/flycast"
                "-DOUTPUT=${SM2_FLYCAST_OBJECT}"
                "-DLINKER=${SM2_FLYCAST_LINKER}"
                "-DOBJCOPY=${CMAKE_OBJCOPY}"
                "-DNM=${SM2_FLYCAST_NM}"
                -P "${CMAKE_SOURCE_DIR}/cmake/FlycastStaticCore.cmake"
        )
    else()
        set(SM2_FLYCAST_LIBRARY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/flycast_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}")
        ExternalProject_Add(flycast_core
            SOURCE_DIR "${CMAKE_SOURCE_DIR}/3rdparty/flycast"
            BINARY_DIR "${CMAKE_BINARY_DIR}/flycast"
            CMAKE_GENERATOR "${CMAKE_GENERATOR}"
            CMAKE_ARGS
                -DCMAKE_BUILD_TYPE=Release
                -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
                -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
                -DLIBRETRO=ON
                -DUSE_VULKAN=ON
            BUILD_ALWAYS ON
            BUILD_BYPRODUCTS "${CMAKE_BINARY_DIR}/flycast/flycast_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}"
            INSTALL_COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${CMAKE_BINARY_DIR}/flycast/flycast_libretro${CMAKE_SHARED_LIBRARY_SUFFIX}"
                "${SM2_FLYCAST_LIBRARY}"
        )
    endif()

    add_library(sm2_hw_naomi STATIC
        hw/naomi/flycast_core.cpp
        hw/naomi/naomi.cpp
    )
    target_include_directories(sm2_hw_naomi SYSTEM PRIVATE
        "${CMAKE_SOURCE_DIR}/3rdparty/flycast/core/deps/libretro-common/include"
    )
    target_link_libraries(sm2_hw_naomi
        PUBLIC
            sm2_hw
            Vulkan::Vulkan
        PRIVATE
            sm2_warnings
            ${CMAKE_DL_LIBS}
    )
    add_dependencies(sm2_hw_naomi flycast_core)
    if(SM2_FLYCAST_STATIC)
        target_compile_definitions(sm2_hw_naomi PRIVATE SM2_FLYCAST_STATIC=1)
        target_link_libraries(sm2_hw_naomi PUBLIC "${SM2_FLYCAST_OBJECT}")
        # Shader caches collected on the target, linked in so a first run does
        # not compile them: spirv.cache and vulkan_pipeline.cache, as the core
        # leaves them in <saves>/flycast/dc. Either may be missing.
        set(SM2_FLYCAST_SEED_DIR "" CACHE PATH
            "Folder with spirv.cache and vulkan_pipeline.cache to link into the program")
        if(SM2_FLYCAST_SEED_DIR)
            if(EXISTS "${SM2_FLYCAST_SEED_DIR}/spirv.cache")
                target_compile_definitions(sm2_hw_naomi PRIVATE
                    SM2_FLYCAST_SPIRV_SEED="${SM2_FLYCAST_SEED_DIR}/spirv.cache")
                set_property(SOURCE hw/naomi/flycast_core.cpp APPEND PROPERTY
                    OBJECT_DEPENDS "${SM2_FLYCAST_SEED_DIR}/spirv.cache")
            endif()
            if(EXISTS "${SM2_FLYCAST_SEED_DIR}/vulkan_pipeline.cache")
                target_compile_definitions(sm2_hw_naomi PRIVATE
                    SM2_FLYCAST_PIPELINE_SEED="${SM2_FLYCAST_SEED_DIR}/vulkan_pipeline.cache")
                set_property(SOURCE hw/naomi/flycast_core.cpp APPEND PROPERTY
                    OBJECT_DEPENDS "${SM2_FLYCAST_SEED_DIR}/vulkan_pipeline.cache")
            endif()
        endif()
    endif()
    target_link_libraries(sm2_machines PUBLIC sm2_hw_naomi)
    target_compile_definitions(sm2_machines PUBLIC SM2_HAVE_FLYCAST=1)
endif()

# Deferred so it does not depend on where sm2_cpu_ppc is defined in this file.
function(sm2_model3_link_ppc)
    if(TARGET sm2_cpu_ppc)
        target_compile_definitions(sm2_hw_model3 PRIVATE SM2_MODEL3_HAVE_PPC=1)
        target_link_libraries(sm2_hw_model3 PUBLIC sm2_cpu_ppc)
    endif()
endfunction()
cmake_language(DEFER CALL sm2_model3_link_ppc)

# Without the SoundPort adapter the machine runs silent.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/hw/model3/model3_sound_port.cpp")
    target_sources(sm2_hw_model3 PRIVATE hw/model3/model3_sound_port.cpp)
    target_compile_definitions(sm2_hw_model3 PRIVATE SM2_MODEL3_HAVE_SOUND=1)
endif()

# ---------------------------------------------------------------------------
# keisho-bench: headless timing of the core (SM2_CORE_ONLY)
# ---------------------------------------------------------------------------

if(SM2_CORE_ONLY)
    add_subdirectory(bench)
    return()
endif()

# ---------------------------------------------------------------------------
# sm2_osd — window, input, audio, config
# ---------------------------------------------------------------------------

add_library(sm2_osd STATIC
    osd/audio.cpp
    osd/outputs.cpp
    osd/daytona_board.cpp
    osd/drive_command.cpp
    osd/frame_pacer.cpp
    osd/gui.cpp
    osd/gui_wheel.cpp
    osd/gui_folders.cpp
    osd/gui_boot.cpp
    osd/i18n.cpp
    osd/indy_board.cpp
    osd/input.cpp
    osd/http.cpp
    osd/scraper.cpp
    osd/drive.cpp
    osd/updater.cpp
    osd/touch_gamepad.cpp
    osd/ui_text.cpp
    osd/ui/kit.cpp
    osd/ui/theme.cpp
    osd/wheel_ffb.cpp
    osd/window.cpp
)
if(SM2_PLATFORM_ANDROID)
    target_sources(sm2_osd PRIVATE osd/android_platform.cpp)
endif()
if(PS5)
    target_sources(sm2_osd PRIVATE osd/ps5_platform.cpp)
    if(SM2_PS5_TITLE)
        target_compile_definitions(sm2_osd PUBLIC SM2_PS5_TITLE=1)
    endif()
endif()
# The host's application menu: a "Settings..." item on macOS, nothing elsewhere.
if(SM2_PLATFORM_MACOS)
    enable_language(OBJCXX)
    target_sources(sm2_osd PRIVATE osd/app_menu_macos.mm)
    target_link_libraries(sm2_osd PRIVATE "-framework Cocoa")
else()
    target_sources(sm2_osd PRIVATE osd/app_menu_none.cpp)
endif()
# System font lookup for the overlay's translations, per platform.
if(SM2_HAVE_FONTCONFIG)
    target_sources(sm2_osd PRIVATE osd/sysfont_fontconfig.cpp)
    target_link_libraries(sm2_osd PRIVATE PkgConfig::FONTCONFIG)
elseif(SM2_PLATFORM_MACOS)
    target_sources(sm2_osd PRIVATE osd/sysfont_coretext.cpp)
    target_link_libraries(sm2_osd PRIVATE "-framework CoreText" "-framework CoreFoundation")
elseif(SM2_PLATFORM_WINDOWS)
    target_sources(sm2_osd PRIVATE osd/sysfont_dwrite.cpp)
    target_link_libraries(sm2_osd PRIVATE dwrite)
else()
    target_sources(sm2_osd PRIVATE osd/sysfont_none.cpp)
endif()
# The overlay's assets, embedded as byte arrays: the Gamepad page's pad
# picture and the menu's font (Noto Sans, Latin/Greek/Cyrillic subset).
set(SM2_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
foreach(asset pad_xbox_outline.png notosans_ui.ttf)
    get_filename_component(symbol "${asset}" NAME_WE)
    set(asset_in  "${CMAKE_CURRENT_SOURCE_DIR}/osd/assets/${asset}")
    set(asset_out "${SM2_GENERATED_DIR}/assets/${symbol}.h")
    add_custom_command(
        OUTPUT  "${asset_out}"
        COMMAND ${CMAKE_COMMAND} -DSM2_IN=${asset_in} -DSM2_OUT=${asset_out}
                -DSM2_SYMBOL=${symbol} -P "${CMAKE_SOURCE_DIR}/cmake/EmbedBinary.cmake"
        DEPENDS "${asset_in}" "${CMAKE_SOURCE_DIR}/cmake/EmbedBinary.cmake"
        COMMENT "Embedding ${asset}")
    target_sources(sm2_osd PRIVATE "${asset_out}")
endforeach()
target_include_directories(sm2_osd PRIVATE "${SM2_GENERATED_DIR}")
if(SM2_HAVE_EVDEV)
    target_sources(sm2_osd PRIVATE osd/evdev_gun.cpp)
    target_compile_definitions(sm2_osd PUBLIC SM2_HAVE_EVDEV=1 SM2_HAVE_LIGHTGUNS=1)
    target_link_libraries(sm2_osd PRIVATE PkgConfig::UDEV)
elseif(SM2_PLATFORM_WINDOWS)
    target_sources(sm2_osd PRIVATE osd/rawinput_gun.cpp)
    target_compile_definitions(sm2_osd PUBLIC SM2_HAVE_LIGHTGUNS=1)
    target_link_libraries(sm2_osd PRIVATE hid cfgmgr32)
endif()
target_link_libraries(sm2_osd
    PUBLIC
        sm2_core
        sm2_hw
        sm2_imgui
        SDL3::SDL3
    PRIVATE
        sm2_render
        sm2_stb
        sm2_harfbuzz
        sm2_sheenbidi
        sm2_warnings
)
# The updater: release signatures (TweetNaCl) and the identifier of this build,
# rewritten at each build from `git describe`.
target_link_libraries(sm2_osd PRIVATE sm2_tweetnacl)
set(SM2_BUILD_ID_HEADER "${CMAKE_BINARY_DIR}/generated/build_id.h")
add_custom_target(sm2_build_id
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_SOURCE_DIR} -DOUTPUT=${SM2_BUILD_ID_HEADER}
            -P ${CMAKE_SOURCE_DIR}/cmake/BuildId.cmake
    BYPRODUCTS ${SM2_BUILD_ID_HEADER}
    COMMENT "Recording the build identifier"
    VERBATIM)
add_dependencies(sm2_osd sm2_build_id)
target_include_directories(sm2_osd PRIVATE "${CMAKE_BINARY_DIR}/generated")

# libcurl for everything that reaches the network (osd/http.cpp: artwork,
# updates, library sync); absent -> those compile to no-ops.
if(SM2_HAVE_CURL)
    target_link_libraries(sm2_osd PRIVATE CURL::libcurl sm2_miniz)
    target_compile_definitions(sm2_osd PRIVATE SM2_HAVE_CURL=1)
    if(PS5 AND SM2_PS5_TITLE)
        # No certificate store for a title to read: the CA bundle is embedded.
        target_sources(sm2_osd PRIVATE osd/dns.cpp)
        set(SM2_HTTP_CA_BUNDLE "${CMAKE_SOURCE_DIR}/ps5/net/cacert.pem")
        set_source_files_properties(osd/http.cpp PROPERTIES
            COMPILE_DEFINITIONS "SM2_HTTP_CA_BUNDLE=\"${SM2_HTTP_CA_BUNDLE}\""
            OBJECT_DEPENDS "${SM2_HTTP_CA_BUNDLE}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Keisho — the executable
# ---------------------------------------------------------------------------

if(SM2_PLATFORM_ANDROID)
    add_library(main SHARED
        main.cpp
    )
    set(SM2_APP_TARGET main)
else()
    if(SM2_PS5_TITLE)
        # A PS5 native title: linked against RADV, signed and laid out as
        # dist/<TITLE_ID>/ by ps5/title/link-title.sh, which takes CMake's link
        # line as its inputs.
        set(SM2_PS5_TITLE_DIR "${CMAKE_BINARY_DIR}/dist/PPSA99640")
        set(SM2_PS5_VULKAN_DIR "" CACHE PATH "mihawk-99/PS5_Vulkan checkout (its build and runtime)")
        set(CMAKE_CXX_LINK_EXECUTABLE
            "env PS5_VULKAN_DIR=${SM2_PS5_VULKAN_DIR} PS5_PAYLOAD_SDK=${PS5_PAYLOAD_SDK} RADV_ARCHIVE=${SM2_PS5_RADV_DIR}/lib/libvulkan_radeon.ps5.a KEISHO_TITLE_DIR=${SM2_PS5_TITLE_DIR} KEISHO_SOURCE_DIR=${CMAKE_SOURCE_DIR} bash ${CMAKE_SOURCE_DIR}/ps5/title/link-title.sh <TARGET> <OBJECTS> <LINK_LIBRARIES>")
    endif()
    add_executable(keisho
        main.cpp
    )
    set(SM2_APP_TARGET keisho)
endif()

# On macOS build a .app bundle so Finder and the Dock show the icon.
if(SM2_PLATFORM_MACOS)
    set(SM2_MACOS_ICNS "${CMAKE_SOURCE_DIR}/data/icons/keisho.icns")
    set_target_properties(${SM2_APP_TARGET} PROPERTIES
        OUTPUT_NAME   "Keisho"
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST      "${CMAKE_SOURCE_DIR}/cmake/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME     "Keisho"
        MACOSX_BUNDLE_GUI_IDENTIFIER  "io.github.keisho-emu.keisho"
        MACOSX_BUNDLE_BUNDLE_VERSION        "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING  "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE       "keisho.icns")
    # Package the icns and the ROM database into Contents/Resources so the
    # bundle is self-contained.
    target_sources(${SM2_APP_TARGET} PRIVATE
        "${SM2_MACOS_ICNS}"
        "${CMAKE_SOURCE_DIR}/data/games.xml")
    set_source_files_properties(
        "${SM2_MACOS_ICNS}"
        "${CMAKE_SOURCE_DIR}/data/games.xml"
        PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    # The overlay's translations, in Contents/Resources/lang.
    file(GLOB SM2_LANG_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/data/lang/*.po")
    target_sources(${SM2_APP_TARGET} PRIVATE ${SM2_LANG_FILES})
    set_source_files_properties(${SM2_LANG_FILES}
        PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/lang")
    # Fonts for scripts a system may lack, in Contents/Resources/lang/fonts.
    file(GLOB SM2_LANG_FONTS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/data/lang/fonts/*")
    target_sources(${SM2_APP_TARGET} PRIVATE ${SM2_LANG_FONTS})
    set_source_files_properties(${SM2_LANG_FONTS}
        PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/lang/fonts")
elseif(SM2_PLATFORM_WINDOWS)
    # No console window on launch; keep int main().
    if(MSVC)
        set_target_properties(keisho PROPERTIES WIN32_EXECUTABLE TRUE)
        target_link_options(keisho PRIVATE "/ENTRY:mainCRTStartup")
    endif()
    # Compile the .ico into the .exe so Explorer and the taskbar show it. The
    # running window's icon is set in osd/window.cpp.
    set(SM2_WIN_ICON "${CMAKE_SOURCE_DIR}/data/icons/keisho.ico")
    configure_file(
        "${CMAKE_SOURCE_DIR}/cmake/keisho.rc.in"
        "${CMAKE_BINARY_DIR}/keisho.rc"
        @ONLY)
    target_sources(${SM2_APP_TARGET} PRIVATE "${CMAKE_BINARY_DIR}/keisho.rc")
    # Delay-load the Vulkan loader: an old or missing vulkan-1.dll lacks the
    # 1.3 exports and would stop the exe starting, even for OpenGL/software.
    if(MSVC AND SM2_BUILD_VULKAN)
        target_link_options(${SM2_APP_TARGET} PRIVATE "/DELAYLOAD:vulkan-1.dll")
        target_link_libraries(${SM2_APP_TARGET} PRIVATE delayimp)
    endif()
endif()
# sm2_core, sm2_cpu and sm2_rom come in PUBLIC through sm2_osd and sm2_hw;
# naming them again makes the linker warn about duplicate archives.
target_link_libraries(${SM2_APP_TARGET}
    PRIVATE
        sm2_osd
        sm2_render
        sm2_hw
        sm2_hw_model3
        sm2_machines
        sm2_warnings
)
if(SM2_PLATFORM_ANDROID)
    target_link_libraries(${SM2_APP_TARGET} PRIVATE android log)
    if(SM2_BUILD_OPENGL_ES)
        target_link_libraries(${SM2_APP_TARGET} PRIVATE GLESv3)
    endif()
    target_link_libraries(sm2_core PUBLIC log)
endif()
if(SM2_BUILD_VULKAN)
    target_link_libraries(${SM2_APP_TARGET} PRIVATE sm2_render_vk)
endif()
if(SM2_BUILD_OPENGL_DESKTOP OR SM2_BUILD_OPENGL_ES)
    target_link_libraries(${SM2_APP_TARGET} PRIVATE sm2_render_gl)
endif()
if(SM2_BUILD_SDL_RENDERER)
    target_link_libraries(${SM2_APP_TARGET} PRIVATE sm2_render_sdl)
endif()

target_compile_definitions(${SM2_APP_TARGET} PRIVATE
    $<$<BOOL:${SM2_BUILD_VULKAN}>:SM2_HAVE_VULKAN=1>
    $<$<BOOL:${SM2_BUILD_OPENGL_DESKTOP}>:SM2_HAVE_OPENGL_DESKTOP=1>
    $<$<BOOL:${SM2_BUILD_OPENGL_ES}>:SM2_HAVE_OPENGL_ES=1>
    $<$<BOOL:${SM2_BUILD_SDL_RENDERER}>:SM2_HAVE_SDL_RENDERER=1>
)

# Keep games.xml beside the binary so a freshly built tree runs as is. The
# macOS bundle carries it in Contents/Resources instead, and Android stages
# them into APK assets via Gradle.
if(NOT SM2_PLATFORM_MACOS AND NOT SM2_PLATFORM_ANDROID)
    add_custom_command(TARGET ${SM2_APP_TARGET} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_SOURCE_DIR}/data/games.xml"
                "$<TARGET_FILE_DIR:${SM2_APP_TARGET}>/games.xml"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_SOURCE_DIR}/data/lang"
                "$<TARGET_FILE_DIR:${SM2_APP_TARGET}>/lang"
        COMMENT "Staging games.xml and translations"
        VERBATIM
    )
endif()

target_compile_definitions(sm2_osd PRIVATE SM2_VERSION="${PROJECT_VERSION}")
target_compile_definitions(${SM2_APP_TARGET} PRIVATE
    SM2_VERSION="${PROJECT_VERSION}"
    $<$<BOOL:${SM2_ENABLE_VALIDATION}>:SM2_ENABLE_VALIDATION=1>
)

# On macOS the Vulkan loader is not in a default search path, so record where
# it was found. Without this the binary only runs from a shell that has sourced
# the SDK's setup-env.sh.
if(SM2_PLATFORM_MACOS AND SM2_BUILD_VULKAN)
    get_target_property(sm2_vulkan_library Vulkan::Vulkan IMPORTED_LOCATION)
    if(sm2_vulkan_library)
        get_filename_component(sm2_vulkan_dir "${sm2_vulkan_library}" DIRECTORY)
        set_target_properties(${SM2_APP_TARGET} PROPERTIES
            BUILD_RPATH   "${sm2_vulkan_dir}"
            INSTALL_RPATH "${sm2_vulkan_dir}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Installation
# ---------------------------------------------------------------------------
# `cmake --install` lays the emulator out in a standard prefix:
#   bin/keisho                          the executable
#   share/keisho/games.xml              the ROM database (GameDatabase::locate
#                                        searches ../share/keisho for it)
#   share/keisho/lang/*.po              the overlay's translations
#   share/keisho/lang/fonts/*.ttf       fonts for scripts the system may lack
# plus the desktop-integration icons per platform (below). The in-window icon
# is compiled in (src/osd/app_icon.h).

if(NOT SM2_PLATFORM_ANDROID)
include(GNUInstallDirs)

set(SM2_ICON_DIR "${CMAKE_SOURCE_DIR}/data/icons")

if(SM2_PLATFORM_MACOS)
    # The .app is self-contained and needs nothing alongside it.
    install(TARGETS keisho BUNDLE DESTINATION ".")
elseif(SM2_PLATFORM_WINDOWS)
    # Keep games.xml beside the .exe (GameDatabase::locate checks the exe dir)
    # so the install prefix is one self-contained folder to zip and run.
    install(TARGETS keisho RUNTIME DESTINATION ".")
    install(FILES "${CMAKE_SOURCE_DIR}/data/games.xml" DESTINATION ".")
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/lang" DESTINATION "."
            FILES_MATCHING PATTERN "*.po" PATTERN "*.ttf" PATTERN "OFL.txt")
    install(FILES "${SM2_ICON_DIR}/keisho.ico" DESTINATION ".")
else()
    install(TARGETS keisho RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES "${CMAKE_SOURCE_DIR}/data/games.xml"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/keisho")
    if(SM2_BUILD_FLYCAST AND NOT SM2_FLYCAST_STATIC)
        # A fixed "lib", not CMAKE_INSTALL_LIBDIR: the executable looks for
        # the core in ../lib, and an AppDir keeps its libraries there.
        install(PROGRAMS "${SM2_FLYCAST_LIBRARY}" DESTINATION "lib")
    endif()
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/lang"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/keisho"
            FILES_MATCHING PATTERN "*.po" PATTERN "*.ttf" PATTERN "OFL.txt")
endif()

if(SM2_PLATFORM_LINUX)
    # Freedesktop hicolor icon theme: one PNG per size, named after the
    # .desktop file's Icon key.
    foreach(sz 48 128 256 512)
        install(FILES "${SM2_ICON_DIR}/keisho-${sz}.png"
                DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${sz}x${sz}/apps"
                RENAME "keisho.png")
    endforeach()
    # Scalable slot: our SVG carries the exact artwork, so hand it to themes
    # that prefer scalable icons.
    install(FILES "${SM2_ICON_DIR}/keisho.svg"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")

    # A .desktop launcher so the icon and app show up in the applications menu.
    configure_file(
        "${CMAKE_SOURCE_DIR}/cmake/keisho.desktop.in"
        "${CMAKE_BINARY_DIR}/keisho.desktop"
        @ONLY)
    install(FILES "${CMAKE_BINARY_DIR}/keisho.desktop"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
endif()
endif()

# macOS needs nothing extra here: the icon (keisho.icns) and games.xml are
# packaged inside the .app bundle above.
