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
// The folder browser of the settings, made for a pad and a TV: the drives as
// places at the left (USB drives first on a PS5), the folders of the current
// one at the right, how many ROM sets it holds, and "Find my ROMs", which
// searches the drives and sets each system's folder by itself.

#include "osd/gui.h"

#include "core/log.h"
#include "osd/i18n.h"
#include "osd/pad_hints.h"
#include "osd/ui/kit.h"
#include "osd/ui/theme.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace sm2::osd {

namespace fs = std::filesystem;
using i18n::tr;
using i18n::trf;

/// A search of the drives for ROM sets, on a thread of its own.
struct FolderScan {
    std::atomic<bool> cancel{false};
    std::atomic<bool> done{false};
    std::atomic<int>  visited{0};
    std::mutex        lock;
    std::array<std::string, 3> best_dir{};
    std::array<int, 3>         best_count{};
};

namespace {

[[nodiscard]] std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

[[nodiscard]] bool is_rom_archive(const fs::path& p)
{
    const std::string ext = lowered(p.extension().string());
    return ext == ".zip" || ext == ".7z";
}

/// How many sets of each board (index 1 to 3; 0 for archives no board knows)
/// the folder holds.
[[nodiscard]] std::array<int, 4> count_sets(const fs::path& dir, const std::function<int(std::string_view)>& board_of)
{
    std::array<int, 4> counts{};
    std::error_code    ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) return counts;
    for (const auto& e : it) {
        std::error_code kind_ec;
        if (!e.is_regular_file(kind_ec) || kind_ec || !is_rom_archive(e.path())) continue;
        const int board = board_of ? board_of(lowered(e.path().stem().string())) : 0;
        ++counts[static_cast<usize>(std::clamp(board, 0, 3))];
    }
    return counts;
}

[[nodiscard]] bool readable_dir(const fs::path& p)
{
    std::error_code ec;
    if (!fs::is_directory(p, ec) || ec) return false;
    fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec);
    return !ec;
}

}  // namespace

std::vector<Gui::FolderPlace> Gui::folder_places() const
{
    std::vector<FolderPlace> places;
    const auto add = [&](std::string label, const fs::path& path, ui::Kit::Icon icon) {
        if (readable_dir(path)) places.push_back({std::move(label), path.string(), icon});
    };
#if defined(__PROSPERO__)
    for (int i = 0; i < 8; ++i) {
        char path[32];
        std::snprintf(path, sizeof path, "/mnt/usb%d", i);
        add(trf("USB drive %d", i + 1), path, ui::Kit::Icon::Disk);
    }
    for (int i = 0; i < 2; ++i) {
        char path[32];
        std::snprintf(path, sizeof path, "/mnt/ext%d", i);
        add(trf("Extended storage %d", i + 1), path, ui::Kit::Icon::Disk);
    }
    add(tr("Keisho folder"), "/data/keisho", ui::Kit::Icon::Folder);
    add(tr("Console storage"), "/data", ui::Kit::Icon::Folder);
#elif defined(_WIN32)
    if (const char* home = std::getenv("USERPROFILE")) add(tr("Home"), home, ui::Kit::Icon::Folder);
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if ((mask & (1u << i)) == 0) continue;
        const char root[4] = {static_cast<char>('A' + i), ':', '\\', '\0'};
        const UINT type = GetDriveTypeA(root);
        if (type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR) continue;
        add(type == DRIVE_REMOVABLE ? trf("USB drive (%s)", root) : std::string(root), root, ui::Kit::Icon::Disk);
    }
#else
    if (const char* home = std::getenv("HOME")) add(tr("Home"), home, ui::Kit::Icon::Folder);
    // Removable drives, where desktops mount them.
    const char* user = std::getenv("USER");
    for (const fs::path base : {fs::path("/media") / (user ? user : ""), fs::path("/run/media") / (user ? user : ""),
                                fs::path("/mnt")}) {
        std::error_code ec;
        fs::directory_iterator it(base, fs::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        for (const auto& e : it) {
            std::error_code kind_ec;
            if (e.is_directory(kind_ec) && !kind_ec) {
                add(e.path().filename().string(), e.path(), ui::Kit::Icon::Disk);
            }
        }
    }
    add(tr("Computer"), "/", ui::Kit::Icon::Folder);
#endif
    return places;
}

