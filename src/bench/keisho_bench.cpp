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
// keisho-bench: times the emulation core and the software renderer with no
// window, GUI or audio device, to see whether a new target holds full speed
// before the platform layer is ported to it.
//
// The game database is built in, so the only file needed is the ROM. On a PS5
// it is looked for on a USB drive and under /data, and otherwise fetched over
// HTTP from the development PC. Results go to stdout, to a log file, to a TCP
// listener on the development PC and, on a PS5, to an on-screen notification.

#include "core/log.h"

#include "core/brand.h"
#include "core/types.h"
#include "hw/machine.h"
#include "hw/machine_factory.h"
#include "hw/model2_machine_base.h"
#include "hw/model2_softrender.h"
#include "hw/model2_softrender_async.h"
#include "rom/game_db.h"
#include "rom/rom_loader.h"

#include <arpa/inet.h>
#include <signal.h>
#include <ucontext.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <exception>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#ifndef KEISHO_BENCH_HOST
#define KEISHO_BENCH_HOST "192.168.68.62"
#endif

// games.xml, linked in by bench/games_xml.S.
extern "C" const char keisho_games_xml[];
extern "C" const char keisho_games_xml_end[];

#ifdef __PROSPERO__
extern "C" {
struct notify_request {
    char useless1[45];
    char message[3075];
};
int sceKernelSendNotificationRequest(int, notify_request*, size_t, int);
}
#endif

namespace {

using namespace sm2;
using Clock = std::chrono::steady_clock;

constexpr u16 kLogPort  = 9999;  ///< nc -lk 9999 on the development PC
constexpr u16 kHttpPort = 8000;  ///< python3 -m http.server 8000 in the ROM folder

#ifdef __PROSPERO__
constexpr const char* kDataDir = "/data/keisho";
#else
constexpr const char* kDataDir = ".";
#endif

std::FILE* g_log_file = nullptr;
int        g_log_sock = -1;

void notify(const char* text)
{
#ifdef __PROSPERO__
    notify_request req{};
    std::snprintf(req.message, sizeof req.message, "%s", text);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
#else
    static_cast<void>(text);
#endif
}

__attribute__((format(printf, 1, 2))) void say(const char* format, ...)
{
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);

    std::printf("%s\n", line);
    std::fflush(stdout);
    if (g_log_file != nullptr) {
        std::fprintf(g_log_file, "%s\n", line);
        std::fflush(g_log_file);
    }
    if (g_log_sock >= 0) {
        const std::string out = std::string(line) + "\n";
        if (send(g_log_sock, out.data(), out.size(), 0) < 0) {
            close(g_log_sock);
            g_log_sock = -1;
        }
    }
}

