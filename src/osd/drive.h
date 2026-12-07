// SPDX-License-Identifier: GPL-3.0-or-later
//
// Reads a folder of a Google Drive and brings its files to a local folder.
//
// This only ever reads the Drive (the access granted is drive.readonly) and
// only ever adds or replaces local files: nothing is deleted on either side
// and nothing is sent to the Drive.
//
// The access comes from a token file made on a computer by
// ps5/drive/authorize.py, since a console has no browser to sign in with.

#pragma once

#include "core/types.h"
#include "osd/http.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sm2::osd {

class Drive {
public:
    /// A file of the Drive folder, and how the local copy stands.
    struct Entry {
        enum class State {
            Missing,    ///< Not in the local folder.
            Different,  ///< There, with another size.
            Present,    ///< There, with the same size.
        };
        std::string id;
        std::string path;  ///< Relative to the folder, '/' between parts.
        u64         size  = 0;
        State       state = State::Missing;
    };

    /// `token_file` is what authorize.py wrote. `folder` names the Drive
    /// folder: its name, its id, or the link the Drive gives for it.
    /// `local_root` is where its files go, keeping the folder's own layout.
    void configure(std::string token_file, std::string folder, std::string local_root);

    /// Whether there is a token file to try with.
    [[nodiscard]] bool has_token() const;

    /// Lists the folder, subfolders included, and compares it with the local
    /// one. Blocking: for a worker thread. `cancel`, when given, ends it early.
    [[nodiscard]] bool list(std::vector<Entry>* out, std::string* error,
                            const std::atomic<bool>* cancel = nullptr);

    /// Downloads one entry into the local folder, resuming a partial file.
    /// Blocking. `progress` may cancel by returning false.
    [[nodiscard]] bool fetch(const Entry& entry, std::string* error, const http::Progress& progress = {});

    /// Where `entry` is, or would be, in the local folder.
    [[nodiscard]] std::string local_path(const Entry& entry) const;

private:
    [[nodiscard]] bool access_token(std::string* token, std::string* error);
    [[nodiscard]] bool api_get(const std::string& url, std::string* body, std::string* error,
                               const std::atomic<bool>* cancel);
    [[nodiscard]] bool find_folder(std::string* id, std::string* error, const std::atomic<bool>* cancel);

    std::string m_token_file;
    std::string m_folder;
    std::string m_local_root;

    std::string m_access_token;
    s64         m_access_expires = 0;  ///< Seconds on the steady clock.
};

/// The library sync: the Drive folder seen as games, listed and downloaded on
/// a thread of its own while the interface shows how it goes.
///
/// A game is an archive (.zip or .7z) and, where it has one, the folder of
/// disc images (.chd) of the same name, inside the root or a system's folder:
///
///     daytona.zip                 a Model 1, 2 or 3 game
///     naomi/ggxx.zip              a Naomi game ...
///     naomi/ggxx/gdl-0011.chd     ... and its disc
///
/// Everything else in the Drive folder is left where it is: pictures, videos
/// and manuals are not used, and the boards' saved memories (.nvmem, .eeprom)
/// would overwrite what this device has saved.
class DriveSync {
public:
    struct Game {
        std::string               system;  ///< The system's folder; empty for the root.
        std::string               name;
        u64                       size    = 0;  ///< All its files.
        u64                       missing = 0;  ///< Bytes of the files not here as the Drive has them.
        std::vector<Drive::Entry> files;
    };

    enum class Phase {
        Idle,
        Listing,
        Listed,
        Downloading,
        Done,    ///< A download ended; the list is current.
        Failed,
    };

    struct Status {
        Phase       phase = Phase::Idle;
        std::string error;
        std::string current;          ///< The game being downloaded.
        usize       games_done  = 0;
        usize       games_total = 0;
        u64         bytes_done  = 0;
        u64         bytes_total = 0;
        u64         generation  = 0;  ///< Changes whenever games() would answer differently.
    };

    DriveSync() = default;
    ~DriveSync();
    DriveSync(const DriveSync&)            = delete;
    DriveSync& operator=(const DriveSync&) = delete;

    void configure(std::string token_file, std::string folder, std::string local_root);
    /// Names another Drive folder, keeping the rest; forgets the last listing.
    void set_folder(const std::string& folder);

    /// Whether this build can reach a Drive and one was named.
    [[nodiscard]] bool supported() const;
    [[nodiscard]] bool has_token() const;
    /// The folder in use: the one named, or else the one in the token file.
    [[nodiscard]] const std::string& folder() const { return m_used; }

    /// Lists the Drive folder again. Ignored while busy.
    void refresh();
    /// Downloads what is missing of the games at these positions of games().
    /// Ignored while busy.
    void download(std::vector<usize> picks);
    /// Ends a listing or a download; a file in progress is resumed next time.
    void stop();

    [[nodiscard]] Status            status() const;
    [[nodiscard]] std::vector<Game> games() const;
    /// True once after a download brought something: the caller should look
    /// at the ROM folders again.
    [[nodiscard]] bool take_library_changed();

private:
    void run_list();
    void run_download(std::vector<usize> picks);
    void join();

    Drive       m_drive;
    std::string m_token_file;
    std::string m_local_root;
    std::string m_folder;
    std::string m_used;
    bool        m_configured = false;

    mutable std::mutex m_mutex;
    Status             m_status;
    std::vector<Game>  m_games;
    bool               m_library_changed = false;

    std::thread       m_worker;
    std::atomic<bool> m_stop{false};
};

}  // namespace sm2::osd
