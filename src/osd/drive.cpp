// SPDX-License-Identifier: GPL-3.0-or-later

#include "osd/drive.h"

#include "core/json.h"
#include "core/log.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace sm2::osd {
namespace {

constexpr const char* kTokenUrl = "https://oauth2.googleapis.com/token";
constexpr const char* kFilesUrl = "https://www.googleapis.com/drive/v3/files";
constexpr const char* kFolderType = "application/vnd.google-apps.folder";

[[nodiscard]] s64 now_seconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

[[nodiscard]] std::string url_encoded(std::string_view text)
{
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'
            || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

/// `text` as a string literal of a Drive search query.
[[nodiscard]] std::string query_quoted(std::string_view text)
{
    std::string out = "'";
    for (const char c : text) {
        if (c == '\'' || c == '\\') out += '\\';
        out += c;
    }
    return out + "'";
}

/// The Drive reports sizes as decimal strings.
[[nodiscard]] u64 size_of(const json::Value& value)
{
    const std::string text = value.string_or();
    u64               size = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return 0;
        size = size * 10 + static_cast<u64>(c - '0');
    }
    return text.empty() ? value.u64_or() : size;
}

/// A name that is safe as one part of a local path.
[[nodiscard]] bool safe_name(const std::string& name)
{
    if (name.empty() || name == "." || name == "..") return false;
    for (const char c : name) {
        if (c == '/' || c == '\\' || c == '\0') return false;
    }
    return true;
}

/// What the Drive said went wrong, for a message a person reads.
[[nodiscard]] std::string api_error(const http::Result& result, const std::string& body)
{
    json::Value reply;
    if (json::parse(body, &reply)) {
        // The token endpoint and the API shape their errors differently.
        std::string text = reply["error_description"].string_or();
        if (text.empty()) text = reply["error"]["message"].string_or();
        if (text.empty()) text = reply["error"].string_or();
        if (!text.empty()) return text;
    }
    if (!result.error.empty()) return result.error;
    return "HTTP " + std::to_string(result.status);
}

}  // namespace

void Drive::configure(std::string token_file, std::string folder, std::string local_root)
{
    if (token_file != m_token_file) {
        m_access_token.clear();
        m_access_expires = 0;
    }
    m_token_file = std::move(token_file);
    m_folder     = std::move(folder);
    m_local_root = std::move(local_root);
}

bool Drive::has_token() const
{
    std::error_code error;
    return !m_token_file.empty() && std::filesystem::is_regular_file(m_token_file, error) && !error;
}

std::string Drive::local_path(const Entry& entry) const
{
    return (std::filesystem::path(m_local_root) / std::filesystem::path(entry.path)).string();
}

bool Drive::access_token(std::string* token, std::string* error)
{
    if (!m_access_token.empty() && now_seconds() < m_access_expires) {
        *token = m_access_token;
        return true;
    }
    std::ifstream file(m_token_file);
    if (!file) {
        *error = "the Drive was not authorised on this device: there is no " + m_token_file;
        return false;
    }
    std::stringstream text;
    text << file.rdbuf();
    json::Value saved;
    if (!json::parse(text.str(), &saved) || saved["refresh_token"].string_or().empty()) {
        *error = m_token_file + " is not a token file written by authorize.py";
        return false;
    }

    const std::string payload = "grant_type=refresh_token&client_id=" + url_encoded(saved["client_id"].string_or())
                                + "&client_secret=" + url_encoded(saved["client_secret"].string_or())
                                + "&refresh_token=" + url_encoded(saved["refresh_token"].string_or());
    std::string        body;
    const http::Result result = http::post(kTokenUrl, payload, &body);
    json::Value        reply;
    if (!result.ok && result.status == 0) {
        // No answer at all is the network's doing, not the authorisation's.
        *error = "could not reach Google to renew the authorisation (" + result.error + ")";
        return false;
    }
    if (!result.ok || !json::parse(body, &reply) || reply["access_token"].string_or().empty()) {
        // An expired or withdrawn authorisation ends here: it has to be made
        // again on a computer.
        *error = "the Drive refused the saved authorisation (" + api_error(result, body)
                 + "); run authorize.py again and send the new file";
        return false;
    }
    m_access_token   = reply["access_token"].string_or();
    // Renewed a minute early, so that a call never starts with a dying token.
    m_access_expires = now_seconds() + static_cast<s64>(reply["expires_in"].u64_or(3600)) - 60;
    *token           = m_access_token;
    return true;
}