void Gui::folder_browser_list()
{
    m_fb_dirs.clear();
    m_fb_counts = {};
    m_fb_unreadable = false;
    std::error_code ec;
    fs::directory_iterator it(m_dir_picker_path, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        m_fb_unreadable = true;
        return;
    }
    for (const auto& e : it) {
        std::error_code kind_ec;
        const std::string name = e.path().filename().string();
        if (name.empty() || name[0] == '.') continue;
        if (e.is_directory(kind_ec) && !kind_ec) m_fb_dirs.push_back(name);
    }
    std::sort(m_fb_dirs.begin(), m_fb_dirs.end(), [](const std::string& a, const std::string& b) {
        return lowered(a) < lowered(b);
    });
    m_fb_counts = count_sets(m_dir_picker_path, m_set_board);
    m_fb_row    = 0;
}

void Gui::start_rom_search()
{
    auto scan = std::make_shared<FolderScan>();
    m_fb_scan = scan;
    m_fb_results = false;
    std::vector<std::string> roots;
    for (const FolderPlace& place : folder_places()) roots.push_back(place.path);
#if !defined(__PROSPERO__) && !defined(_WIN32)
    // "/" would walk the whole system: the home and the drives are enough.
    roots.erase(std::remove(roots.begin(), roots.end(), std::string("/")), roots.end());
#endif
    SM2_INFO("gui: searching %zu place(s) for ROM sets", roots.size());
    std::function<int(std::string_view)> board_of = m_set_board;
    std::thread([scan, roots, board_of] {
        // Breadth first, a few levels down, skipping hidden folders and the
        // ones a ROM folder is never in.
        constexpr int kMaxDepth = 4;
        constexpr int kMaxDirs  = 6000;
        std::vector<std::pair<fs::path, int>> queue;
        for (const std::string& r : roots) queue.emplace_back(r, 0);
        std::vector<std::string> seen;
        for (usize head = 0; head < queue.size() && !scan->cancel; ++head) {
            const auto [dir, depth] = queue[head];
            std::error_code ec;
            const std::string canon = fs::weakly_canonical(dir, ec).string();
            if (std::find(seen.begin(), seen.end(), canon) != seen.end()) continue;
            seen.push_back(canon);
            if (scan->visited.fetch_add(1) > kMaxDirs) break;
            const std::array<int, 4> counts = count_sets(dir, board_of);
            {
                std::lock_guard<std::mutex> g(scan->lock);
                for (usize b = 0; b < 3; ++b) {
                    if (counts[b + 1] > scan->best_count[b]) {
                        scan->best_count[b] = counts[b + 1];
                        scan->best_dir[b]   = dir.string();
                    }
                }
            }
            if (depth >= kMaxDepth) continue;
            fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
            if (ec) continue;
            for (const auto& e : it) {
                std::error_code kind_ec;
                const std::string name = e.path().filename().string();
                if (name.empty() || name[0] == '.' || name[0] == '$') continue;
                const std::string low = lowered(name);
                if (low == "proc" || low == "sys" || low == "dev" || low == "system volume information"
                    || low == "node_modules") {
                    continue;
                }
                if (e.is_directory(kind_ec) && !kind_ec && !e.is_symlink(kind_ec)) queue.emplace_back(e.path(), depth + 1);
            }
        }
        scan->done = true;
    }).detach();
}

void Gui::open_folder_browser(DirPickerTarget target, const std::string& initial, bool search)
{
    m_dir_picker_target = target;
    m_fb_places         = folder_places();
    m_fb_column         = 1;
    m_fb_place          = 0;
    m_fb_results        = false;
    m_fb_scan.reset();
    std::error_code ec;
    if (!initial.empty() && fs::is_directory(initial, ec)) {
        m_dir_picker_path = initial;
    } else if (!m_fb_places.empty()) {
        m_dir_picker_path = m_fb_places.front().path;
    } else {
        m_dir_picker_path = "/";
    }
    folder_browser_list();
    std::string names;
    for (const FolderPlace& place : m_fb_places) names += " " + place.path;
    SM2_INFO("gui: folder browser for %s at '%s'; places:%s", dir_picker_target_name(target),
             m_dir_picker_path.c_str(), names.c_str());
    m_dir_picker_request_open = true;
    if (search) start_rom_search();
}

