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
// See ps5_platform.h.

#include "osd/ps5_platform.h"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <sys/types.h>
#include <unistd.h>

#if defined(SM2_PS5_TITLE)
#  include <arpa/inet.h>
#  include <fcntl.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#endif

namespace sm2::osd {
namespace {

std::string g_install_dir;
std::string g_default_rom_dir;
bool        g_roms_baked = false;
std::string g_report;

void note(const std::string& line)
{
    g_report += line;
    g_report += '\n';
}

/// Whether a file can be created under `dir`: the test that tells the
/// ShadowMountPlus folder install (where /data is mounted into the sandbox)
/// from the package install (where it is not, and the app is confined).
[[nodiscard]] bool dir_writable(const std::filesystem::path& dir)
{
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    const std::filesystem::path probe = dir / ".keisho_write_test";
    std::FILE* f = std::fopen(probe.c_str(), "wb");
    if (f == nullptr) {
        return false;
    }
    std::fclose(f);
    std::filesystem::remove(probe, error);
    return true;
}

[[nodiscard]] bool has_games_xml(const std::filesystem::path& dir)
{
    std::error_code error;
    return std::filesystem::is_regular_file(dir / "games.xml", error);
}

#if defined(SM2_PS5_TITLE)
// JIT on a PS5 title needs the process to be root; signing/authid does not grant
// it. Heavy homebrew (e.g. PS5SX2) asks the jailbreak to elevate at runtime. We
// replicate that: a jailbreak "Hijacker" service on 127.0.0.1:9028/9069, then
// the etaHEN marker file. The JIT's own executable_works() probe is the real
// confirmation; this only makes the privilege available.
struct HijackerCommand {
    std::int32_t magic;
    std::int32_t cmd;
    std::int32_t pid;
    std::int32_t ret;
    char         msg1[0x500];
    char         msg2[0x500];
};

[[nodiscard]] bool elevate_via_port(int port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }
    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(static_cast<std::uint16_t>(port));
    addr.sin_addr.s_addr = htonl(0x7F000001u);
    bool ok = false;
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        HijackerCommand cmd{};
        cmd.magic = static_cast<std::int32_t>(0xDEADBEEF);
        cmd.cmd   = 5;  // JAILBREAK
        cmd.pid   = getpid();
        cmd.ret   = -1337;
        if (send(fd, &cmd, sizeof(cmd), 0) == static_cast<ssize_t>(sizeof(cmd))) {
            std::size_t got = 0;
            char*       p   = reinterpret_cast<char*>(&cmd);
            while (got < sizeof(cmd)) {
                const ssize_t n = recv(fd, p + got, sizeof(cmd) - got, 0);
                if (n <= 0) break;
                got += static_cast<std::size_t>(n);
            }
            ok = got == sizeof(cmd) && (cmd.ret == 0 || cmd.ret == -1337);
        }
    }
    close(fd);
    return ok;
}

[[nodiscard]] bool elevate_via_etahen(int consume_ms, int grace_ms)
{
    const char* staged = "/download0/etahen_jailbreak.tmp";
    const char* req    = "/download0/etahen_jailbreak";
    unlink(staged);
    unlink(req);
    const int fd = open(staged, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) {
        return false;
    }
    char      body[64];
    const int len = std::snprintf(body, sizeof body, "{\"PID\":%d}\n", getpid());
    if (len > 0) {
        static_cast<void>(write(fd, body, static_cast<std::size_t>(len)));
    }
    fsync(fd);
    close(fd);
    if (rename(staged, req) != 0) {
        unlink(staged);
        return false;
    }
    bool taken  = false;
    int  waited = 0;
    while (waited < consume_ms) {
        if (geteuid() == 0) return true;
        if (access(req, F_OK) == -1 && errno == ENOENT) { taken = true; break; }
        usleep(16667);
        waited += 17;
    }
    if (!taken) {
        unlink(req);
        return false;
    }
    waited = 0;
    while (waited < grace_ms) {
        if (geteuid() == 0) return true;
        usleep(16667);
        waited += 17;
    }
    return false;
}

// The Lapy owned-root daemon's request marker, as PS5SX2 writes it. A plain
// O_EXCL file (no staging rename); the daemon consumes it by deleting it, then
// swaps this process's credentials. Polled faster than etaHEN's.
[[nodiscard]] bool elevate_via_lapy(int consume_ms, int grace_ms)
{
    const char* req = "/download0/elevate_proc";
    unlink(req);
    const int fd = open(req, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        return false;
    }
    char      body[64];
    const int len = std::snprintf(body, sizeof body, "{\"PID\":%d}\n", getpid());
    if (len > 0) {
        static_cast<void>(write(fd, body, static_cast<std::size_t>(len)));
    }
    fsync(fd);
    close(fd);
    bool taken  = false;
    int  waited = 0;
    while (waited < consume_ms) {
        if (geteuid() == 0) return true;
        if (access(req, F_OK) == -1 && errno == ENOENT) { taken = true; break; }
        usleep(50000);
        waited += 50;
    }
    if (!taken) {
        unlink(req);
        return false;
    }
    waited = 0;
    while (waited < grace_ms) {
        if (geteuid() == 0) return true;
        usleep(50000);
        waited += 50;
    }
    return false;
}

