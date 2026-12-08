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
#include "osd/updater.h"

#include "core/brand.h"
#include "core/json.h"
#include "core/log.h"
#include "osd/http.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

#include <miniz.h>

extern "C" {
#include "tweetnacl.h"

// TweetNaCl wants this for making keys, which Keisho never does: it only
// verifies. Defined so the library links, and loud if that ever changes.
void randombytes(unsigned char*, unsigned long long)
{
    SM2_ERROR("updater: randombytes called; no key is ever made here");
    std::abort();
}
}

#if __has_include("build_id.h")
#include "build_id.h"
#endif
#if !defined(SM2_BUILD_ID)
#define SM2_BUILD_ID "unknown"
#endif

namespace sm2::osd {

// The identifier behind a marker that release/publish-channel.sh reads
// back out of the executable, so a manifest names the build it ships.
extern const char sm2_build_marker[];
const char        sm2_build_marker[] = "keisho-build:" SM2_BUILD_ID;

const char* Updater::running_build()
{
    return sm2_build_marker + sizeof("keisho-build:") - 1;
}

// The public half of the release key. The private half signs each channel's
// manifest (release/) and is kept out of the repository.
const Updater::PublicKey Updater::kReleaseKey = {
#include "osd/update_key.inc"
};

namespace {

namespace fs = std::filesystem;

constexpr u64    kMaxManifestBytes = 4 * 1024 * 1024;
constexpr size_t kMaxFiles         = 4096;

[[nodiscard]] std::string to_hex(const u8* data, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    std::string       hex;
    hex.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        hex.push_back(digits[data[i] >> 4]);
        hex.push_back(digits[data[i] & 0x0f]);
    }
    return hex;
}

[[nodiscard]] bool from_hex(const std::string& hex, std::vector<u8>* out)
{
    const auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    out->clear();
    size_t length = hex.size();
    while (length > 0 && (hex[length - 1] == '\n' || hex[length - 1] == '\r' || hex[length - 1] == ' ')) --length;
    if (length % 2 != 0) return false;
    for (size_t i = 0; i < length; i += 2) {
        const int high = nibble(hex[i]);
        const int low  = nibble(hex[i + 1]);
        if (high < 0 || low < 0) return false;
        out->push_back(static_cast<u8>((high << 4) | low));
    }
    return true;
}

[[nodiscard]] bool read_file(const fs::path& path, std::vector<u8>* out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0) return false;
    in.seekg(0, std::ios::beg);
    out->resize(static_cast<size_t>(size));
    if (size > 0) in.read(reinterpret_cast<char*>(out->data()), size);
    return static_cast<bool>(in);
}

/// The SHA-512 of the file, in hex; empty when it cannot be read.
[[nodiscard]] std::string sha512_of(const fs::path& path)
{
    std::vector<u8> bytes;
    if (!read_file(path, &bytes)) return {};
    u8 digest[crypto_hash_BYTES];
    crypto_hash(digest, bytes.data(), bytes.size());
    return to_hex(digest, sizeof(digest));
}

[[nodiscard]] bool verify_signature(const std::string& manifest, const std::vector<u8>& signature,
                                    const Updater::PublicKey& key)
{
    if (signature.size() != crypto_sign_BYTES) return false;
    // crypto_sign_open takes the signature followed by the message.
    std::vector<u8> signed_message(signature);
    signed_message.insert(signed_message.end(), manifest.begin(), manifest.end());
    std::vector<u8>    opened(signed_message.size());
    unsigned long long opened_size = 0;
    return crypto_sign_open(opened.data(), &opened_size, signed_message.data(),
                            signed_message.size(), key.data()) == 0;
}

