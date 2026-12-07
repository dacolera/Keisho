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
#include <string>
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

}  // namespace sm2::osd