// Ask the jailbreak to make this process root, so the JIT can map executable
// memory. Runs before any other thread (ps5_prepare_environment is main()'s
// first call): the owned-root daemons reject a multi-threaded target. Best
// effort; the JIT's executable_works() probe is what actually decides.
//
// A resident daemon must be watching for the request, so it has to be in the
// console's autoload (the PS5SX2 Helper, a Lapy daemon, or etaHEN). None of
// these is loaded by a bare kstuff + manager boot, which is why a cold boot
// stays unprivileged until one is added. The order mirrors PS5SX2: the marker
// files first (one of the resident helpers answers), the command ports last.
void ps5_elevate()
{
    if (geteuid() == 0) {
        note("ps5: already root (uid 0); JIT available");
        return;
    }
    // A private ucred first, as PS5SX2 does, so the daemon's swap sticks.
    static_cast<void>(seteuid(geteuid()));

    if (elevate_via_etahen(1500, 4000)) {
        note("ps5: elevation via etaHEN/helper marker");
    }
    if (geteuid() != 0 && elevate_via_lapy(2500, 4000)) {
        note("ps5: elevation via Lapy marker");
    }
    if (geteuid() != 0) {
        for (const int port : {9028, 9069}) {
            const bool replied = elevate_via_port(port);
            if (replied || geteuid() == 0) {
                note("ps5: elevation port " + std::to_string(port)
                     + (geteuid() == 0 ? ": root" : (replied ? ": replied, not root" : "")));
            }
            if (geteuid() == 0) break;
        }
    }
    note("ps5: uid after elevation attempts: " + std::to_string(geteuid()));
}
#endif  // SM2_PS5_TITLE

}  // namespace

std::string ps5_title_dir()
{
    std::vector<std::string> candidates = {"/data/homebrew/PPSA99640"};
    for (int usb = 0; usb < 8; ++usb) {
        candidates.push_back("/mnt/usb" + std::to_string(usb) + "/homebrew/PPSA99640");
    }
    for (const std::string& dir : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::path(dir) / "eboot.bin", ec)) return dir;
    }
    return {};
}

void ps5_prepare_environment(const char* argv0)
{
#if defined(SM2_PS5_TITLE)
    // Before anything: ask the jailbreak to elevate us, so the Model 3 PowerPC
    // JIT can map executable memory. Harmless when it cannot (interpreter stays).
    ps5_elevate();
#endif
    // Where writable data goes. Installed as a ShadowMountPlus folder, /data
    // is mounted into the sandbox and holds config, saves and ROMs. Installed
    // as a package the title is confined, /data is not there, and it keeps its
    // writable data in /download0, which the system gives every app. config.cpp
    // appends "keisho" to these, so config lands at <root>/keisho/keisho.ini.
    const char* data_root = dir_writable("/data") ? "/data" : "/download0";
    setenv("XDG_CONFIG_HOME", data_root, 1);
    setenv("XDG_DATA_HOME", data_root, 1);
    if (std::getenv("HOME") == nullptr) {
        setenv("HOME", data_root, 1);
    }
    note(std::string("ps5: writable data root '") + data_root + "'");
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(data_root) / "keisho" / "roms", error);

    // games.xml and lang/ sit beside eboot.elf. The loader's argv[0] is not
    // guaranteed, so also try the usual homebrew folders.
    char cwd[1024] = {};
    note(std::string("ps5: argv[0] '") + (argv0 != nullptr ? argv0 : "(null)") + "', cwd '"
         + (getcwd(cwd, sizeof(cwd) - 1) != nullptr ? cwd : "?") + "'");

    std::vector<std::filesystem::path> candidates;
    if (argv0 != nullptr && argv0[0] == '/') {
        candidates.emplace_back(std::filesystem::path(argv0).parent_path());
    }
#if defined(SM2_PS5_TITLE)
    // A native title: the folder it was installed from is mounted at /app0.
    candidates.emplace_back("/app0");
    // The folder install by its real path: /app0 does not always show it, and
    // it is where an update puts a new games.xml.
    if (const std::string title = ps5_title_dir(); !title.empty()) {
        candidates.emplace_back(title);
    }