/// A manifest path is taken only if it cannot name anything outside the
/// install folder: relative, forward slashes, no empty, "." or ".." part.
[[nodiscard]] bool safe_path(const std::string& path)
{
    if (path.empty() || path.size() > 512 || path.front() == '/') return false;
    size_t start = 0;
    while (start <= path.size()) {
        size_t slash = path.find('/', start);
        if (slash == std::string::npos) slash = path.size();
        const std::string part = path.substr(start, slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        for (const char c : part) {
            if (c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20) return false;
        }
        start = slash + 1;
    }
    return true;
}

[[nodiscard]] bool safe_asset(const std::string& asset)
{
    if (asset.empty() || asset.size() > 200 || asset.front() == '.') return false;
    return std::all_of(asset.begin(), asset.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '.' || c == '_' || c == '-';
    });
}

/// Moves `from` over `to`; with `keep`, what was at `to` stays as "<to>.prev".
[[nodiscard]] bool swap_in(const fs::path& from, const fs::path& to, bool keep, std::string* error)
{
    std::error_code ec;
    // The new file takes the mode of the one it replaces: a download is not
    // executable, and the program must stay so.
    if (const fs::file_status replaced = fs::status(to, ec); !ec && fs::exists(replaced)) {
        fs::permissions(from, replaced.permissions(), ec);
    }
    if (keep && fs::exists(to, ec)) {
        fs::path previous = to;
        previous += ".prev";
        fs::remove(previous, ec);
        fs::rename(to, previous, ec);
        if (ec) {
            *error = "cannot set aside " + to.string() + ": " + ec.message();
            return false;
        }
    }
    fs::rename(from, to, ec);
    if (ec) {
        *error = "cannot install " + to.string() + ": " + ec.message();
        return false;
    }
    return true;
}

}  // namespace

Updater::~Updater()
{
    stop();
}

void Updater::configure(Settings settings)
{
    stop();
    while (!settings.base_url.empty() && settings.base_url.back() == '/') settings.base_url.pop_back();
    const bool same_source = settings.base_url == m_settings.base_url &&
                             settings.channel == m_settings.channel &&
                             settings.install_dir == m_settings.install_dir;
    m_settings = std::move(settings);
    if (!same_source) {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_status = Status();
        m_pending.clear();
        m_archive = Archive();
    }
}

void Updater::set_channel(const std::string& channel)
{
    if (channel == m_settings.channel) return;
    Settings settings = m_settings;
    settings.channel  = channel;
    configure(std::move(settings));
}

bool Updater::supported() const
{
    return http::available() && !m_settings.platform.empty() && !m_settings.build.empty() &&
           !m_settings.install_dir.empty() && !m_settings.base_url.empty() &&
           !m_settings.channel.empty();
}

void Updater::stop()
{
    m_stop.store(true);
    if (m_worker.joinable()) m_worker.join();
    m_stop.store(false);
}

Updater::Status Updater::status() const
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

void Updater::set_state(State state)
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_status.state = state;
    if (state != State::Failed) m_status.error.clear();
}

void Updater::fail(const std::string& error)
{
    SM2_WARN("updater: %s", error.c_str());
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_status.state = State::Failed;
    m_status.error = error;
}

std::string Updater::channel_url(const std::string& name) const
{
    return m_settings.base_url + "/channel-" + m_settings.channel + "/" + name;
}

void Updater::check()
{
    if (!supported()) return;
    stop();
    set_state(State::Checking);
    m_worker = std::thread(&Updater::run_check, this);
}

void Updater::install()
{
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        if (m_status.state != State::Available || m_pending.empty()) return;
    }
    stop();
    set_state(State::Installing);
    m_worker = std::thread(&Updater::run_install, this);
}

bool Updater::differs(const File& file) const
{
    // The running program is known by its build identifier, not by its bytes:
    // what the console hands back when a title reads its own executable is not
    // promised to be the file that was installed.
    if (file.path == m_settings.executable) return true;
    const fs::path  path = fs::path(m_settings.install_dir) / file.path;
    std::error_code ec;
    const auto      size = fs::file_size(path, ec);
    if (ec || size != file.size) return true;
    return sha512_of(path) != file.sha512;
}

