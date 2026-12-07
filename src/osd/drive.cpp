// SPDX-License-Identifier: GPL-3.0-or-later

#include "osd/drive.h"

#include "core/json.h"
#include "core/log.h"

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

}  // namespace sm2::osd