#endif
    candidates.emplace_back("/data/homebrew/Keisho");
    for (int usb = 0; usb < 8; ++usb) {
        candidates.emplace_back("/mnt/usb" + std::to_string(usb) + "/homebrew/Keisho");
    }
    candidates.emplace_back(kPs5DataDir);

    for (const std::filesystem::path& dir : candidates) {
        const bool found = has_games_xml(dir);
        note("ps5: games.xml in '" + dir.string() + "': " + (found ? "yes" : "no"));
        if (found) {
            // chdir is best effort: a native title cannot chdir (EPERM), and
            // games.xml, lang and roms are read by absolute path anyway. The
            // path detection below must not hang on it, or the packed roms are
            // never found on the console.
            if (chdir(dir.c_str()) != 0) {
                note("ps5: chdir failed, errno " + std::to_string(errno));
            } else {
                note("ps5: working directory now '" + dir.string() + "'");
            }
            g_install_dir = dir.string();
            // The default ROM folder: the writable /data/keisho/roms when the
            // folder install has /data, else the roms packed beside games.xml
            // (/app0/roms), which the package carries and the app only reads.
            if (std::string(data_root) == "/data") {
                g_default_rom_dir = kPs5RomDir;
            } else if (std::filesystem::is_directory(dir / "roms", error)) {
                // ROMs packed in the package: a fixed, read-only location the
                // app neither browses nor lets the user change.
                g_default_rom_dir = (dir / "roms").string();
                g_roms_baked      = true;
            }
            note("ps5: default ROM folder '" + g_default_rom_dir + "'");
            return;
        }
    }
    note("ps5: games.xml not found in any homebrew folder");
}

const std::string& ps5_install_dir()
{
    return g_install_dir;
}

const std::string& ps5_default_rom_dir()
{
    return g_default_rom_dir;
}

bool ps5_roms_baked()
{
    return g_roms_baked;
}

const std::string& ps5_environment_report()
{
    return g_report;
}

}  // namespace sm2::osd

#if defined(SM2_PS5_TITLE)
extern "C" {
int sceSystemServiceLoadExec(const char* path, const char* const* argv);
int sceKernelUsleep(unsigned int microseconds);

// SDL's GTK probe (core/unix/SDL_gtk.c) asks for these. The payload SDK's
// headers declare them, but no module a native title loads exports them, so
// answer as SDL's own fallback does: not available.
int getresuid(uid_t* ruid, uid_t* euid, uid_t* suid)
{
    static_cast<void>(ruid);
    static_cast<void>(euid);
    static_cast<void>(suid);
    errno = ENOSYS;
    return -1;
}

int getresgid(gid_t* rgid, gid_t* egid, gid_t* sgid)
{
    static_cast<void>(rgid);
    static_cast<void>(egid);
    static_cast<void>(sgid);
    errno = ENOSYS;
    return -1;
}

// vfork and pathconf: imported by SDL's process API and libc++, exported only
// by libkernel_sys, which a title does not load, and absent from the platform
// layer (whose ps5_fork and ps5_setsid ps5/title/link-title.sh binds), so a
// call would jump to address 0. Neither has a meaning in a console title.
pid_t vfork(void)
{
    errno = ENOSYS;
    return -1;
}

long pathconf(const char* path, int name)
{
    static_cast<void>(path);
    static_cast<void>(name);
    errno = ENOSYS;
    return -1;
}

// What the Flycast core refers to and the console's libc does not have: the
// per-thread locale its log formatting sets, the pseudo-terminal of its serial
// port, and the interface names of its UPnP discovery. None is used by the
// arcade boards; each answers as a system without the feature would.
locale_t uselocale(locale_t locale)
{
    static_cast<void>(locale);
    return nullptr;
}

int grantpt(int fd)
{
    static_cast<void>(fd);
    errno = ENOSYS;
    return -1;
}

int unlockpt(int fd)
{
    static_cast<void>(fd);
    errno = ENOSYS;
    return -1;
}

char* ptsname(int fd)
{
    static_cast<void>(fd);
    errno = ENOSYS;
    return nullptr;
}

unsigned int if_nametoindex(const char* name)
{
    static_cast<void>(name);
    errno = ENXIO;
    return 0;
}

char* if_indextoname(unsigned int index, char* name)
{
    static_cast<void>(index);
    static_cast<void>(name);
    errno = ENXIO;
    return nullptr;
}

// The title CRT (PS5_Vulkan's app_crt.cpp) calls this when main returns.
// exit() and returning from _start both kill a title, and the console then
// reports a crash; a title ends by asking the shell to close it, which happens
// asynchronously, so this waits and never returns.
void catchReturnFromMain(int status)
{
    static_cast<void>(status);
    std::fflush(nullptr);
    static_cast<void>(sceSystemServiceLoadExec("exit", nullptr));
    for (;;) {
        sceKernelUsleep(100000);
    }
}
}
#endif