void Updater::run_check()
{
    const std::string manifest_name = "manifest-" + m_settings.platform + ".json";
    std::string       manifest;
    std::string       signature_hex;

    http::Result result = http::get(channel_url(manifest_name), &manifest);
    if (!result.ok) {
        fail(result.status == 404 ? "the " + m_settings.channel + " channel has no release for this system"
                                  : "cannot reach the update server: " + result.error);
        return;
    }
    if (m_stop.load()) return;
    result = http::get(channel_url(manifest_name + ".sig"), &signature_hex);
    if (!result.ok) {
        fail("cannot fetch the release signature: " + result.error);
        return;
    }
    if (manifest.size() > kMaxManifestBytes) {
        fail("the release manifest is too large");
        return;
    }
    // A release is replaced one file at a time: read in that moment, the
    // manifest and the signature are of two different releases. They are
    // read again, a little later, before the release is called unsigned.
    for (int again = 0; again < 3; ++again) {
        std::vector<u8> probe;
        if (from_hex(signature_hex, &probe) && verify_signature(manifest, probe, m_settings.public_key)) break;
        for (int wait = 0; wait < 40 && !m_stop.load(); ++wait) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (m_stop.load()) return;
        std::string later_manifest;
        std::string later_signature;
        if (http::get(channel_url(manifest_name), &later_manifest).ok &&
            http::get(channel_url(manifest_name + ".sig"), &later_signature).ok &&
            later_manifest.size() <= kMaxManifestBytes) {
            manifest      = std::move(later_manifest);
            signature_hex = std::move(later_signature);
        }
    }
    std::vector<u8> signature;
    if (!from_hex(signature_hex, &signature) ||
        !verify_signature(manifest, signature, m_settings.public_key)) {
        fail("the release is not signed with " SM2_BRAND "'s key; nothing was installed");
        return;
    }

    json::Value root;
    if (!json::parse(manifest, &root) || !root.is_object()) {
        fail("the release manifest cannot be read");
        return;
    }
    // A signed manifest is only good for the channel and system it was made
    // for: one copied to another channel's place is refused.
    if (root["format"].u64_or(0) != 1 || root["channel"].string_or() != m_settings.channel ||
        root["platform"].string_or() != m_settings.platform) {
        fail("the release manifest is for another channel, system or version of " SM2_BRAND "");
        return;
    }

    Status found;
    found.version = root["version"].string_or();
    found.build   = root["build"].string_or();
    found.date    = root["date"].string_or();
    found.notes   = root["notes"].string_or();
    if (found.build.empty() || root["files"].items().size() > kMaxFiles) {
        fail("the release manifest cannot be read");
        return;
    }

    Archive archive;
    if (root["archive"].is_object()) {
        const json::Value& entry = root["archive"];
        archive.asset  = entry["asset"].string_or();
        archive.sha512 = entry["sha512"].string_or();
        archive.root   = entry["root"].string_or();
        archive.size   = entry["size"].u64_or(0);
        while (!archive.root.empty() && archive.root.back() == '/') archive.root.pop_back();
        if (!safe_asset(archive.asset) || archive.sha512.size() != 128 ||
            (!archive.root.empty() && !safe_path(archive.root))) {
            fail("the release manifest names an archive that cannot be installed");
            return;
        }
        if (!archive.root.empty()) archive.root += '/';
    }

    const bool        same_build = found.build == m_settings.build;
    std::vector<File> pending;
    for (const json::Value& entry : root["files"].items()) {
        if (m_stop.load()) return;
        File file;
        file.path   = entry["path"].string_or();
        file.asset  = entry["asset"].string_or();
        file.sha512 = entry["sha512"].string_or();
        file.size   = entry["size"].u64_or(0);
        // A file needs no asset of its own when the archive holds it.
        const bool asset_ok = file.asset.empty() ? !archive.asset.empty() : safe_asset(file.asset);
        if (!safe_path(file.path) || !asset_ok || file.sha512.size() != 128) {
            fail("the release manifest names a file " SM2_BRAND " will not install: " + file.path);
            return;
        }
        if (file.path == m_settings.executable) {
            if (!same_build) pending.push_back(std::move(file));
        } else if (differs(file)) {
            pending.push_back(std::move(file));
        }
    }
    // The executable goes last, so that it is never newer than its data.
    std::stable_partition(pending.begin(), pending.end(),
                          [this](const File& file) { return file.path != m_settings.executable; });

    // What is downloaded is the whole archive, where there is one.
    if (!archive.asset.empty()) {
        found.bytes_total = pending.empty() ? 0 : archive.size;
    } else {
        for (const File& file : pending) found.bytes_total += file.size;
    }
    found.files = pending.size();
    found.state = pending.empty() ? State::UpToDate : State::Available;
    SM2_INFO("updater: channel %s is at %s (%s), this is %s: %zu file(s) differ",
             m_settings.channel.c_str(), found.version.c_str(), found.build.c_str(),
             m_settings.build.c_str(), pending.size());

    const std::lock_guard<std::mutex> lock(m_mutex);
    m_status  = std::move(found);
    m_pending = std::move(pending);
    m_archive = std::move(archive);
}

