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

#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sm2::osd {

/// Updates Keisho in place from a release channel.
///
/// A channel is a fixed place on the release server holding a manifest, its
/// signature and the files the manifest names:
///
///     <base url>/channel-<channel>/manifest-<platform>.json
///     <base url>/channel-<channel>/manifest-<platform>.json.sig
///     <base url>/channel-<channel>/<archive>
///
/// The manifest lists every file of an installation with its size and
/// SHA-512, names the one zip archive that holds them all, and is signed (Ed25519) with a key whose public half is built in:
/// nothing is installed that the holder of that key did not publish, whatever
/// the server or the network in between says. release/ writes and signs
/// a channel.
///
/// check() compares the manifest with what is installed; install() downloads
/// the archive, takes out of it what differs, beside its destination,
/// verifies each file against the manifest, and only then swaps the files in, keeping the replaced executable as "<name>.prev" to go back to.
/// The new executable runs from the next start. Nothing is installed without install() being
/// called: checking never changes a file.
///
/// Threading: check() and install() return at once and work on a thread of
/// their own; status() is safe from any thread.
class Updater {
public:
    using PublicKey = std::array<u8, 32>;

    struct Settings {
        std::string base_url;     ///< No trailing slash.
        std::string channel;      ///< "stable", "experimental" or "dev".
        std::string platform;     ///< As in the manifest's name, e.g. "ps5".
        std::string build;        ///< The running build's identifier.
        std::string install_dir;  ///< Where the manifest's paths are rooted.
        std::string executable;   ///< The manifest path of the running program.
        PublicKey   public_key = kReleaseKey;
    };

    enum class State {
        Idle,          ///< Nothing asked yet.
        Checking,
        UpToDate,
        Available,     ///< The channel differs from what is installed.
        Installing,
        Installed,     ///< Swapped in; takes effect at the next start.
        Failed,        ///< See Status::error.
    };

    struct Status {
        State       state = State::Idle;
        std::string version;   ///< The channel's version, once checked.
        std::string build;     ///< The channel's build identifier.
        std::string date;
        std::string notes;
        std::string error;
        u64         bytes_done  = 0;  ///< While installing.
        u64         bytes_total = 0;
        size_t      files       = 0;  ///< Files that differ from the channel.
    };

    Updater() = default;
    ~Updater();
    Updater(const Updater&)            = delete;
    Updater& operator=(const Updater&) = delete;

    /// Sets where to look and what is installed. Stops any work in progress
    /// and forgets the last check when the channel or the server changed.
    void configure(Settings settings);

    /// Looks at another channel from now on; forgets the last check.
    void set_channel(const std::string& channel);
    [[nodiscard]] const std::string& channel() const { return m_settings.channel; }

    /// Whether this build can update itself: a platform, a build identifier
    /// and an install folder are all known.
    [[nodiscard]] bool supported() const;

    void check();
    /// Installs what the last check found; does nothing unless it found some.
    void install();
    /// Stops a check or an installation in progress and waits for it.
    void stop();

    [[nodiscard]] Status status() const;

    /// Whether an executable replaced by an earlier update is still kept.
    [[nodiscard]] bool has_previous() const;
    /// Puts the kept executable back (and keeps the current one in its place,
    /// so this undoes itself). Takes effect at the next start.
    [[nodiscard]] bool restore_previous(std::string* error);

    /// The identifier of the running build (`git describe` when it was
    /// compiled), which a channel's manifest is compared with.
    [[nodiscard]] static const char* running_build();

    /// The key releases are signed with.
    static const PublicKey kReleaseKey;

private:
    struct File {
        std::string path;
        std::string asset;
        std::string sha512;
        u64         size = 0;
    };

    /// The zip a release is published as. A manifest from before releases
    /// were archives names none, and each file's own asset is fetched.
    struct Archive {
        std::string asset;
        std::string sha512;
        std::string root;  ///< What every path starts with inside the zip.
        u64         size = 0;
    };

    void run_check();
    [[nodiscard]] bool stage_from_archive(const Archive& archive, const std::vector<File>& pending);
    [[nodiscard]] bool stage_from_assets(const std::vector<File>& pending);
    void run_install();
    void set_state(State state);
    void fail(const std::string& error);
    [[nodiscard]] std::string channel_url(const std::string& name) const;
    [[nodiscard]] bool differs(const File& file) const;

    mutable std::mutex m_mutex;     ///< Guards m_status, m_pending and m_archive.
    Settings           m_settings;  ///< Written only while no worker runs.
    Status             m_status;
    std::vector<File>  m_pending;   ///< What the last check found to differ.
    Archive            m_archive;   ///< The release's zip, as the last check read it.
    std::thread        m_worker;
    std::atomic<bool>  m_stop{false};
};

}  // namespace sm2::osd