bool Drive::api_get(const std::string& url, std::string* body, std::string* error, const std::atomic<bool>* cancel)
{
    std::string token;
    if (!access_token(&token, error)) return false;
    http::Options options;
    options.headers.push_back("Authorization: Bearer " + token);
    options.timeout_seconds = 60;
    options.cancel          = cancel;
    const http::Result result = http::get(url, body, options);
    if (!result.ok) {
        *error = "the Drive did not answer the listing: " + api_error(result, *body);
        return false;
    }
    return true;
}

bool Drive::find_folder(std::string* id, std::string* error, const std::atomic<bool>* cancel)
{
    // The link the Drive gives for a folder carries its id.
    if (const auto at = m_folder.find("/folders/"); at != std::string::npos) {
        const auto begin = at + 9;
        const auto end   = m_folder.find_first_of("?/#", begin);
        *id              = m_folder.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        return !id->empty();
    }
    const std::string query = "name = " + query_quoted(m_folder) + " and mimeType = " + query_quoted(kFolderType)
                              + " and trashed = false";
    std::string body;
    if (!api_get(std::string(kFilesUrl) + "?fields=" + url_encoded("files(id,name)") + "&q=" + url_encoded(query), &body,
                 error, cancel)) {
        return false;
    }
    json::Value reply;
    if (!json::parse(body, &reply)) {
        *error = "the Drive's answer could not be read";
        return false;
    }
    const auto& found = reply["files"].items();
    if (found.size() == 1) {
        *id = found[0]["id"].string_or();
        return true;
    }
    if (found.empty()) {
        // A name that is not a folder may be a folder's id.
        *id = m_folder;
        std::string probe;
        std::string ignored;
        if (!m_folder.empty() && m_folder.find(' ') == std::string::npos
            && api_get(std::string(kFilesUrl) + "/" + url_encoded(m_folder) + "?fields=id", &probe, &ignored, cancel)) {
            return true;
        }
        *error = "the Drive has no folder named '" + m_folder + "'";
        return false;
    }
    *error = "the Drive has " + std::to_string(found.size()) + " folders named '" + m_folder
             + "'; set the folder's link instead of its name";
    return false;
}

bool Drive::list(std::vector<Entry>* out, std::string* error, const std::atomic<bool>* cancel)
{
    out->clear();
    std::string root;
    if (!find_folder(&root, error, cancel)) return false;

    struct Folder {
        std::string id;
        std::string path;  ///< Relative, empty for the root, else ending in '/'.
    };
    std::deque<Folder> pending{{root, {}}};
    const std::string  fields = url_encoded("nextPageToken,files(id,name,mimeType,size)");
    while (!pending.empty()) {
        const Folder folder = pending.front();
        pending.pop_front();
        std::string page;
        do {
            if (cancel != nullptr && cancel->load()) {
                *error = "cancelled";
                return false;
            }
            std::string url = std::string(kFilesUrl) + "?pageSize=1000&orderBy=name&fields=" + fields + "&q="
                              + url_encoded(query_quoted(folder.id) + " in parents and trashed = false");
            if (!page.empty()) url += "&pageToken=" + url_encoded(page);
            std::string body;
            if (!api_get(url, &body, error, cancel)) return false;
            json::Value reply;
            if (!json::parse(body, &reply)) {
                *error = "the Drive's answer could not be read";
                return false;
            }
            for (const json::Value& file : reply["files"].items()) {
                const std::string name = file["name"].string_or();
                const std::string type = file["mimeType"].string_or();
                if (!safe_name(name)) {
                    SM2_WARN("drive: '%s' cannot be a local file name and is left out", name.c_str());
                    continue;
                }
                if (type == kFolderType) {
                    pending.push_back({file["id"].string_or(), folder.path + name + "/"});
                    continue;
                }
                // Documents the Drive keeps in its own formats have no bytes
                // to download, and neither have shortcuts.
                if (type.rfind("application/vnd.google-apps.", 0) == 0) continue;
                Entry entry;
                entry.id   = file["id"].string_or();
                entry.path = folder.path + name;
                entry.size = size_of(file["size"]);
                std::error_code   ec;
                const std::string local = local_path(entry);
                if (std::filesystem::is_regular_file(local, ec) && !ec) {
                    const auto size = std::filesystem::file_size(local, ec);
                    entry.state     = !ec && size == entry.size ? Entry::State::Present : Entry::State::Different;
                }
                out->push_back(std::move(entry));
            }
            page = reply["nextPageToken"].string_or();
        } while (!page.empty());
    }
    return true;
}