namespace {

/// Whether `file`'s staged copy ("<path>.new") is already whole and right.
[[nodiscard]] bool staged_ready(const fs::path& staged, u64 size, const std::string& sha512)
{
    std::error_code ec;
    return fs::exists(staged, ec) && fs::file_size(staged, ec) == size && sha512_of(staged) == sha512;
}

}  // namespace

bool Updater::stage_from_assets(const std::vector<File>& pending)
{
    const fs::path root = m_settings.install_dir;
    u64 finished = 0;
    for (const File& file : pending) {
        const fs::path  staged = fs::path((root / file.path).string() + ".new");
        std::error_code ec;
        fs::create_directories(staged.parent_path(), ec);

        if (!staged_ready(staged, file.size, file.sha512)) {
            fs::remove(staged, ec);
            const http::Result result = http::download(
                channel_url(file.asset), staged.string(), {},
                [this, finished](u64 done, u64) {
                    const std::lock_guard<std::mutex> lock(m_mutex);
                    m_status.bytes_done = finished + done;
                    return !m_stop.load();
                });
            if (m_stop.load()) {
                set_state(State::Available);  // the .part stays, to resume from
                return false;
            }
            if (!result.ok) {
                fail("cannot download " + file.path + ": " + result.error);
                return false;
            }
            if (!staged_ready(staged, file.size, file.sha512)) {
                fs::remove(staged, ec);
                fail(file.path + " does not match the release; nothing was installed");
                return false;
            }
        }
        finished += file.size;
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_status.bytes_done = finished;
    }
    return true;
}