int connect_to(const char* host, u16 port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1
        || connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

bool file_exists(const std::string& path)
{
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

/// Plain HTTP/1.0 GET of http://host:port/name into `dest`.
bool http_fetch(const char* host, u16 port, const std::string& name, const std::string& dest)
{
    const int fd = connect_to(host, port);
    if (fd < 0) return false;
    const std::string request = "GET /" + name + " HTTP/1.0\r\nHost: " + host + "\r\n\r\n";
    if (send(fd, request.data(), request.size(), 0) < 0) {
        close(fd);
        return false;
    }

    std::string header;
    std::FILE*  out = nullptr;
    bool        ok  = false;
    std::vector<char> buffer(1 << 16);
    usize body = 0;
    for (;;) {
        const ssize_t got = recv(fd, buffer.data(), buffer.size(), 0);
        if (got <= 0) break;
        const char* data = buffer.data();
        usize       size = static_cast<usize>(got);
        if (out == nullptr) {
            header.append(data, size);
            const usize end = header.find("\r\n\r\n");
            if (end == std::string::npos) continue;
            if (header.compare(0, 12, "HTTP/1.0 200") != 0 && header.compare(0, 12, "HTTP/1.1 200") != 0) {
                say("http: %s", header.substr(0, header.find("\r\n")).c_str());
                break;
            }
            out = std::fopen(dest.c_str(), "wb");
            if (out == nullptr) {
                say("http: cannot write %s", dest.c_str());
                break;
            }
            const usize skip = end + 4;
            std::fwrite(header.data() + skip, 1, header.size() - skip, out);
            body += header.size() - skip;
            ok = true;
            continue;
        }
        std::fwrite(data, 1, size, out);
        body += size;
    }
    if (out != nullptr) std::fclose(out);
    close(fd);
    if (ok) say("http: %zu bytes into %s", body, dest.c_str());
    return ok && body > 0;
}

/// The ROM, from a USB drive, the data folder or the development PC.
std::string find_rom(const std::string& game)
{
    const std::string file = game + ".zip";
    const std::vector<std::string> candidates = {
#ifdef __PROSPERO__
        "/mnt/usb0/keisho/" + file,     "/mnt/usb1/keisho/" + file,
        "/mnt/usb0/keisho/roms/" + file, "/mnt/usb1/keisho/roms/" + file,
        "/mnt/ext0/keisho/roms/" + file,
#endif
        std::string(kDataDir) + "/roms/" + file,
    };
    for (const std::string& path : candidates) {
        say("  checking %s", path.c_str());
        if (file_exists(path)) return path;
    }

    const std::string roms = std::string(kDataDir) + "/roms";
    mkdir(kDataDir, 0777);
    mkdir(roms.c_str(), 0777);
    const std::string dest = roms + "/" + file;
    say("ROM not found locally; fetching http://%s:%u/%s", KEISHO_BENCH_HOST, kHttpPort, file.c_str());
    if (http_fetch(KEISHO_BENCH_HOST, kHttpPort, file, dest)) return dest;
    return {};
}

/// Coins and start presses, as osd::Input::scripted_press does for --coin-at.
void scripted_inputs(hw::Inputs& inputs, u32 frame, u32 coin_frame, u8 start1_bit)
{
    constexpr u8  kCoin1 = 0x01;
    constexpr u32 kPulse = 12;
    constexpr u32 kStep  = 42;
    u8 in0 = 0;
    const u32 events[][2] = {
        {0 * kStep, kCoin1}, {1 * kStep, kCoin1}, {2 * kStep, start1_bit},
        {4 * kStep, start1_bit}, {6 * kStep, start1_bit}, {8 * kStep, start1_bit},
    };
    for (const auto& event : events) {
        const u32 begin = coin_frame + event[0];
        if (frame >= begin && frame < begin + kPulse) in0 |= static_cast<u8>(event[1]);
    }
    inputs.in0 = static_cast<u8>(0xff & ~in0);
}

/// Crash report over the log socket and file, async-signal-safe enough for a
/// one-shot report: snprintf into a stack buffer and write(2).
void on_fatal_signal(int sig, siginfo_t* info, void* context)
{
    char line[256];
    unsigned long long rip = 0, rsp = 0;
#if defined(__x86_64__) && defined(__FreeBSD__)
    const auto* uc = static_cast<const ucontext_t*>(context);
    rip = static_cast<unsigned long long>(uc->uc_mcontext.mc_rip);
    rsp = static_cast<unsigned long long>(uc->uc_mcontext.mc_rsp);
#else
    static_cast<void>(context);
#endif
    const int n = std::snprintf(line, sizeof line,
                                "CRASH signal %d at rip=%#llx (on_fatal_signal=%p) fault addr=%p rsp=%#llx\n", sig,
                                rip, reinterpret_cast<void*>(&on_fatal_signal), info != nullptr ? info->si_addr : nullptr,
                                rsp);
    if (n > 0) {
        const auto put = [&](int fd) {
            if (write(fd, line, static_cast<size_t>(n)) < 0) {
                // Nothing more can be done from a signal handler.
            }
        };
        if (g_log_sock >= 0) put(g_log_sock);
        if (g_log_file != nullptr) put(fileno(g_log_file));
        put(2);
    }
    notify("" SM2_BRAND " bench: CRASH (see log)");
    _exit(128 + sig);
}

void install_crash_handlers()
{
    struct sigaction action{};
    action.sa_sigaction = on_fatal_signal;
    action.sa_flags     = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    for (int sig : {SIGSEGV, SIGILL, SIGBUS, SIGFPE, SIGABRT}) {
        sigaction(sig, &action, nullptr);
    }
    std::set_terminate([] {
        const char* what = "unknown";
        try {
            if (const auto e = std::current_exception()) std::rethrow_exception(e);
        } catch (const std::exception& e) {
            what = e.what();
        } catch (...) {
        }
        say("CRASH: uncaught C++ exception: %s", what);
        notify("" SM2_BRAND " bench: uncaught exception");
        _exit(134);
    });
}

double ms_since(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string game   = argc > 1 ? argv[1] : "vstriker";
    const u32         frames = argc > 2 ? static_cast<u32>(std::strtoul(argv[2], nullptr, 10)) : 6900;
    const u32         coin_at = 600;

    mkdir(kDataDir, 0777);
    g_log_file = std::fopen((std::string(kDataDir) + "/bench.log").c_str(), "w");
    g_log_sock = connect_to(KEISHO_BENCH_HOST, kLogPort);
    install_crash_handlers();
    notify("" SM2_BRAND " bench: starting");
    say("keisho-bench: %s, %u frames, %u cores", game.c_str(), frames,
        hw::SoftRenderer::available_cores());

    say("step: parsing the built-in games.xml (%zu bytes)",
        static_cast<usize>(keisho_games_xml_end - keisho_games_xml));
    rom::GameDatabase database;
    // Written out and read back with load(), the path the emulator itself uses:
    // load_from_string() goes through temp_directory_path(), and the PS5 has no
    // /tmp directory.
    const std::string db_path = std::string(kDataDir) + "/games.xml";
    bool db_written = false;
    if (std::FILE* out = std::fopen(db_path.c_str(), "wb")) {
        const usize size = static_cast<usize>(keisho_games_xml_end - keisho_games_xml);
        db_written = std::fwrite(keisho_games_xml, 1, size, out) == size;
        std::fclose(out);
    }
    if (!db_written || !database.load(db_path)) {
        say("FAIL: the built-in games.xml did not parse");
        notify("" SM2_BRAND " bench: games.xml failed");
        return 1;
    }

    say("step: %zu games in the database; looking for the ROM", database.games().size());
    const std::string rom_path = find_rom(game);
    if (rom_path.empty()) {
        say("FAIL: no ROM for %s", game.c_str());
        notify("" SM2_BRAND " bench: ROM not found");
        return 1;
    }
    say("ROM: %s", rom_path.c_str());

    say("step: loading the ROM");
    const auto load_start = Clock::now();
    rom::LoadError error;
    std::optional<rom::LoadResult> loaded = rom::RomLoader::load(database, rom_path, game, &error);
    if (!loaded.has_value()) {
        say("FAIL: load: %s", error.message.c_str());
        notify("" SM2_BRAND " bench: ROM load failed");
        return 1;
    }
    const u8 start1_bit = loaded->game.start1_bit;
    std::unique_ptr<hw::Machine> machine = hw::create_machine(loaded->game, std::move(loaded->roms));
    hw::Model2MachineBase* m2 = machine ? machine->as_model2() : nullptr;
    // Model 3 has no software renderer here (its Real3D is a GPU backend), so the
    // bench runs the core only: run_frame() (PPC, DSPs, sound), no compose. That
    // is exactly the CPU-side cost we want to measure, apart from the GPU.
    const bool is_m3 = machine != nullptr && machine->as_model3() != nullptr;
    if (m2 == nullptr && !is_m3) {
        say("FAIL: no machine for %s", game.c_str());
        notify("" SM2_BRAND " bench: machine failed");
        return 1;
    }
    say("step: machine built; reset");
    machine->reset();
    say("loaded in %.0f ms", ms_since(load_start));
    say("step: starting the software renderer");

    hw::SoftRenderer       renderer;
    hw::AsyncSoftRenderer  async(renderer);
    std::vector<u32>       frame_pixels(496u * 384u);

    // 57.5245 Hz: the period every frame has to beat.
    const double kFrameMs  = 1000.0 / 57.5245;
    const u32    kWindow   = 575;  // ten emulated seconds
    double window_emu = 0.0, window_wait = 0.0, total_emu = 0.0, total_wait = 0.0;
    double worst = 0.0;
    // Per-core split: the i960, the geometry coprocessor and the sound board.
    // Reading the clock per slice costs something, so only every other ten-second
    // window is profiled; the others give the clean speed.
    machine->set_core_profiling(false);
    double win_i960 = 0.0, win_copro = 0.0, win_sound = 0.0;
    double tot_i960 = 0.0, tot_copro = 0.0, tot_sound = 0.0;
    u32    clean_frames_skipped = 0;  // frames in profiled windows
#ifdef __PROSPERO__
    constexpr bool kCoreSplit = false;
#else
    constexpr bool kCoreSplit = true;
#endif
    say("step: running");
    const auto run_start    = Clock::now();
    auto       window_start = Clock::now();

    for (u32 frame = 0; frame < frames; ++frame) {
        const auto frame_start = Clock::now();
        scripted_inputs(machine->inputs(), frame, coin_at, start1_bit);
        machine->run_frame();
        const double emu_ms = ms_since(frame_start);
        win_i960  += static_cast<double>(machine->i960_stage_nanoseconds()) / 1e6;
        win_copro += static_cast<double>(machine->copro_stage_nanoseconds()) / 1e6;
        win_sound += static_cast<double>(machine->sound_stage_nanoseconds()) / 1e6;

        double wait_ms = 0.0;
        if (m2 != nullptr) {
            const auto wait_start = Clock::now();
            async.wait();
            wait_ms = ms_since(wait_start);
            if (m2->palette_dirty()) {
                m2->video().refresh_pens();
                m2->clear_palette_dirty();
            }
            m2->video().prepare_compose();
            async.begin(*m2, frame_pixels, true);
        }

        window_emu += emu_ms;
        window_wait += wait_ms;
        worst = std::max(worst, emu_ms + wait_ms);

        if ((frame + 1) % kWindow == 0) {
            // On a PS5 reading the clock is a system call, and the per-slice
            // reads add some 14 ms a frame, so the split is only taken elsewhere.
            const bool profiled = kCoreSplit && ((frame + 1) / kWindow) % 2 == 0;
            const double wall = ms_since(window_start);
            if (profiled) {
                say("frames %5u-%5u: %.2fx real time [profiled] | per frame: emu %.2f ms (cpu %.2f, "
                    "copro %.2f, sound %.2f), render wait %.2f ms",
                    frame + 1 - kWindow, frame, kWindow * kFrameMs / wall, window_emu / kWindow,
                    win_i960 / kWindow, win_copro / kWindow, win_sound / kWindow,
                    window_wait / kWindow);
            } else {
                say("frames %5u-%5u: %.2fx real time | per frame: emu %.2f ms, render wait %.2f ms, "
                    "budget %.2f ms",
                    frame + 1 - kWindow, frame, kWindow * kFrameMs / wall, window_emu / kWindow,
                    window_wait / kWindow, kFrameMs);
            }
            // The next window is profiled when this one was not.
            machine->set_core_profiling(kCoreSplit && !profiled);
            if (profiled) clean_frames_skipped += kWindow;
            tot_i960 += win_i960;
            tot_copro += win_copro;
            tot_sound += win_sound;
            win_i960 = win_copro = win_sound = 0.0;
            total_emu += window_emu;
            total_wait += window_wait;
            window_emu = window_wait = 0.0;
            window_start = Clock::now();
        }
    }
    if (m2 != nullptr) {
        async.wait();
        async.forget_machine();
    }

    const double wall  = ms_since(run_start);
    const double speed = frames * kFrameMs / wall;
    say("RESULT %s: %.2fx real time over %u frames (%.1f s emulated in %.1f s); "
        "mean emu %.2f ms (cpu %.2f, copro %.2f, sound %.2f), mean render wait %.2f ms, "
        "worst frame %.2f ms, budget %.2f ms",
        game.c_str(), speed, frames, frames * kFrameMs / 1000.0, wall / 1000.0,
        total_emu / frames, tot_i960 / std::max<u32>(clean_frames_skipped, 1),
        tot_copro / std::max<u32>(clean_frames_skipped, 1),
        tot_sound / std::max<u32>(clean_frames_skipped, 1),
        total_wait / frames, worst, kFrameMs);

    char text[256];
    std::snprintf(text, sizeof text, "Keisho bench %s: %.2fx tempo real", game.c_str(), speed);
    notify(text);

    if (g_log_sock >= 0) close(g_log_sock);
    if (g_log_file != nullptr) std::fclose(g_log_file);
    return 0;
}