bool Drive::fetch(const Entry& entry, std::string* error, const http::Progress& progress)
{
    std::string token;
    if (!access_token(&token, error)) return false;
    const std::string path = local_path(entry);
    std::error_code   ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);

    http::Options options;
    options.headers.push_back("Authorization: Bearer " + token);
    const http::Result result = http::download(std::string(kFilesUrl) + "/" + url_encoded(entry.id) + "?alt=media", path,
                                               options, progress);
    if (!result.ok) {
        *error = entry.path + ": " + (result.error.empty() ? "HTTP " + std::to_string(result.status) : result.error);
        return false;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size != entry.size) {
        *error = entry.path + ": the file that arrived is not the size the Drive gave";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// DriveSync
// ---------------------------------------------------------------------------

namespace {

[[nodiscard]] std::string lower_extension(const std::string& name)
{
    const auto dot = name.rfind('.');
    if (dot == std::string::npos) return {};
    std::string ext = name.substr(dot);
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return ext;
}

/// Places `entry` in a game, or says it is not part of one.
[[nodiscard]] bool game_of(const Drive::Entry& entry, std::string* system, std::string* name)
{
    std::vector<std::string> parts;
    std::stringstream        path(entry.path);
    for (std::string part; std::getline(path, part, '/');) parts.push_back(part);
    if (parts.empty() || parts.size() > 3) return false;

    const std::string ext     = lower_extension(parts.back());
    const bool        archive = ext == ".zip" || ext == ".7z";
    const bool        disc    = ext == ".chd";
    const auto        stem    = [&] { return parts.back().substr(0, parts.back().size() - ext.size()); };
    if (parts.size() == 1 && archive) {  // daytona.zip
        system->clear();
        *name = stem();
        return true;
    }
    if (parts.size() == 2 && archive) {  // naomi/ggxx.zip
        *system = parts[0];
        *name   = stem();
        return true;
    }
    if (parts.size() == 2 && disc) {  // ggxx/disc.chd, beside archives in the root
        system->clear();
        *name = parts[0];
        return true;
    }
    if (parts.size() == 3 && disc) {  // naomi/ggxx/disc.chd
        *system = parts[0];
        *name   = parts[1];
        return true;
    }
    return false;
}

[[nodiscard]] std::vector<DriveSync::Game> as_games(const std::vector<Drive::Entry>& entries)
{
    std::vector<DriveSync::Game> games;
    for (const Drive::Entry& entry : entries) {
        std::string system;
        std::string name;
        if (!game_of(entry, &system, &name)) continue;
        auto game = std::find_if(games.begin(), games.end(),
                                 [&](const DriveSync::Game& g) { return g.system == system && g.name == name; });
        if (game == games.end()) {
            games.push_back({system, name, 0, 0, {}});
            game = games.end() - 1;
        }
        game->size += entry.size;
        if (entry.state != Drive::Entry::State::Present) game->missing += entry.size;
        game->files.push_back(entry);
    }
    std::sort(games.begin(), games.end(), [](const DriveSync::Game& a, const DriveSync::Game& b) {
        return a.system != b.system ? a.system < b.system : a.name < b.name;
    });
    return games;
}

}  // namespace

DriveSync::~DriveSync()
{
    stop();
}

namespace {

/// The folder authorize.py was told to name in the token file. A device with
/// no keyboard gets its folder this way, in the one file sent to it.
std::string folder_in_token_file(const std::string& token_file)
{
    std::ifstream file(token_file);
    if (!file) return {};
    std::stringstream text;
    text << file.rdbuf();
    json::Value saved;
    return json::parse(text.str(), &saved) ? saved["folder"].string_or() : std::string();
}

}  // namespace

void DriveSync::configure(std::string token_file, std::string folder, std::string local_root)
{
    stop();
    m_token_file = token_file;
    m_local_root = local_root;
    m_folder     = folder;
    m_used       = folder.empty() ? folder_in_token_file(token_file) : folder;
    m_configured = !m_used.empty() && !local_root.empty();
    m_drive.configure(std::move(token_file), m_used, std::move(local_root));
    std::lock_guard<std::mutex> lock(m_mutex);
    m_games.clear();
    m_status = {};
}

void DriveSync::set_folder(const std::string& folder)
{
    if (folder != m_folder) configure(m_token_file, folder, m_local_root);
}

bool DriveSync::supported() const
{
    return m_configured && http::available();
}

bool DriveSync::has_token() const
{
    return m_drive.has_token();
}

void DriveSync::join()
{
    if (m_worker.joinable()) m_worker.join();
}

void DriveSync::stop()
{
    m_stop.store(true);
    join();
    m_stop.store(false);
}

DriveSync::Status DriveSync::status() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

std::vector<DriveSync::Game> DriveSync::games() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_games;
}