bool Updater::stage_from_archive(const Archive& archive, const std::vector<File>& pending)
{
    const fs::path  root = m_settings.install_dir;
    const fs::path  zip  = root / archive.asset;
    std::error_code ec;

    // An archive left by an update that was given up on is another release's.
    for (const fs::directory_entry& entry : fs::directory_iterator(root, ec)) {
        const std::string name = entry.path().filename().string();
        const bool        ours = name == archive.asset || name == archive.asset + ".part";
        if (!ours && (name.ends_with(".zip") || name.ends_with(".zip.part"))) {
            std::error_code ignored;
            fs::remove(entry.path(), ignored);
        }
    }

    const bool all_staged = std::all_of(pending.begin(), pending.end(), [&](const File& file) {
        return staged_ready(fs::path((root / file.path).string() + ".new"), file.size, file.sha512);
    });
    if (all_staged) return true;

    if (!staged_ready(zip, archive.size, archive.sha512)) {
        fs::remove(zip, ec);
        const http::Result result = http::download(channel_url(archive.asset), zip.string(), {},
                                                   [this](u64 done, u64) {
                                                       const std::lock_guard<std::mutex> lock(m_mutex);
                                                       m_status.bytes_done = done;
                                                       return !m_stop.load();
                                                   });
        if (m_stop.load()) {
            set_state(State::Available);  // the .part stays, to resume from
            return false;
        }
        if (!result.ok) {
            fail("cannot download the release: " + result.error);
            return false;
        }
        if (!staged_ready(zip, archive.size, archive.sha512)) {
            fs::remove(zip, ec);
            fail("the downloaded release does not match its manifest; nothing was installed");
            return false;
        }
    }

    mz_zip_archive reader{};
    if (!mz_zip_reader_init_file(&reader, zip.string().c_str(), 0)) {
        fs::remove(zip, ec);
        fail("the downloaded release cannot be opened; nothing was installed");
        return false;
    }
    std::string error;
    for (const File& file : pending) {
        if (m_stop.load()) break;
        const fs::path staged = fs::path((root / file.path).string() + ".new");
        if (staged_ready(staged, file.size, file.sha512)) continue;
        fs::create_directories(staged.parent_path(), ec);
        fs::remove(staged, ec);
        const std::string inside = archive.root + file.path;
        const int         index  = mz_zip_reader_locate_file(&reader, inside.c_str(), nullptr,
                                                             MZ_ZIP_FLAG_CASE_SENSITIVE);
        if (index < 0 ||
            !mz_zip_reader_extract_to_file(&reader, static_cast<mz_uint>(index), staged.string().c_str(), 0) ||
            !staged_ready(staged, file.size, file.sha512)) {
            fs::remove(staged, ec);
            error = file.path + " does not match the release; nothing was installed";
            break;
        }
    }
    mz_zip_reader_end(&reader);
    if (m_stop.load()) {
        set_state(State::Available);  // the archive stays, to go on from
        return false;
    }
    if (!error.empty()) {
        fs::remove(zip, ec);
        fail(error);
        return false;
    }
    fs::remove(zip, ec);
    return true;
}

void Updater::run_install()
{
    std::vector<File> pending;
    Archive           archive;
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        pending              = m_pending;
        archive              = m_archive;
        m_status.bytes_done  = 0;
    }
    const fs::path root = m_settings.install_dir;

    // Fetch and verify everything first: nothing installed changes until every
    // file is on disk and matches the manifest.
    if (!(archive.asset.empty() ? stage_from_assets(pending) : stage_from_archive(archive, pending))) {
        return;
    }

    for (const File& file : pending) {
        std::string    error;
        const fs::path target = root / file.path;
        if (!swap_in(fs::path(target.string() + ".new"), target, file.path == m_settings.executable,
                     &error)) {
            fail(error);
            return;
        }
        SM2_INFO("updater: installed %s", file.path.c_str());
    }

    const std::lock_guard<std::mutex> lock(m_mutex);
    m_pending.clear();
    m_status.state = State::Installed;
    m_status.files = 0;
}

bool Updater::has_previous() const
{
    if (m_settings.install_dir.empty() || m_settings.executable.empty()) return false;
    std::error_code ec;
    return fs::exists(fs::path(m_settings.install_dir) / (m_settings.executable + ".prev"), ec);
}

bool Updater::restore_previous(std::string* error)
{
    stop();
    const fs::path  current  = fs::path(m_settings.install_dir) / m_settings.executable;
    const fs::path  previous = fs::path(current.string() + ".prev");
    const fs::path  aside    = fs::path(current.string() + ".swap");
    std::error_code ec;
    if (!fs::exists(previous, ec)) {
        *error = "no earlier version is kept";
        return false;
    }
    fs::remove(aside, ec);
    fs::rename(current, aside, ec);
    if (!ec) fs::rename(previous, current, ec);
    if (!ec) fs::rename(aside, previous, ec);
    if (ec) {
        *error = "cannot restore the earlier version: " + ec.message();
        return false;
    }
    SM2_INFO("updater: restored the earlier %s", m_settings.executable.c_str());
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_pending.clear();
    m_status       = Status();
    m_status.state = State::Installed;
    return true;
}

}  // namespace sm2::osd