void Gui::draw_folder_browser(Config& config)
{
    const char* popup_id = "##folder_browser";
    if (m_dir_picker_request_open) {
        m_dir_picker_request_open = false;
        ImGui::OpenPopup(popup_id);
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float s = m_ui_scale > 0.0f ? m_ui_scale : 1.0f;
    const ImVec2 size(std::min(vp->WorkSize.x - 40.0f * s, 1080.0f * s), std::min(vp->WorkSize.y - 40.0f * s, 700.0f * s));
    ImGui::SetNextWindowSize(size);
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 150));
    const bool open = ImGui::BeginPopupModal(popup_id, nullptr,
                                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
                                                 | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav
                                                 | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    if (!open) return;

    const ui::Palette& p = *m_palette;
    ui::Kit kit(p, s);
    ImDrawList* list = ImGui::GetWindowDrawList();
    ImFont*     font = ImGui::GetFont();
    const float fs_  = ImGui::GetFontSize();
    const ImVec2 a = ImGui::GetWindowPos();
    const ImVec2 b(a.x + size.x, a.y + size.y);
    list->AddRectFilled(a, b, p.backdrop, kit.px(18.0f));
    list->AddRect(a, b, ui::with_alpha(p.accent, 0.5f), kit.px(18.0f), 0, kit.stroke());

    const bool rom_target = m_dir_picker_target == DirPickerTarget::Model1RomDir
                         || m_dir_picker_target == DirPickerTarget::Model2RomDir
                         || m_dir_picker_target == DirPickerTarget::Model3RomDir
                         || m_dir_picker_target == DirPickerTarget::NaomiRomDir
                         || m_dir_picker_target == DirPickerTarget::Naomi2RomDir
                         || m_dir_picker_target == DirPickerTarget::AtomiswaveRomDir;
    bool close = false;
    const auto use_folder = [&](const std::string& path) {
        switch (m_dir_picker_target) {
            case DirPickerTarget::Model1RomDir: config.model1_rom_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::Model2RomDir: config.model2_rom_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::Model3RomDir: config.model3_rom_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::NaomiRomDir: config.naomi_rom_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::Naomi2RomDir: config.naomi2_rom_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::AtomiswaveRomDir: config.atomiswave_rom_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::Model1ArtworkDir: config.model1_artwork_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::Model2ArtworkDir: config.model2_artwork_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::Model3ArtworkDir: config.model3_artwork_dir = path; m_rescan_requested = true; break;
            case DirPickerTarget::Model1BezelDir: config.model1_bezel_dir = path; break;
            case DirPickerTarget::Model2BezelDir: config.model2_bezel_dir = path; break;
            case DirPickerTarget::Model3BezelDir: config.model3_bezel_dir = path; break;
            case DirPickerTarget::NvramDir: config.nvram_dir = path; break;
            case DirPickerTarget::ScreenshotDir: config.screenshot_dir = path; break;
            case DirPickerTarget::BezelDir: config.bezel_dir = path; break;
            case DirPickerTarget::CrosshairDir: config.crosshair_dir = path; break;
            case DirPickerTarget::None: break;
        }
        SM2_INFO("gui: folder browser set %s = '%s'", dir_picker_target_name(m_dir_picker_target), path.c_str());
        m_flush_save = true;
        close        = true;
    };

    // -- keys ---------------------------------------------------------------------
    const auto key = [](ImGuiKey k, bool repeat = false) { return ImGui::IsKeyPressed(k, repeat); };
    const bool k_up    = key(ImGuiKey_GamepadDpadUp, true) || key(ImGuiKey_UpArrow, true);
    const bool k_down  = key(ImGuiKey_GamepadDpadDown, true) || key(ImGuiKey_DownArrow, true);
    const bool k_left  = key(ImGuiKey_GamepadDpadLeft) || key(ImGuiKey_LeftArrow);
    const bool k_right = key(ImGuiKey_GamepadDpadRight) || key(ImGuiKey_RightArrow);
    const bool k_open  = key(ImGuiKey_GamepadFaceDown) || key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter);
    const bool k_back  = key(ImGuiKey_GamepadFaceRight) || key(ImGuiKey_Backspace);
    const bool k_use   = key(ImGuiKey_GamepadFaceLeft) || key(ImGuiKey_Space);
    const bool k_quit  = key(ImGuiKey_GamepadFaceUp) || key(ImGuiKey_Escape);
    const bool k_find  = key(ImGuiKey_GamepadR1) || key(ImGuiKey_F3);

    const fs::path current(m_dir_picker_path);
    const bool     has_parent = current.has_parent_path() && current.parent_path() != current;

    // -- the search, when one runs or has run -------------------------------------
    std::shared_ptr<FolderScan> scan = m_fb_scan;
    if (scan && scan->done && !m_fb_results) {
        m_fb_results = true;
        std::lock_guard<std::mutex> g(scan->lock);
        SM2_INFO("gui: ROM search done after %d folder(s): m1=%d '%s' m2=%d '%s' m3=%d '%s'", scan->visited.load(),
                 scan->best_count[0], scan->best_dir[0].c_str(), scan->best_count[1], scan->best_dir[1].c_str(),
                 scan->best_count[2], scan->best_dir[2].c_str());
    }

    // -- header ---------------------------------------------------------------------
    const float pad = kit.px(28.0f);
    {
        const char* cap = rom_target ? tr("ROM FOLDER") : tr("CHOOSE A FOLDER");
        float cx = a.x + pad;
        for (const char* c = cap; *c != '\0'; ++c) {
            const char ch[2] = {*c, '\0'};
            list->AddText(font, kit.small(), ImVec2(cx, a.y + kit.px(22.0f)), p.accent, ch);
            cx += font->CalcTextSizeA(kit.small(), FLT_MAX, 0.0f, ch).x + kit.small() * 0.22f;
        }
        const bool  searching = m_fb_scan != nullptr;
        const char* title = searching                                              ? tr("Finding your games")
                            : m_dir_picker_target == DirPickerTarget::Model1RomDir ? tr("Where are your Model 1 games?")
                            : m_dir_picker_target == DirPickerTarget::Model2RomDir ? tr("Where are your Model 2 games?")
                            : m_dir_picker_target == DirPickerTarget::Model3RomDir ? tr("Where are your Model 3 games?")
                            : m_dir_picker_target == DirPickerTarget::NaomiRomDir  ? tr("Where are your NAOMI games?")
                            : m_dir_picker_target == DirPickerTarget::Naomi2RomDir ? tr("Where are your NAOMI 2 games?")
                            : m_dir_picker_target == DirPickerTarget::AtomiswaveRomDir ? tr("Where are your Atomiswave games?")
                                                                                   : tr("Choose a folder");
        list->AddText(font, fs_ * 1.7f, ImVec2(a.x + pad, a.y + kit.px(40.0f)), p.text, title);
    }

    const float top    = a.y + kit.px(40.0f) + fs_ * 1.7f + kit.px(18.0f);
    const float foot_h = kit.px(54.0f);
    const float bottom = b.y - foot_h;
    const float side_w = kit.px(250.0f);

    // -- the places -------------------------------------------------------------------
    const int n_places = static_cast<int>(m_fb_places.size()) + (rom_target ? 1 : 0);  // + "Find my ROMs"
    const float item_h = kit.px(42.0f);
    {
        const float x = a.x + pad - kit.px(8.0f);
        float       y = top;
        for (int i = 0; i < n_places; ++i) {
            const bool find = rom_target && i == 0;
            const FolderPlace* place = find ? nullptr : &m_fb_places[static_cast<usize>(i - (rom_target ? 1 : 0))];
            const ImVec2 ia(x, y), ib(x + side_w - kit.px(12.0f), y + item_h);
            const bool here = place != nullptr && (m_dir_picker_path == place->path
                                                   || m_dir_picker_path.rfind(place->path + "/", 0) == 0);
            const bool focus = m_fb_column == 0 && m_fb_place == i;
            ImGui::SetCursorScreenPos(ia);
            ImGui::PushID(i);
            const bool clicked = ImGui::InvisibleButton("place", ImVec2(ib.x - ia.x, ib.y - ia.y));
            ImGui::PopID();
            if (ImGui::IsItemHovered() && ImGui::GetIO().MouseDelta.x != 0.0f) { m_fb_column = 0; m_fb_place = i; }
            if (find) {
                list->AddRectFilled(ia, ib, ui::with_alpha(p.accent, focus ? 0.95f : 0.22f), kit.px(10.0f));
            } else if (focus) {
                list->AddRectFilled(ia, ib, p.panel, kit.px(10.0f));
                list->AddRect(ia, ib, ui::with_alpha(p.accent, 0.95f), kit.px(10.0f), 0, kit.px(2.0f));
            } else if (here) {
                list->AddRectFilled(ia, ib, ui::with_alpha(p.panel, 0.7f), kit.px(10.0f));
            }
            const ImU32 ink = find ? (focus ? p.on_accent : p.accent) : (focus || here ? p.text : p.muted);
            kit.icon(list, find ? ui::Kit::Icon::Reload : place->icon, ImVec2(ia.x + kit.px(22.0f), (ia.y + ib.y) * 0.5f),
                     kit.px(15.0f), ink, std::max(kit.stroke(), kit.px(1.3f)));
            const std::string label = find ? std::string(tr("Find my ROMs")) : kit.fitted(place->label, ib.x - ia.x - kit.px(52.0f));
            list->AddText(ImVec2(ia.x + kit.px(42.0f), ia.y + (item_h - fs_) * 0.5f), ink, label.c_str());
            if (clicked || (focus && k_open)) {
                if (find) {
                    start_rom_search();
                } else {
                    m_dir_picker_path = place->path;
                    folder_browser_list();
                    m_fb_column = 1;
                }
            }
            y += item_h + kit.px(4.0f) + (find ? kit.px(10.0f) : 0.0f);
        }
        if (m_fb_places.empty()) {
            list->AddText(font, kit.small(), ImVec2(x + kit.px(10.0f), y), p.faint, tr("No drives found"));
        }
    }

    // -- the folder list, or the search's results ---------------------------------------
    const ImVec2 la(a.x + pad + side_w, top);
    const ImVec2 lb(b.x - pad, bottom - kit.px(8.0f));
    list->AddRectFilled(la, lb, ui::mix(p.backdrop, p.panel, 0.55f), kit.px(14.0f));
    list->AddRect(la, lb, ui::with_alpha(p.edge, 0.7f), kit.px(14.0f), 0, kit.stroke());
    const float lpad = kit.px(18.0f);

    if (scan && (!scan->done || m_fb_results)) {
        // Searching, then what was found.
        float y = la.y + lpad;
        if (!scan->done) {
            const std::string msg = trf("Searching your drives... %d folders looked at", scan->visited.load());
            list->AddText(font, fs_ * 1.2f, ImVec2(la.x + lpad, y), p.text, msg.c_str());
            const float t  = static_cast<float>(ImGui::GetTime());
            const float bw = lb.x - la.x - lpad * 2.0f;
            const float bx = la.x + lpad, by = y + fs_ * 1.2f + kit.px(18.0f);
            list->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + kit.px(6.0f)), p.edge, kit.px(3.0f));
            const float seg = bw * 0.3f, off = std::fmod(t * 0.6f, 1.3f) * bw - seg;
            list->AddRectFilled(ImVec2(std::max(bx, bx + off), by), ImVec2(std::min(bx + bw, bx + off + seg), by + kit.px(6.0f)),
                                p.accent, kit.px(3.0f));
            if (k_back || k_quit) scan->cancel = true;
        } else {
            std::array<std::string, 3> dirs;
            std::array<int, 3>         counts{};
            {
                std::lock_guard<std::mutex> g(scan->lock);
                dirs   = scan->best_dir;
                counts = scan->best_count;
            }
            const int total = counts[0] + counts[1] + counts[2];
            list->AddText(font, fs_ * 1.2f, ImVec2(la.x + lpad, y), p.text,
                          total > 0 ? tr("Found your games:") : tr("No ROM sets were found."));
            y += fs_ * 1.2f + kit.px(16.0f);
            if (total == 0) {
                list->AddText(font, fs_, ImVec2(la.x + lpad, y), p.muted,
                              tr("Copy the .zip sets (named as in MAME) to a USB drive, plug it in and search again, or pick the folder by hand."),
                              nullptr, lb.x - la.x - lpad * 2.0f);
            }
            for (int i = 0; i < 3 && total > 0; ++i) {
                const ImVec2 ca(la.x + lpad, y), cb(lb.x - lpad, y + kit.px(64.0f));
                list->AddRectFilled(ca, cb, p.panel, kit.px(10.0f));
                char head[64];
                std::snprintf(head, sizeof head, "Model %d", i + 1);
                list->AddText(font, fs_ * 1.1f, ImVec2(ca.x + kit.px(16.0f), ca.y + kit.px(10.0f)), p.text, head);
                const std::string n = counts[i] > 0 ? trf("%d games", counts[i]) : std::string(tr("none found"));
                const float nw = ImGui::CalcTextSize(n.c_str()).x;
                list->AddText(ImVec2(cb.x - kit.px(16.0f) - nw, ca.y + kit.px(12.0f)), counts[i] > 0 ? p.good : p.faint, n.c_str());
                if (counts[i] > 0) {
                    list->AddText(font, kit.small(), ImVec2(ca.x + kit.px(16.0f), ca.y + kit.px(38.0f)), p.muted,
                                  kit.fitted(dirs[static_cast<usize>(i)], cb.x - ca.x - kit.px(32.0f)).c_str());
                }
                y += kit.px(72.0f);
            }
            if (total > 0) {
                const char* use_lbl = tr("Use these folders");
                const ImVec2 bs = kit.button_size(use_lbl);
                const bool clicked = kit.button_at(use_lbl, ImVec2(la.x + lpad, y + kit.px(6.0f)), ui::Kit::Tone::Primary);
                if (clicked || k_use || k_open) {
                    if (counts[0] > 0) config.model1_rom_dir = dirs[0];
                    if (counts[1] > 0) config.model2_rom_dir = dirs[1];
                    if (counts[2] > 0) config.model3_rom_dir = dirs[2];
                    SM2_INFO("gui: ROM search applied (m1='%s', m2='%s', m3='%s')", config.model1_rom_dir.c_str(),
                             config.model2_rom_dir.c_str(), config.model3_rom_dir.c_str());
                    m_rescan_requested = true;
                    m_flush_save       = true;
                    close              = true;
                }
                static_cast<void>(bs);
            }
            if (k_back) {
                m_fb_scan.reset();
                m_fb_results = false;
            }
        }
    } else {
        // Where we are, and what it holds.
        const std::string where = kit.fitted(m_dir_picker_path, lb.x - la.x - lpad * 2.0f);
        list->AddText(font, kit.small(), ImVec2(la.x + lpad, la.y + kit.px(14.0f)), p.muted, where.c_str());
        std::string held;
        ImU32       held_col = p.faint;
        if (m_fb_unreadable) {
            held     = tr("This folder cannot be read.");
            held_col = p.bad;
        } else if (rom_target) {
            const int known = m_fb_counts[1] + m_fb_counts[2] + m_fb_counts[3];
            if (known > 0) {
                held = trf("%d games here", known);
                char parts[96] = "";
                for (int i = 1; i <= 3; ++i) {
                    if (m_fb_counts[static_cast<usize>(i)] == 0) continue;
                    char one[32];
                    std::snprintf(one, sizeof one, "%sModel %d: %d", parts[0] ? ", " : "", i, m_fb_counts[static_cast<usize>(i)]);
                    std::strncat(parts, one, sizeof parts - std::strlen(parts) - 1);
                }
                held += std::string("  (") + parts + ")";
                held_col = p.good;
            } else if (m_fb_counts[0] > 0) {
                held = trf("%d archives here, but none is a known Model 1, 2 or 3 set", m_fb_counts[0]);
                held_col = p.warn;
            } else {
                held = tr("No games in this folder");
            }
        }
        list->AddText(ImVec2(la.x + lpad, la.y + kit.px(32.0f)), held_col, held.c_str());

        // The rows: the parent, then the folders.
        const int   rows  = (has_parent ? 1 : 0) + static_cast<int>(m_fb_dirs.size());
        const float row_h = kit.px(38.0f);
        const ImVec2 ra(la.x + kit.px(6.0f), la.y + kit.px(62.0f));
        const ImVec2 rb(lb.x - kit.px(6.0f), lb.y - kit.px(6.0f));
        m_fb_row = std::clamp(m_fb_row, 0, std::max(0, rows - 1));
        const int visible = std::max(1, static_cast<int>((rb.y - ra.y) / row_h));
        if (m_fb_row < m_fb_first) m_fb_first = m_fb_row;
        if (m_fb_row >= m_fb_first + visible) m_fb_first = m_fb_row - visible + 1;
        m_fb_first = std::clamp(m_fb_first, 0, std::max(0, rows - visible));
        if (ImGui::IsMouseHoveringRect(ra, rb) && ImGui::GetIO().MouseWheel != 0.0f) {
            m_fb_first = std::clamp(m_fb_first - static_cast<int>(ImGui::GetIO().MouseWheel * 3.0f), 0, std::max(0, rows - visible));
        }
        ImGui::PushClipRect(ra, rb, true);
        int open_row = -1;
        for (int r = m_fb_first; r < std::min(rows, m_fb_first + visible); ++r) {
            const bool parent_row = has_parent && r == 0;
            const std::string& name = parent_row ? std::string() : m_fb_dirs[static_cast<usize>(r - (has_parent ? 1 : 0))];
            const ImVec2 ia(ra.x, ra.y + static_cast<float>(r - m_fb_first) * row_h);
            const ImVec2 ib(rb.x, ia.y + row_h - kit.px(3.0f));
            const bool focus = m_fb_column == 1 && m_fb_row == r;
            ImGui::SetCursorScreenPos(ia);
            ImGui::PushID(1000 + r);
            if (ImGui::InvisibleButton("row", ImVec2(ib.x - ia.x, ib.y - ia.y))) open_row = r;
            ImGui::PopID();
            if (ImGui::IsItemHovered() && ImGui::GetIO().MouseDelta.x != 0.0f) { m_fb_column = 1; m_fb_row = r; }
            if (focus) {
                list->AddRectFilled(ia, ib, p.panel, kit.px(8.0f));
                list->AddRect(ia, ib, ui::with_alpha(p.accent, 0.9f), kit.px(8.0f), 0, kit.px(1.5f));
            }
            const ImVec2 ic(ia.x + kit.px(20.0f), (ia.y + ib.y) * 0.5f);
            if (parent_row) {
                // An arrow up.
                const ImU32 ink = focus ? p.text : p.muted;
                const float h = kit.px(7.0f), t = kit.px(1.6f);
                list->AddLine(ImVec2(ic.x, ic.y + h), ImVec2(ic.x, ic.y - h), ink, t);
                list->AddLine(ImVec2(ic.x - h * 0.7f, ic.y - h * 0.3f), ImVec2(ic.x, ic.y - h), ink, t);
                list->AddLine(ImVec2(ic.x + h * 0.7f, ic.y - h * 0.3f), ImVec2(ic.x, ic.y - h), ink, t);
                list->AddText(ImVec2(ia.x + kit.px(40.0f), ia.y + (row_h - fs_) * 0.5f - kit.px(1.0f)), focus ? p.text : p.muted,
                              tr("Up one level"));
            } else {
                kit.icon(list, ui::Kit::Icon::Folder, ic, kit.px(15.0f), focus ? p.accent : p.muted, kit.px(1.4f));
                list->AddText(ImVec2(ia.x + kit.px(40.0f), ia.y + (row_h - fs_) * 0.5f - kit.px(1.0f)), focus ? p.text : p.muted,
                              kit.fitted(name, ib.x - ia.x - kit.px(52.0f)).c_str());
            }
        }
        ImGui::PopClipRect();
        if (rows == 0) {
            list->AddText(font, kit.small(), ImVec2(ra.x + kit.px(14.0f), ra.y + kit.px(8.0f)), p.faint, tr("No folders inside"));
        }

        // Moving, opening, going up.
        if (m_fb_column == 1) {
            if (k_down && rows > 0) m_fb_row = std::min(m_fb_row + 1, rows - 1);
            if (k_up) m_fb_row = std::max(m_fb_row - 1, 0);
            if (k_left) m_fb_column = 0;
            if (k_open && rows > 0) open_row = m_fb_row;
        } else {
            if (k_down) m_fb_place = std::min(m_fb_place + 1, n_places - 1);
            if (k_up) m_fb_place = std::max(m_fb_place - 1, 0);
            if (k_right) m_fb_column = 1;
        }
        const auto go_up = [&] {
            if (!has_parent) return;
            const std::string from = current.filename().string();
            m_dir_picker_path = current.parent_path().string();
            folder_browser_list();
            // Keep the folder we came from under the cursor.
            for (usize i = 0; i < m_fb_dirs.size(); ++i) {
                if (m_fb_dirs[i] == from) m_fb_row = static_cast<int>(i) + 1;
            }
        };
        if (open_row >= 0) {
            if (has_parent && open_row == 0) {
                go_up();
            } else {
                m_dir_picker_path = (current / m_fb_dirs[static_cast<usize>(open_row - (has_parent ? 1 : 0))]).string();
                folder_browser_list();
            }
        } else if (k_back) {
            if (has_parent) go_up(); else close = true;
        }
        if (k_use && !m_fb_unreadable) use_folder(m_dir_picker_path);
        if (k_find && rom_target) start_rom_search();
    }
    if (k_quit && !(scan && !scan->done)) close = true;

    // -- foot: buttons for the mouse, hints for the pad --------------------------------
    {
        const float cy = bottom + foot_h * 0.5f;
        const char* use_lbl = tr("Use this folder");
        const char* cancel_lbl = tr("Cancel");
        const ImVec2 us = kit.button_size(use_lbl);
        // From the state as it is now, after this frame's keys.
        const bool browsing = !(m_fb_scan && (!m_fb_scan->done || m_fb_results));
        if (browsing && kit.button_at(use_lbl, ImVec2(a.x + pad, cy - us.y * 0.5f), ui::Kit::Tone::Primary) && !m_fb_unreadable) {
            use_folder(m_dir_picker_path);
        }
        const ImVec2 cs = kit.button_size(cancel_lbl);
        if (kit.button_at(cancel_lbl, ImVec2(a.x + pad + (browsing ? us.x + kit.px(8.0f) : 0.0f), cy - cs.y * 0.5f))) {
            if (scan) scan->cancel = true;
            close = true;
        }
        std::vector<pad::Hint> hints;
        if (browsing) {
            hints = {{{pad::Glyph::Cross}, tr("Open")},
                     {{pad::Glyph::Square}, tr("Use this folder")},
                     {{pad::Glyph::Circle}, tr("Up")},
                     {{pad::Glyph::Triangle}, tr("Cancel")}};
            if (rom_target) hints.insert(hints.begin(), {{pad::Glyph::R1}, tr("Find my ROMs")});
        } else if (m_fb_results) {
            hints = {{{pad::Glyph::Square}, tr("Use these folders")}, {{pad::Glyph::Circle}, tr("Back")},
                     {{pad::Glyph::Triangle}, tr("Cancel")}};
        } else {
            hints = {{{pad::Glyph::Circle}, tr("Stop")}};
        }
        pad::hints_row(list, font, kit.px(0.8f), b.x - pad, cy, hints, p.text);
    }

    if (close) {
        if (scan) scan->cancel = true;
        m_fb_scan.reset();
        m_dir_picker_target  = DirPickerTarget::None;
        m_folder_closed_frame = ImGui::GetFrameCount();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

}  // namespace sm2::osd