bool DriveSync::take_library_changed()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::exchange(m_library_changed, false);
}

void DriveSync::refresh()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_status.phase == Phase::Listing || m_status.phase == Phase::Downloading) return;
        m_status.phase = Phase::Listing;
        m_status.error.clear();
    }
    join();
    m_worker = std::thread(&DriveSync::run_list, this);
}

void DriveSync::run_list()
{
    std::vector<Drive::Entry> entries;
    std::string               error;
    const bool                ok = m_drive.list(&entries, &error, &m_stop);
    std::vector<Game>         games = ok ? as_games(entries) : std::vector<Game>{};

    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_status.generation;
    if (!ok) {
        m_status.phase = m_stop.load() ? Phase::Idle : Phase::Failed;
        m_status.error = m_stop.load() ? std::string() : error;
        if (!m_stop.load()) SM2_WARN("drive: %s", error.c_str());
        return;
    }
    u64 missing = 0;
    for (const Game& game : games) missing += game.missing;
    SM2_INFO("drive: '%s' has %zu game(s) in %zu file(s); %.1f MiB are not here", m_used.c_str(), games.size(),
             entries.size(), static_cast<double>(missing) / (1024.0 * 1024.0));
    m_games        = std::move(games);
    m_status.phase = Phase::Listed;
}

void DriveSync::download(std::vector<usize> picks)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_status.phase == Phase::Listing || m_status.phase == Phase::Downloading || picks.empty()) return;
        m_status.phase       = Phase::Downloading;
        m_status.error.clear();
        m_status.current.clear();
        m_status.games_done  = 0;
        m_status.games_total = picks.size();
        m_status.bytes_done  = 0;
        m_status.bytes_total = 0;
        for (const usize pick : picks) {
            if (pick < m_games.size()) m_status.bytes_total += m_games[pick].missing;
        }
    }
    join();
    m_worker = std::thread(&DriveSync::run_download, this, std::move(picks));
}

void DriveSync::run_download(std::vector<usize> picks)
{
    u64         finished = 0;  // bytes of the files already brought
    std::string failure;
    bool        brought = false;
    for (const usize pick : picks) {
        Game game;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (pick >= m_games.size()) continue;
            game             = m_games[pick];
            m_status.current = game.name;
        }
        for (usize f = 0; f < game.files.size() && failure.empty() && !m_stop.load(); ++f) {
            Drive::Entry& file = game.files[f];
            if (file.state == Drive::Entry::State::Present) continue;
            std::string error;
            const bool  ok = m_drive.fetch(file, &error, [&](u64 done, u64) {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_status.bytes_done = finished + done;
                return !m_stop.load();
            });
            if (!ok) {
                if (!m_stop.load()) failure = error;
                break;
            }
            finished  += file.size;
            file.state = Drive::Entry::State::Present;
            brought    = true;
        }
        {
            // What arrived stays counted, whether or not the game is whole.
            std::lock_guard<std::mutex> lock(m_mutex);
            if (pick < m_games.size()) {
                Game& kept   = m_games[pick];
                kept.files   = game.files;
                kept.missing = 0;
                for (const Drive::Entry& file : kept.files) {
                    if (file.state != Drive::Entry::State::Present) kept.missing += file.size;
                }
                if (kept.missing == 0) ++m_status.games_done;
            }
            m_status.bytes_done = finished;
            ++m_status.generation;
        }
        if (!failure.empty() || m_stop.load()) break;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_status.generation;
    m_status.current.clear();
    m_library_changed = m_library_changed || brought;
    if (!failure.empty()) {
        SM2_WARN("drive: %s", failure.c_str());
        m_status.phase = Phase::Failed;
        m_status.error = failure;
    } else {
        SM2_INFO("drive: %zu of %zu game(s) brought, %.1f MiB", m_status.games_done, m_status.games_total,
                 static_cast<double>(finished) / (1024.0 * 1024.0));
        m_status.phase = m_stop.load() ? Phase::Listed : Phase::Done;
    }
}

}  // namespace sm2::osd
