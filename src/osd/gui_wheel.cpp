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
// The game list as a cover wheel: a carousel with weight, after the "Cover
// Wheel" design of BlackBearReloaded's ps5-homebrew-ui (GPL-3.0-or-later, as
// drawn in mihawk-99/PS5_VKHomebrewUI's src/concepts/carousel.cpp). Redrawn
// here with ImGui's draw lists, so it runs wherever Keisho does.
//
// The wheel has a position and a velocity: the stick scrubs it, it coasts and
// a spring snaps it to a cover; the ends stretch and bounce. Covers are placed,
// sized and lit by their distance from the centre and drawn far to near, with
// a reflection on the floor. The caption waits for the wheel to settle, so
// fast scrubbing never strobes text. Cross lifts the centred cover beside a
// frosted details panel, and Cross again plays it.

#include "osd/gui.h"

#include "core/brand.h"

#include "osd/i18n.h"
#include "osd/pad_hints.h"
#include "osd/ui/theme.h"

#include <imgui.h>
#include <imgui_internal.h>  // ImGui::GetKeyData, for the stick's analogue value

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace sm2::osd {
namespace {

using i18n::tr;

// -- the look ------------------------------------------------------------------
// Fixed colours, the design's own night-blue glass; the theme picks the
// settings' colours, the wheel keeps its stage.
constexpr ImU32 kSkyTop      = IM_COL32(16, 30, 66, 255);
constexpr ImU32 kSkyBottom   = IM_COL32(5, 9, 20, 255);
constexpr ImU32 kGlow        = IM_COL32(46, 86, 170, 120);
constexpr ImU32 kInk         = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kInkSoft     = IM_COL32(178, 186, 206, 255);
constexpr ImU32 kInkFaint    = IM_COL32(150, 160, 186, 200);
constexpr ImU32 kAccent      = IM_COL32(63, 208, 245, 255);
constexpr ImU32 kGold        = IM_COL32(245, 196, 94, 255);
constexpr ImU32 kGlassFill   = IM_COL32(18, 24, 48, 225);
constexpr ImU32 kGlassEdge   = IM_COL32(255, 255, 255, 34);
constexpr ImU32 kTileFill    = IM_COL32(38, 44, 68, 235);
constexpr ImU32 kGlyphFill   = IM_COL32(38, 46, 76, 255);
constexpr ImU32 kGlyphEdge   = IM_COL32(120, 132, 168, 160);

[[nodiscard]] float ease_out(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

[[nodiscard]] ImU32 hsv(float h, float s, float v, float a = 1.0f)
{
    float r = 0, g = 0, b = 0;
    ImGui::ColorConvertHSVtoRGB(h - std::floor(h), s, v, r, g, b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a));
}

[[nodiscard]] unsigned hash_name(const std::string& s)
{
    unsigned h = 2166136261u;
    for (unsigned char c : s) {
        h = (h ^ c) * 16777619u;
    }
    return h;
}

/// A radial gradient: `inner` at the centre fading to `outer` at the rim of
/// an ellipse, as one triangle fan with per-vertex colour.
void radial_gradient(ImDrawList* list, ImVec2 centre, ImVec2 radius, ImU32 inner, ImU32 outer, int segments = 48)
{
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    list->PrimReserve(segments * 3, segments + 1);
    const ImDrawIdx base = static_cast<ImDrawIdx>(list->_VtxCurrentIdx);
    list->PrimWriteVtx(centre, uv, inner);
    for (int i = 0; i < segments; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(segments) * 6.2831853f;
        list->PrimWriteVtx(ImVec2(centre.x + std::cos(a) * radius.x, centre.y + std::sin(a) * radius.y), uv, outer);
    }
    for (int i = 0; i < segments; ++i) {
        list->PrimWriteIdx(base);
        list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
        list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % segments));
    }
}

/// Text with extra space between the letters, for the small capitals.
void spaced_text(ImDrawList* list, ImFont* font, float size, ImVec2 at, ImU32 colour, const char* text,
                 float spacing, bool centred)
{
    float width = 0.0f;
    for (const char* c = text; *c != '\0'; ++c) {
        width += font->CalcTextSizeA(size, FLT_MAX, 0.0f, c, c + 1).x + spacing;
    }
    width -= spacing;
    float x = centred ? at.x - width * 0.5f : at.x;
    for (const char* c = text; *c != '\0'; ++c) {
        list->AddText(font, size, ImVec2(x, at.y), colour, c, c + 1);
        x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, c, c + 1).x + spacing;
    }
}

void centred_text(ImDrawList* list, ImFont* font, float size, float centre_x, float y, ImU32 colour,
                  const std::string& text)
{
    const ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str());
    list->AddText(font, size, ImVec2(centre_x - sz.x * 0.5f, y), colour, text.c_str());
}

/// Text cut to `width` with an ellipsis.
[[nodiscard]] std::string fit_text(ImFont* font, float size, const std::string& text, float width)
{
    if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x <= width) {
        return text;
    }
    std::string cut = text;
    while (!cut.empty() && font->CalcTextSizeA(size, FLT_MAX, 0.0f, (cut + "...").c_str()).x > width) {
        cut.pop_back();
    }
    return cut + "...";
}

}  // namespace

namespace pad {

/// A DualSense button, as the hints draw it.
void glyph(ImDrawList* list, ImFont* font, Glyph glyph, ImVec2 c, float r)
{
    const float t = std::max(1.5f, r * 0.16f);
    switch (glyph) {
    case Glyph::Cross:
    case Glyph::Circle:
    case Glyph::Triangle:
    case Glyph::Square: {
        list->AddCircleFilled(c, r, kGlyphFill);
        const float s = r * 0.42f;
        if (glyph == Glyph::Cross) {
            const ImU32 col = IM_COL32(124, 168, 255, 255);
            list->AddLine(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), col, t);
            list->AddLine(ImVec2(c.x - s, c.y + s), ImVec2(c.x + s, c.y - s), col, t);
        } else if (glyph == Glyph::Circle) {
            list->AddCircle(c, s, IM_COL32(255, 106, 140, 255), 0, t);
        } else if (glyph == Glyph::Triangle) {
            list->AddTriangle(ImVec2(c.x, c.y - s), ImVec2(c.x + s * 1.05f, c.y + s * 0.75f),
                              ImVec2(c.x - s * 1.05f, c.y + s * 0.75f), IM_COL32(64, 224, 184, 255), t);
        } else {
            list->AddRect(ImVec2(c.x - s * 0.85f, c.y - s * 0.85f), ImVec2(c.x + s * 0.85f, c.y + s * 0.85f),
                          IM_COL32(232, 140, 232, 255), 0.0f, 0, t);
        }
        break;
    }
    case Glyph::LStick:
        list->AddCircleFilled(c, r, kGlyphFill);
        list->AddCircle(c, r * 0.72f, kGlyphEdge, 0, t);
        centred_text(list, font, r * 0.95f, c.x, c.y - r * 0.52f, kInk, "L");
        break;
    case Glyph::DPad: {
        list->AddCircleFilled(c, r, kGlyphFill);
        const float a = r * 0.62f, b = r * 0.22f;
        list->AddRectFilled(ImVec2(c.x - a, c.y - b), ImVec2(c.x + a, c.y + b), kInk, b * 0.4f);
        list->AddRectFilled(ImVec2(c.x - b, c.y - a), ImVec2(c.x + b, c.y + a), kInk, b * 0.4f);
        break;
    }
    case Glyph::L1:
    case Glyph::R1:
    case Glyph::L2:
    case Glyph::R2: {
        const char* label = glyph == Glyph::L1 ? "L1" : glyph == Glyph::R1 ? "R1" : glyph == Glyph::L2 ? "L2" : "R2";
        const ImVec2 a(c.x - r * 1.05f, c.y - r * 0.78f), b(c.x + r * 1.05f, c.y + r * 0.78f);
        list->AddRectFilled(a, b, kGlyphFill, r * 0.3f);
        list->AddRect(a, b, kGlyphEdge, r * 0.3f, 0, std::max(1.0f, t * 0.6f));
        centred_text(list, font, r * 0.82f, c.x, c.y - r * 0.46f, kInk, label);
        break;
    }
    }
}

/// The hints row, right-aligned at `right`: each a glyph run and its action.
void hints_row(ImDrawList* list, ImFont* font, float u, float right, float y, const std::vector<Hint>& hints,
               ImU32 ink)
{
    const float r    = 13.0f * u;
    const float size = 18.0f * u;
    const float gap  = 28.0f * u;
    float width = 0.0f;
    for (const Hint& h : hints) {
        width += static_cast<float>(h.glyphs.size()) * (2.0f * r + 4.0f * u) + 6.0f * u
               + font->CalcTextSizeA(size, FLT_MAX, 0.0f, h.label.c_str()).x + gap;
    }
    width -= gap;
    float x = right - width;
    for (const Hint& h : hints) {
        for (Glyph g : h.glyphs) {
            glyph(list, font, g, ImVec2(x + r, y), r);
            x += 2.0f * r + 4.0f * u;
        }
        x += 6.0f * u;
        list->AddText(font, size, ImVec2(x, y - size * 0.55f), ink, h.label.c_str());
        x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, h.label.c_str()).x + gap;
    }
}

}  // namespace pad

namespace {

using pad::Glyph;
using pad::hints_row;

/// Where a cover sits for a distance `d` (in covers) from the centre: its
/// horizontal offset and scale, in the design's 720-line units.
[[nodiscard]] float cover_offset(float d)
{
    const float a = std::fabs(d);
    const float off = 255.0f * std::min(a, 1.0f) + 195.0f * std::log1p(std::max(a - 1.0f, 0.0f));
    return d < 0.0f ? -off : off;
}

[[nodiscard]] float cover_scale(float d)
{
    const float a = std::fabs(d);
    return 0.36f + 0.64f / (1.0f + 1.3f * std::pow(a, 1.4f));
}

}  // namespace

// The artwork of an entry, uploaded on first need (gui.cpp's loader).
// Declared in gui.h; defined in gui.cpp beside the grid's loader.

void Gui::draw_picker_wheel(Config& config)
{
    poll_scraper_and_load_metadata();
    if (!SDL_CursorVisible()) {
        SDL_ShowCursor();
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                                     | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus
                                     | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoScrollWithMouse
                                     | ImGuiWindowFlags_NoBackground;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (!ImGui::Begin("##picker_wheel", nullptr, flags)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }
    ImDrawList*    list = ImGui::GetWindowDrawList();
    const ImGuiIO& io   = ImGui::GetIO();
    ImFont*        font = ImGui::GetFont();
    const ImVec2   o    = viewport->WorkPos;
    const ImVec2   sz   = viewport->WorkSize;
    // The design's 1280x720 grid, as large as fits and centred: ox, oy is its
    // corner. The stage itself fills the whole window.
    const float u  = std::min(sz.y / 720.0f, sz.x / 1280.0f);
    const float cx = o.x + sz.x * 0.5f;
    const float ox = cx - 640.0f * u;
    const float oy = o.y + sz.y * 0.5f - 360.0f * u;
    const float dt = std::clamp(io.DeltaTime, 0.0f, 0.05f);

    // -- the stage --------------------------------------------------------------
    // The system's own backdrop, dimmed under the covers; the night sky when
    // every system is shown.
    if (m_picker_system >= 1 && m_picker_system <= kSystemCount) {
        draw_system_backdrop(list, m_picker_system - 1, 1.0f, 0.62f);
    } else {
        list->AddRectFilledMultiColor(o, ImVec2(o.x + sz.x, o.y + sz.y), kSkyTop, kSkyTop, kSkyBottom, kSkyBottom);
        radial_gradient(list, ImVec2(cx, oy + 120.0f * u), ImVec2(sz.x * 0.55f, 420.0f * u), kGlow,
                        IM_COL32(46, 86, 170, 0));
    }
    radial_gradient(list, ImVec2(cx, oy + 700.0f * u), ImVec2(sz.x * 0.6f, 260.0f * u),
                    IM_COL32(0, 0, 0, 120), IM_COL32(0, 0, 0, 0));

    // -- the games shown: the system chosen and the search --------------------
    static constexpr std::array<const char*, 7> kSystems = {"", "Model 1", "Model 2", "Model 3", "NAOMI", "NAOMI 2", "Atomiswave"};
    std::string needle = m_picker_search;
    std::transform(needle.begin(), needle.end(), needle.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::vector<int> shown;
    for (int i = 0; i < static_cast<int>(m_picker_entries.size()); ++i) {
        const PickerEntry& e = m_picker_entries[static_cast<usize>(i)];
        if (m_picker_system != 0 && e.system != kSystems[static_cast<usize>(m_picker_system)]) continue;
        if (!needle.empty()) {
            std::string hay = e.title + " " + e.name;
            std::transform(hay.begin(), hay.end(), hay.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (hay.find(needle) == std::string::npos) continue;
        }
        shown.push_back(i);
    }
    const int n = static_cast<int>(shown.size());

    // The header: the collection and how many.
    {
        char head[128];
        const char* which = m_picker_system == 0 ? tr("Your collection") : kSystems[static_cast<usize>(m_picker_system)];
        std::string upper = which;
        std::transform(upper.begin(), upper.end(), upper.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        std::snprintf(head, sizeof head, "%s   |   %d %s", upper.c_str(), n, n == 1 ? tr("TITLE") : tr("TITLES"));
        spaced_text(list, font, 13.0f * u, ImVec2(cx, oy + 50.0f * u), kInkFaint, head, 2.2f * u, true);
    }

    // -- input --------------------------------------------------------------------
    m_wheel_frame = ImGui::GetFrameCount();
    const bool keys_ok  = !io.WantTextInput && !m_load_error.has_value() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const auto back_pressed = [&] {
        return keys_ok && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)
                           || ImGui::IsKeyPressed(ImGuiKey_Backspace, false));
    };

    // Circle (or Escape) with no details open goes back to the systems.
    bool quit_opened_now = false;
    if (!m_wheel_details && !m_pending_launch.has_value() && back_pressed()) {
        m_wheel_stage   = 0;
        m_sys_target    = static_cast<float>(std::clamp(m_picker_system - 1, 0, kSystemCount - 1));
        m_sys_pos       = m_sys_target;
        m_sys_vel       = 0.0f;
        quit_opened_now = true;
    }
    const bool input_ok = keys_ok && !quit_opened_now;
    const auto pressed = [&](ImGuiKey key, bool repeat = false) {
        return input_ok && ImGui::IsKeyPressed(key, repeat);
    };

    // L1 and R1 step among the three systems without going back.
    if (pressed(ImGuiKey_GamepadL1)) m_picker_system = (std::max(m_picker_system, 1) + kSystemCount - 2) % kSystemCount + 1;
    if (pressed(ImGuiKey_GamepadR1)) m_picker_system = std::max(m_picker_system, 1) % kSystemCount + 1;
    if (pressed(ImGuiKey_GamepadFaceUp) && !m_wheel_details) show();

    if (n == 0) {
        const char* msg = m_picker_entries.empty()
                              ? tr("No ROM archives were found in the ROM folder. Copy .zip or .7z sets there, "
                                   "or choose another folder in Settings > Paths.")
                              : tr("No games match. L1 and R1 change the system.");
        const float wrap = 640.0f * u;
        const ImVec2 tsz = font->CalcTextSizeA(18.0f * u, FLT_MAX, wrap, msg);
        list->AddText(font, 18.0f * u, ImVec2(cx - tsz.x * 0.5f, oy + 330.0f * u), kInkSoft, msg, nullptr, wrap);
        std::vector<pad::Hint> h = {{{Glyph::L1, Glyph::R1}, tr("System")}};
        if (!m_roms_fixed) h.push_back({{Glyph::Triangle}, tr("Settings")});
        h.push_back({{Glyph::Circle}, tr("Systems")});
        hints_row(list, font, u, ox + 1216.0f * u, oy + 673.0f * u, h);
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }

    // Where the selection is in the shown list; a selection from elsewhere
    // (a return from a game, a search) moves the wheel straight there.
    int sel = 0;
    for (int i = 0; i < n; ++i) {
        if (shown[static_cast<usize>(i)] == m_picker_selected) sel = i;
    }
    // A selection that is not among the games shown (it belongs to another
    // system) gives way to the first one shown, so the caption and the launch
    // name the cover in front.
    if (n > 0 && shown[static_cast<usize>(sel)] != m_picker_selected) {
        m_picker_selected = shown[static_cast<usize>(sel)];
    }
    if (!m_wheel_ready || m_wheel_count != n || m_wheel_entry != m_picker_selected) {
        if (!m_wheel_ready || m_wheel_count != n || std::lround(m_wheel_target) != sel) {
            m_wheel_pos    = static_cast<float>(sel);
            m_wheel_target = static_cast<float>(sel);
            m_wheel_vel    = 0.0f;
        }
        m_wheel_ready = true;
        m_wheel_count = n;
    }
    const float last = static_cast<float>(n - 1);

    if (!m_wheel_details) {
        // Scrub with the stick, step with the D-pad or the arrows, jump with
        // L2 and R2, roll with the mouse wheel.
        float axis = 0.0f;
        if (input_ok) {
            axis = ImGui::GetKeyData(ImGuiKey_GamepadLStickRight)->AnalogValue
                 - ImGui::GetKeyData(ImGuiKey_GamepadLStickLeft)->AnalogValue;
        }
        // The stick scrubs only once it has been seen at rest: a device that
        // reports a stick held from the start (a worn pad, or a non-gamepad
        // the system lists as one) must not spin the wheel on its own.
        if (std::fabs(axis) < 0.2f) {
            m_wheel_stick_armed = true;
        }
        if (!m_wheel_stick_armed) {
            axis = 0.0f;
        }
        int step = 0;
        if (pressed(ImGuiKey_GamepadDpadRight, true) || pressed(ImGuiKey_RightArrow, true)) step = 1;
        if (pressed(ImGuiKey_GamepadDpadLeft, true) || pressed(ImGuiKey_LeftArrow, true)) step = -1;
        if (pressed(ImGuiKey_GamepadR2, true)) step = 10;
        if (pressed(ImGuiKey_GamepadL2, true)) step = -10;
        if (ImGui::IsWindowHovered() && io.MouseWheel != 0.0f) step = io.MouseWheel > 0.0f ? -1 : 1;

        if (std::fabs(axis) > 0.25f) {
            const float a = (std::fabs(axis) - 0.25f) / 0.75f;
            m_wheel_vel = (axis > 0.0f ? 1.0f : -1.0f) * (2.0f + 16.0f * a * a);
            m_wheel_pos += m_wheel_vel * dt;
            // The ends stretch rather than stop.
            if (m_wheel_pos < 0.0f) m_wheel_pos = -0.6f * (1.0f - std::exp(m_wheel_pos / 0.6f));
            if (m_wheel_pos > last) m_wheel_pos = last + 0.6f * (1.0f - std::exp(-(m_wheel_pos - last) / 0.6f));
            m_wheel_target = std::clamp(std::round(m_wheel_pos), 0.0f, last);
            m_wheel_scrubbing = true;
        } else {
            if (m_wheel_scrubbing) {
                // Let go: coast a little, then snap.
                m_wheel_target = std::clamp(std::round(m_wheel_pos + m_wheel_vel * 0.18f), 0.0f, last);
                m_wheel_scrubbing = false;
            }
            if (step != 0) {
                const float want = std::round(m_wheel_target) + static_cast<float>(step);
                if (want < 0.0f || want > last) {
                    // At an end: a soft refusal, a nudge that springs back.
                    m_wheel_vel += (step > 0 ? 1.0f : -1.0f) * 3.0f;
                }
                m_wheel_target = std::clamp(want, 0.0f, last);
            }
            // A critically damped spring to the target.
            constexpr float k = 110.0f;
            const float     c = 2.0f * std::sqrt(k);
            m_wheel_vel += (k * (m_wheel_target - m_wheel_pos) - c * m_wheel_vel) * dt;
            m_wheel_pos += m_wheel_vel * dt;
        }
        const int now = static_cast<int>(std::clamp(std::lround(m_wheel_pos), 0L, static_cast<long>(n - 1)));
        if (now != sel) {
            sel                = now;
            m_picker_selected  = shown[static_cast<usize>(sel)];
            m_picker_art_timer = 0.0f;
            m_picker_art_index = 0;
        }
        if (pressed(ImGuiKey_GamepadFaceDown) || pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter)) {
            m_wheel_target = static_cast<float>(sel);
            m_wheel_details = true;
        }
    } else {
        // The details panel: Cross plays, Circle (or Escape) goes back.
        constexpr float k = 110.0f;
        m_wheel_vel += (k * (m_wheel_target - m_wheel_pos) - 2.0f * std::sqrt(k) * m_wheel_vel) * dt;
        m_wheel_pos += m_wheel_vel * dt;
        if (pressed(ImGuiKey_GamepadFaceDown) || pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter)) {
            m_pending_launch = m_picker_entries[static_cast<usize>(m_picker_selected)].name;
        }
        if (pressed(ImGuiKey_GamepadFaceRight) || pressed(ImGuiKey_Escape) || pressed(ImGuiKey_Backspace)) {
            m_wheel_details = false;
        }
    }
    m_wheel_entry = m_picker_selected;

    const bool settled = std::fabs(m_wheel_vel) < 0.08f && std::fabs(m_wheel_target - m_wheel_pos) < 0.03f;
    m_wheel_open_anim = std::clamp(m_wheel_open_anim + (m_wheel_details ? dt : -dt) * 4.0f, 0.0f, 1.0f);
    const float open = ease_out(m_wheel_open_anim);
    // The caption fades out at once while moving and back in once settled,
    // showing the cover it settled on.
    if (settled) {
        m_wheel_caption_entry = m_picker_selected;
        m_wheel_caption = std::min(1.0f, m_wheel_caption + dt * 5.0f);
    } else {
        m_wheel_caption = std::max(0.0f, m_wheel_caption - dt * 9.0f);
    }

    // -- the covers, far to near ----------------------------------------------
    const float base  = 300.0f * u;  // the centred cover's side
    struct Slot {
        int   index;
        float d;
    };
    std::vector<Slot> slots;
    for (int i = std::max(0, sel - 7); i <= std::min(n - 1, sel + 7); ++i) {
        slots.push_back({i, static_cast<float>(i) - m_wheel_pos});
    }
    std::sort(slots.begin(), slots.end(), [](const Slot& a, const Slot& b) { return std::fabs(a.d) > std::fabs(b.d); });

    for (const Slot& s : slots) {
        PickerEntry& entry = m_picker_entries[static_cast<usize>(shown[static_cast<usize>(s.index)])];
        const bool   centred = s.index == sel;
        const float  fade = centred ? 1.0f : 1.0f - open;
        if (fade <= 0.01f) continue;

        float scale = cover_scale(s.d);
        float x     = cx + cover_offset(s.d) * u;
        float y     = oy + 247.0f * u + (1.0f - scale) * 95.0f * u;
        if (centred && open > 0.0f) {
            // Lifted out of the row beside the panel.
            x     = x + (ox + 290.0f * u - x) * open;
            y     = y + (oy + 340.0f * u - y) * open;
            scale = scale + (1.15f - scale) * open;
        }
        const float side = base * scale;
        const ImVec2 p0(x - side * 0.5f, y - side * 0.5f), p1(x + side * 0.5f, y + side * 0.5f);
        if (p1.x < o.x || p0.x > o.x + sz.x) continue;
        const float round = 14.0f * u * scale;
        const float light = centred ? 1.0f : std::clamp(1.0f - std::fabs(s.d) * 0.22f, 0.35f, 1.0f);

        ensure_picker_art(entry);
        const bool has_art = entry.art_state == PickerEntry::Art::Loaded && !entry.art.empty()
                          && m_picker_backend != nullptr;
        const unsigned h   = hash_name(entry.name);
        const float    hue = static_cast<float>(h % 1000) / 1000.0f;

        const auto draw_face = [&](ImVec2 a, ImVec2 b, bool mirrored, float alpha) {
            if (has_art) {
                const PickerEntry::Art1& art = entry.art[0];
                void* tex = m_picker_backend->texture_imgui_id(art.handle);
                // Fill the square: crop the image's longer side.
                float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
                const float aspect = art.h > 0.0f ? art.w / art.h : 1.0f;
                if (aspect > 1.0f) {
                    const float cut = (1.0f - 1.0f / aspect) * 0.5f;
                    u0 = cut;
                    u1 = 1.0f - cut;
                } else if (aspect < 1.0f) {
                    const float cut = (1.0f - aspect) * 0.5f;
                    v0 = cut * 0.4f;  // keep the top of a tall flyer, where the logo is
                    v1 = 1.0f - cut * 1.6f;
                }
                if (mirrored) std::swap(v0, v1);
                const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ImVec4(light, light, light, alpha * fade));
                list->AddImageRounded(reinterpret_cast<ImTextureID>(tex), a, b, ImVec2(u0, v0), ImVec2(u1, v1),
                                      tint, round);
            } else {
                // A generated cover: a gradient in the set's own hue, a soft
                // disc of light and its system in the corner.
                const ImU32 top = hsv(hue, 0.55f, 0.50f * light, alpha * fade);
                const ImU32 bot = hsv(hue + 0.07f, 0.70f, 0.16f * light, alpha * fade);
                list->AddRectFilled(a, b, bot, round);
                const float inset = round * 0.3f;
                list->AddRectFilledMultiColor(ImVec2(a.x + inset, a.y + inset), ImVec2(b.x - inset, b.y - inset),
                                              mirrored ? bot : top, mirrored ? bot : top, mirrored ? top : bot,
                                              mirrored ? top : bot);
                const float w = b.x - a.x;
                if (!mirrored) {
                    // A disc of light in a lighter shade of the cover's hue.
                    const ImVec2 sun(a.x + w * 0.60f, a.y + w * 0.40f);
                    list->AddCircleFilled(sun, w * 0.34f, hsv(hue + 0.06f, 0.30f, 0.95f * light, 0.08f * alpha * fade));
                    list->AddCircleFilled(sun, w * 0.26f, hsv(hue + 0.06f, 0.30f, 0.95f * light, 0.14f * alpha * fade));
                    list->AddCircleFilled(sun, w * 0.19f, hsv(hue + 0.06f, 0.35f, 1.00f * light, 0.85f * alpha * fade));
                    list->AddLine(ImVec2(a.x + w * 0.22f, sun.y + w * 0.24f), ImVec2(a.x + w * 0.98f, sun.y + w * 0.24f),
                                  hsv(hue + 0.06f, 0.20f, 1.0f * light, 0.55f * alpha * fade), std::max(1.0f, w * 0.012f));
                }
            }
        };

        // The reflection on the floor: the face upside down, squashed and
        // veiled by a gradient into the floor.
        {
            const float rh = side * 0.34f;
            const ImVec2 r0(p0.x, p1.y + 6.0f * u * scale), r1(p1.x, p1.y + 6.0f * u * scale + rh);
            list->PushClipRect(r0, r1, true);
            draw_face(ImVec2(r0.x, r0.y), ImVec2(r1.x, r0.y + side), true, 0.22f);
            list->PopClipRect();
            // Veiled into the floor: clear at the cover's foot, the stage's own
            // colour below, so the veil itself never shows as a block.
            const auto sky_at = [&](float yy, float alpha) {
                const float t = std::clamp((yy - o.y) / sz.y, 0.0f, 1.0f);
                return ui::with_alpha(ui::mix(kSkyTop, kSkyBottom, t), alpha);
            };
            const ImU32 top = sky_at(r0.y, 0.15f), bottom = sky_at(r1.y, 0.97f);
            list->AddRectFilledMultiColor(r0, r1, top, top, bottom, bottom);
        }

        // Shadow, face, title and the centred cover's ring.
        list->AddRectFilled(ImVec2(p0.x + 4.0f * u, p0.y + 10.0f * u), ImVec2(p1.x + 4.0f * u, p1.y + 14.0f * u),
                            IM_COL32(0, 0, 0, static_cast<int>(70 * fade)), round);
        draw_face(p0, p1, false, 1.0f);
        if (!has_art || scale > 0.5f) {
            // The title on the cover, over a darkening at its foot.
            const float foot = side * 0.38f;
            list->AddRectFilledMultiColor(ImVec2(p0.x, p1.y - foot), p1, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                          IM_COL32(0, 0, 0, static_cast<int>(170 * fade)),
                                          IM_COL32(0, 0, 0, static_cast<int>(170 * fade)));
            const float ts = std::max(10.0f, 30.0f * u * scale);
            const std::string t = fit_text(font, ts, entry.title, side - 0.16f * side);
            list->AddText(font, ts, ImVec2(p0.x + side * 0.08f, p1.y - side * 0.08f - ts),
                          ui::with_alpha(kInk, light * fade), t.c_str());
            if (!has_art && scale > 0.45f) {
                list->AddText(font, std::max(8.0f, 11.0f * u * scale), ImVec2(p0.x + side * 0.08f, p0.y + side * 0.08f),
                              ui::with_alpha(kInkSoft, 0.85f * fade), entry.system.c_str());
            }
        }
        if (centred) {
            list->AddRect(ImVec2(p0.x - 1.5f * u, p0.y - 1.5f * u), ImVec2(p1.x + 1.5f * u, p1.y + 1.5f * u),
                          IM_COL32(255, 255, 255, 230), round + 1.5f * u, 0, 2.5f * u);
        }

        // Mouse and touch: a click on a side cover turns to it, on the centre
        // opens it.
        ImGui::SetCursorScreenPos(p0);
        ImGui::PushID(s.index);
#if defined(__ANDROID__)
        const bool touch_drag = m_touch_scrolling;
#else
        const bool touch_drag = false;
#endif
        if (ImGui::InvisibleButton("##cover", ImVec2(side, side)) && !touch_drag && !quit_opened_now) {
            if (centred) {
                if (m_wheel_details) {
                    m_pending_launch = entry.name;
                } else {
                    m_wheel_details = true;
                }
            } else if (!m_wheel_details) {
                m_wheel_target = static_cast<float>(s.index);
            }
        }
        ImGui::PopID();
    }

    // -- the caption, the position and the hints ----------------------------
    const float hide = 1.0f - open;
    if (hide > 0.01f) {
        int caption_index = m_wheel_caption_entry;
        if (caption_index < 0 || caption_index >= static_cast<int>(m_picker_entries.size())) caption_index = m_picker_selected;
        const PickerEntry& e = m_picker_entries[static_cast<usize>(caption_index)];
        const float a = m_wheel_caption * hide;
        if (a > 0.01f) {
            centred_text(list, font, 44.0f * u, cx, oy + 497.0f * u, ui::with_alpha(kInk, a),
                         fit_text(font, 44.0f * u, e.title, sz.x - 160.0f * u));
            std::string line = e.system;
            if (!e.year.empty()) line += "   |   " + e.year;
            if (!e.manufacturer.empty()) line += "   |   " + e.manufacturer;
            centred_text(list, font, 18.0f * u, cx, oy + 553.0f * u, ui::with_alpha(kInkSoft, a), line);
        }

        // Where the wheel is: a dotted track with a pill, and the count.
        const float y  = oy + 611.0f * u;
        const float x0 = cx - 268.0f * u, x1 = cx + 268.0f * u;
        char num[16];
        std::snprintf(num, sizeof num, "%02d", sel + 1);
        list->AddText(font, 14.0f * u, ImVec2(x0 - 30.0f * u, y - 8.0f * u), ui::with_alpha(kInkSoft, hide), num);
        std::snprintf(num, sizeof num, "%02d", n);
        list->AddText(font, 14.0f * u, ImVec2(x1 + 14.0f * u, y - 8.0f * u), ui::with_alpha(kInkSoft, hide), num);
        const int dots = std::min(n, 24);
        for (int i = 0; i < dots; ++i) {
            const float t = dots > 1 ? static_cast<float>(i) / static_cast<float>(dots - 1) : 0.5f;
            list->AddCircleFilled(ImVec2(x0 + (x1 - x0) * t, y), 1.6f * u, ui::with_alpha(IM_COL32(110, 122, 158, 255), hide));
        }
        const float t  = n > 1 ? std::clamp(m_wheel_pos / last, 0.0f, 1.0f) : 0.5f;
        const float px = x0 + (x1 - x0) * t;
        list->AddRectFilled(ImVec2(px - 15.0f * u, y - 5.0f * u), ImVec2(px + 15.0f * u, y + 5.0f * u),
                            ui::with_alpha(kAccent, hide), 5.0f * u);

        std::vector<pad::Hint> h = {{{Glyph::LStick}, tr("Spin")},
                                    {{Glyph::DPad}, tr("Step")},
                                    {{Glyph::L1, Glyph::R1}, tr("System")},
                                    {{Glyph::Cross}, tr("Open")}};
        if (!m_roms_fixed) h.push_back({{Glyph::Triangle}, tr("Settings")});
        h.push_back({{Glyph::Circle}, tr("Systems")});
        hints_row(list, font, u, ox + 1216.0f * u, oy + 673.0f * u, h);
    }

    // -- the details panel ------------------------------------------------------
    if (open > 0.01f) {
        const PickerEntry& e = m_picker_entries[static_cast<usize>(m_picker_selected)];
        const float  slide = (1.0f - open) * 60.0f * u;
        const ImVec2 a(ox + 508.0f * u + slide, oy + 140.0f * u), b(ox + 1215.0f * u + slide, oy + 540.0f * u);
        list->AddRectFilled(ImVec2(a.x + 6.0f * u, a.y + 14.0f * u), ImVec2(b.x + 6.0f * u, b.y + 20.0f * u),
                            IM_COL32(0, 0, 0, static_cast<int>(80 * open)), 22.0f * u);
        list->AddRectFilled(a, b, ui::with_alpha(kGlassFill, open), 22.0f * u);
        list->AddRect(a, b, ui::with_alpha(kGlassEdge, open), 22.0f * u, 0, 1.2f * u);

        const float lx = a.x + 37.0f * u;
        std::string kind = e.system;
        std::transform(kind.begin(), kind.end(), kind.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        spaced_text(list, font, 13.0f * u, ImVec2(lx, a.y + 44.0f * u), ui::with_alpha(kGold, open), kind.c_str(), 2.0f * u, false);
        list->AddText(font, 40.0f * u, ImVec2(lx, a.y + 64.0f * u), ui::with_alpha(kInk, open),
                      fit_text(font, 40.0f * u, e.title, (b.x - a.x) - 74.0f * u).c_str());
        std::string sub = e.year;
        if (!e.manufacturer.empty()) sub += (sub.empty() ? "" : "   |   ") + e.manufacturer;
        list->AddText(font, 17.0f * u, ImVec2(lx, a.y + 116.0f * u), ui::with_alpha(kInkSoft, open), sub.c_str());
        if (!e.description.empty()) {
            const float wrap = (b.x - a.x) - 74.0f * u;
            // Two lines at most, cut at a word.
            const float line = 17.0f * u;
            const auto  tall = [&](const std::string& t) {
                return font->CalcTextSizeA(line, FLT_MAX, wrap, t.c_str()).y > line * 2.6f;
            };
            std::string text = e.description;
            if (tall(text)) {
                while (!text.empty() && tall(text + "...")) {
                    const size_t cut = text.find_last_of(' ');
                    if (cut == std::string::npos) {
                        text.clear();
                        break;
                    }
                    text.erase(cut);
                }
                text += "...";
            }
            list->AddText(font, 17.0f * u, ImVec2(lx, a.y + 152.0f * u), ui::with_alpha(IM_COL32(220, 226, 240, 255), open),
                          text.c_str(), nullptr, wrap);
        }

        // The facts, as tiles.
        const struct {
            const char* label;
            std::string value;
        } tiles[] = {
            {tr("SYSTEM"), e.system},
            {tr("YEAR"), e.year.empty() ? std::string("?") : e.year},
            {tr("SET"), e.name},
            {tr("MAKER"), e.manufacturer.empty() ? std::string("?") : e.manufacturer},
        };
        const float tw = 150.0f * u, th = 77.0f * u, tg = 11.0f * u;
        for (int i = 0; i < 4; ++i) {
            const ImVec2 t0(lx + static_cast<float>(i) * (tw + tg), a.y + 223.0f * u);
            list->AddRectFilled(t0, ImVec2(t0.x + tw, t0.y + th), ui::with_alpha(kTileFill, open), 12.0f * u);
            spaced_text(list, font, 11.0f * u, ImVec2(t0.x + 15.0f * u, t0.y + 14.0f * u),
                        ui::with_alpha(kInkFaint, open), tiles[i].label, 1.6f * u, false);
            list->AddText(font, 22.0f * u, ImVec2(t0.x + 15.0f * u, t0.y + 36.0f * u), ui::with_alpha(kInk, open),
                          fit_text(font, 22.0f * u, tiles[i].value, tw - 30.0f * u).c_str());
        }

        // The play button: a white pill with Cross.
        const ImVec2 b0(lx, a.y + 319.0f * u), b1(lx + 166.0f * u, a.y + 363.0f * u);
        list->AddRectFilled(ImVec2(b0.x - 3.0f * u, b0.y - 3.0f * u), ImVec2(b1.x + 3.0f * u, b1.y + 3.0f * u),
                            ui::with_alpha(IM_COL32(255, 255, 255, 50), open), 25.0f * u);
        list->AddRectFilled(b0, b1, ui::with_alpha(kInk, open), 22.0f * u);
        pad::glyph(list, font, Glyph::Cross, ImVec2(b0.x + 27.0f * u, (b0.y + b1.y) * 0.5f), 11.0f * u);
        list->AddText(font, 19.0f * u, ImVec2(b0.x + 49.0f * u, b0.y + 11.0f * u), ui::with_alpha(IM_COL32(18, 22, 40, 255), open),
                      tr("Play"));
        ImGui::SetCursorScreenPos(b0);
        if (ImGui::InvisibleButton("##play", ImVec2(b1.x - b0.x, b1.y - b0.y)) && m_wheel_details) {
            m_pending_launch = e.name;
        }

        hints_row(list, font, u, ox + 1216.0f * u, oy + 673.0f * u,
                  {{{Glyph::Cross}, tr("Play")}, {{Glyph::Circle}, tr("Back")}});
    }

    // A game was chosen: the loading screen goes up this frame, which main
    // presents before it loads the set.
    if (m_pending_launch.has_value()) {
        for (const PickerEntry& e : m_picker_entries) {
            if (e.name == *m_pending_launch) {
                draw_launch_loading(e.title);
                break;
            }
        }
    }

    static_cast<void>(config);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

}  // namespace sm2::osd

// ---------------------------------------------------------------------------
// The system wheel: Model 1, 2 and 3, each with its story, before its games
// ---------------------------------------------------------------------------

namespace sm2::osd {
namespace {

/// What the system wheel tells about a board. The facts are from the Sega
/// Retro pages on the Sega Model 1, 2 and 3 (segaretro.org).
struct SystemInfo {
    const char* key;        ///< as PickerEntry::system says it
    const char* numeral;
    const char* year;
    const char* tagline;
    const char* story;
    const char* debut;
    const char* cpu;
    const char* graphics;
    const char* power;
    const char* landmarks;
    ImU32       accent;
    ImU32       deep;       ///< the backdrop's dark tone
};

constexpr std::array<SystemInfo, 6> kSystemInfo = {{
    {"Model 1", "1", "1992", N_("Sega's first board built for 3D"),
     N_("Three years in the making at Yu Suzuki's AM2. Five Fujitsu DSPs ran Sega's own microcode for "
        "transform and lighting in hardware, something home consoles would not have for years."),
     "Virtua Racing (1992)", "NEC V60, 16 MHz", "5x Fujitsu TGP", N_("180,000 polygons/s"),
     "Virtua Racing, Virtua Fighter, Star Wars Arcade, Wing War",
     IM_COL32(240, 84, 70, 255), IM_COL32(34, 8, 10, 255)},
    {"Model 2", "2", "1993", N_("Texture-mapped polygons arrive"),
     N_("Texture mapping taken from GE Aerospace flight simulators and cut down to an arcade budget. "
        "By 1996 Sega had sold over 130,000 boards, one of the best-selling arcade systems ever."),
     "Daytona USA (1993)", "Intel i960-KB, 25 MHz", "6x Fujitsu TGP", N_("300,000 textured polygons/s"),
     "Daytona USA, Virtua Fighter 2, Virtua Cop, Sega Rally Championship, The House of the Dead",
     IM_COL32(70, 160, 255, 255), IM_COL32(6, 16, 40, 255)},
    {"Model 3", "3", "1996", N_("Years ahead of any home hardware"),
     N_("Real3D Pro-1000 graphics from Lockheed Martin's simulator lineage, with anti-aliasing, motion blur "
        "and many light sources. It debuted with Virtua Fighter 3 at the AOU Show in February 1996."),
     "Virtua Fighter 3 (1996)", "PowerPC 603e, 66 to 166 MHz", "Real3D Pro-1000", N_("Up to 6M polygons/s"),
     "Virtua Fighter 3, Scud Race, Sega Rally 2, Daytona USA 2, Star Wars Trilogy Arcade",
     IM_COL32(255, 186, 72, 255), IM_COL32(34, 20, 4, 255)},
    {"NAOMI", "1", "1998", N_("The Dreamcast's arcade sibling"),
     N_("New Arcade Operation Machine Idea: the Dreamcast's architecture with twice the main and video memory "
        "and games on cartridges, later on GD-ROM. Other makers built games for it as well, Capcom among them."),
     "The House of the Dead 2 (1998)", "Hitachi SH-4, 200 MHz", "NEC PowerVR2 (CLX2)", N_("Tile-based deferred rendering"),
     "Crazy Taxi, Marvel vs. Capcom 2, Virtua Tennis, Ikaruga, The House of the Dead 2",
     IM_COL32(255, 122, 40, 255), IM_COL32(36, 14, 2, 255)},
    {"NAOMI 2", "2", "2000", N_("Hardware transform and lighting"),
     N_("A NAOMI with a second PowerVR2 and the VideoLogic ELAN chip, which transforms and lights the geometry "
        "in hardware. It runs NAOMI games too."),
     "Virtua Fighter 4 (2001)", "Hitachi SH-4, 200 MHz", "2x PowerVR2 + ELAN T&L", N_("16 light sources per polygon"),
     "Virtua Fighter 4, Initial D Arcade Stage, Virtua Striker 3, Beach Spikers, Club Kart",
     IM_COL32(120, 200, 255, 255), IM_COL32(4, 18, 34, 255)},
    {"Atomiswave", "AW", "2003", N_("Sammy's take on the Dreamcast"),
     N_("A cartridge board by Sammy built on the Dreamcast's architecture, low in cost and easy to swap games on. "
        "SNK Playmore moved to it after the Neo Geo, and Sega took it on when it merged with Sammy in 2004."),
     "Dolphin Blue (2003)", "Hitachi SH-4, 200 MHz", "NEC PowerVR2 (CLX2)", N_("Games on swappable cartridges"),
     "Metal Slug 6, The King of Fighters XI, Fist of the North Star, Dolphin Blue, Guilty Gear Isuka",
     IM_COL32(190, 110, 255, 255), IM_COL32(20, 8, 36, 255)},
}};

/// A disc of radius `r` as a fan whose vertex colours come from `colour_at`
/// (its argument is the point, relative to the centre, in units of `r`).
template <typename F>
void shaded_disc(ImDrawList* list, ImVec2 c, float r, int segments, F colour_at)
{
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    list->PrimReserve(segments * 3, segments + 1);
    const ImDrawIdx base = static_cast<ImDrawIdx>(list->_VtxCurrentIdx);
    list->PrimWriteVtx(c, uv, colour_at(0.0f, 0.0f));
    for (int i = 0; i < segments; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(segments) * 6.2831853f;
        const float x = std::cos(a), y = std::sin(a);
        list->PrimWriteVtx(ImVec2(c.x + x * r, c.y + y * r), uv, colour_at(x, y));
    }
    for (int i = 0; i < segments; ++i) {
        list->PrimWriteIdx(base);
        list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
        list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % segments));
    }
}

/// The emblem of a board, drawn rather than loaded: a chrome ring, a face in
/// the board's colour with its own motif (Model 1 flat-shaded facets, Model 2
/// a texture-mapped sky with speed lines, Model 3 a sunburst), "MODEL" and
/// the numeral in silver, a glint across the top. `light` dims it.
void draw_emblem(ImDrawList* list, ImFont* font, int system, ImVec2 c, float r, float light)
{
    const SystemInfo& s = kSystemInfo[static_cast<usize>(std::clamp(system, 0, static_cast<int>(kSystemInfo.size()) - 1))];
    const auto dimmed = [&](ImU32 col) { return ui::mix(IM_COL32(0, 0, 0, 255), col, light); };
    const float inner = r * 0.84f;

    // Shadow under the emblem.
    list->AddCircleFilled(ImVec2(c.x + r * 0.04f, c.y + r * 0.08f), r * 1.02f, IM_COL32(0, 0, 0, 90), 64);

    // The chrome ring: bright to the top left, dark to the bottom right, with
    // a second sheen opposite, as polished metal catches two lights.
    {
        const int   n  = 96;
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        list->PrimReserve(n * 6, n * 2);
        const ImDrawIdx base = static_cast<ImDrawIdx>(list->_VtxCurrentIdx);
        for (int i = 0; i < n; ++i) {
            const float a  = static_cast<float>(i) / static_cast<float>(n) * 6.2831853f;
            const float k1 = 0.5f + 0.5f * std::cos(a + 2.356f);           // light from the top left
            const float k2 = std::pow(std::max(0.0f, std::cos(a - 0.785f)), 6.0f);  // a glint bottom right
            const float v  = std::clamp(0.28f + 0.62f * k1 * k1 + 0.45f * k2, 0.0f, 1.0f);
            const ImU32 outer_col = dimmed(ui::mix(IM_COL32(70, 74, 86, 255), IM_COL32(250, 252, 255, 255), v));
            const ImU32 inner_col = dimmed(ui::mix(IM_COL32(40, 42, 50, 255), IM_COL32(210, 214, 224, 255), 1.0f - v * 0.7f));
            const float x = std::cos(a), y = std::sin(a);
            list->PrimWriteVtx(ImVec2(c.x + x * r, c.y + y * r), uv, outer_col);
            list->PrimWriteVtx(ImVec2(c.x + x * inner, c.y + y * inner), uv, inner_col);
        }
        for (int i = 0; i < n; ++i) {
            const ImDrawIdx a0 = static_cast<ImDrawIdx>(base + i * 2), a1 = static_cast<ImDrawIdx>(base + i * 2 + 1);
            const ImDrawIdx b0 = static_cast<ImDrawIdx>(base + ((i + 1) % n) * 2);
            const ImDrawIdx b1 = static_cast<ImDrawIdx>(base + ((i + 1) % n) * 2 + 1);
            list->PrimWriteIdx(a0); list->PrimWriteIdx(b0); list->PrimWriteIdx(b1);
            list->PrimWriteIdx(a0); list->PrimWriteIdx(b1); list->PrimWriteIdx(a1);
        }
    }

    // The face, in the board's colour and with its motif.
    const ImU32 hi   = dimmed(ui::mix(s.accent, IM_COL32(255, 255, 255, 255), 0.25f));
    const ImU32 mid  = dimmed(s.accent);
    const ImU32 deep = dimmed(ui::mix(s.deep, s.accent, 0.25f));
    if (system == 0) {
        // Model 1: flat-shaded facets, each its own tone, as its polygons were.
        const int n = 14;
        const ImVec2 hub(c.x - inner * 0.18f, c.y - inner * 0.22f);
        for (int i = 0; i < n; ++i) {
            const float a0 = static_cast<float>(i) / n * 6.2831853f, a1 = static_cast<float>(i + 1) / n * 6.2831853f;
            const float facing = 0.5f + 0.5f * std::cos((a0 + a1) * 0.5f + 2.2f);
            const float jitter = static_cast<float>((i * 7) % 5) / 5.0f * 0.3f - 0.1f;
            const ImU32 col = facing + jitter > 0.5f ? ui::mix(mid, hi, std::clamp((facing + jitter - 0.5f) * 2.0f, 0.0f, 1.0f))
                                                     : ui::mix(deep, mid, std::clamp((facing + jitter) * 2.0f, 0.0f, 1.0f));
            list->AddTriangleFilled(hub, ImVec2(c.x + std::cos(a0) * inner, c.y + std::sin(a0) * inner),
                                    ImVec2(c.x + std::cos(a1) * inner, c.y + std::sin(a1) * inner), col);
        }
    } else if (system == 1) {
        // Model 2: a smooth sky, light at the top, and speed lines below.
        shaded_disc(list, c, inner, 64, [&](float, float y) { return ui::mix(hi, deep, 0.5f + 0.5f * y); });
        for (int i = 0; i < 4; ++i) {
            const float y  = 0.30f + static_cast<float>(i) * 0.14f;
            const float hw = std::sqrt(std::max(0.0f, 1.0f - y * y)) * inner;
            const float th = inner * (0.035f - 0.006f * static_cast<float>(i));
            list->AddRectFilled(ImVec2(c.x - hw, c.y + y * inner), ImVec2(c.x + hw, c.y + y * inner + th),
                                ui::with_alpha(dimmed(IM_COL32(255, 255, 255, 255)), 0.35f - 0.07f * static_cast<float>(i)));
        }
    } else {
        // Model 3: a sunburst, bright at the heart.
        const int n = 24;
        for (int i = 0; i < n; ++i) {
            const float a0 = static_cast<float>(i) / n * 6.2831853f, a1 = static_cast<float>(i + 1) / n * 6.2831853f;
            const ImU32 rim = (i % 2) == 0 ? deep : ui::mix(deep, mid, 0.55f);
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            list->PrimReserve(3, 3);
            const ImDrawIdx b = static_cast<ImDrawIdx>(list->_VtxCurrentIdx);
            list->PrimWriteVtx(c, uv, hi);
            list->PrimWriteVtx(ImVec2(c.x + std::cos(a0) * inner, c.y + std::sin(a0) * inner), uv, rim);
            list->PrimWriteVtx(ImVec2(c.x + std::cos(a1) * inner, c.y + std::sin(a1) * inner), uv, rim);
            list->PrimWriteIdx(b); list->PrimWriteIdx(static_cast<ImDrawIdx>(b + 1)); list->PrimWriteIdx(static_cast<ImDrawIdx>(b + 2));
        }
    }
    list->AddCircle(c, inner, dimmed(IM_COL32(20, 22, 30, 255)), 96, r * 0.025f);

    // "MODEL" and the numeral, silver with a dark edge.
    const auto silver_text = [&](float size, ImVec2 at, const char* text, float spacing, float bold = 0.0f) {
        // The dark edge first, then the face shaded white to silver.
        for (const ImVec2 off : {ImVec2(0, size * 0.04f), ImVec2(size * 0.03f, size * 0.05f)}) {
            float x = at.x;
            for (const char* p = text; *p != '\0'; ++p) {
                const char ch[2] = {*p, '\0'};
                list->AddText(font, size, ImVec2(x + off.x, at.y + off.y), dimmed(IM_COL32(8, 10, 18, 200)), ch);
                x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, ch).x + spacing;
            }
        }
        const int start = list->VtxBuffer.Size;
        // A heavier face for the numeral: the glyphs drawn again a hair to
        // each side.
        const int passes = bold > 0.0f ? 3 : 1;
        for (int pass = 0; pass < passes; ++pass) {
            float x = at.x + (passes == 1 ? 0.0f : static_cast<float>(pass - 1) * bold);
            for (const char* p = text; *p != '\0'; ++p) {
                const char ch[2] = {*p, '\0'};
                list->AddText(font, size, ImVec2(x, at.y), IM_COL32(255, 255, 255, 255), ch);
                x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, ch).x + spacing;
            }
        }
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(list, start, list->VtxBuffer.Size, ImVec2(at.x, at.y + size * 0.2f),
                                                      ImVec2(at.x, at.y + size * 0.95f),
                                                      dimmed(IM_COL32(255, 255, 255, 255)),
                                                      dimmed(IM_COL32(150, 158, 176, 255)));
    };
    const auto width_of = [&](float size, const char* text, float spacing) {
        float w = 0.0f;
        for (const char* p = text; *p != '\0'; ++p) {
            const char ch[2] = {*p, '\0'};
            w += font->CalcTextSizeA(size, FLT_MAX, 0.0f, ch).x + spacing;
        }
        return w - spacing;
    };
    // The NAOMI boards (the fourth card on) carry their own name, and so
    // does the Atomiswave, whose longer name and two-letter mark are smaller.
    const bool        atomiswave = system == 5;
    const char* const family     = atomiswave ? "ATOMISWAVE" : system >= 3 ? "NAOMI" : "MODEL";
    const float       ms         = r * (atomiswave ? 0.17f : 0.24f);
    const float       msp        = r * (atomiswave ? 0.03f : 0.05f);
    silver_text(ms, ImVec2(c.x - width_of(ms, family, msp) * 0.5f, c.y - r * (atomiswave ? 0.56f : 0.62f)), family, msp);
    const float ns = r * (atomiswave ? 0.74f : 1.18f);
    silver_text(ns, ImVec2(c.x - width_of(ns, s.numeral, 0.0f) * 0.5f, c.y - r * (atomiswave ? 0.24f : 0.44f)), s.numeral, 0.0f,
                ns * 0.022f);

    // A glint across the top half of the face.
    shaded_disc(list, ImVec2(c.x, c.y - inner * 0.42f), inner * 0.62f, 48, [&](float, float y) {
        return IM_COL32(255, 255, 255, static_cast<int>(std::clamp(0.5f - 0.5f * y, 0.0f, 1.0f) * 46.0f * light));
    });
}

}  // namespace

void Gui::draw_system_backdrop(ImDrawList* list, int system, float alpha, float dim)
{
    ensure_system_art();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 o  = vp->WorkPos;
    const ImVec2 sz = vp->WorkSize;
    const ImVec2 e(o.x + sz.x, o.y + sz.y);
    const SystemInfo& s = kSystemInfo[static_cast<usize>(std::clamp(system, 0, kSystemCount - 1))];
    const float u  = std::min(sz.y / 720.0f, sz.x / 1280.0f);
    const float cx = o.x + sz.x * 0.5f;
    const float oy = o.y + sz.y * 0.5f - 360.0f * u;
    const SystemArt& art = m_system_art[static_cast<usize>(std::clamp(system, 0, kSystemCount - 1))];

    if (art.handle != 0 && m_picker_backend != nullptr) {
        // The picture fills the screen, cropped to keep its centre.
        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
        const float img = art.w / std::max(1.0f, art.h), scr = sz.x / std::max(1.0f, sz.y);
        if (img > scr) {
            const float cut = (1.0f - scr / img) * 0.5f;
            u0 = cut;
            u1 = 1.0f - cut;
        } else {
            const float cut = (1.0f - img / scr) * 0.5f;
            v0 = cut;
            v1 = 1.0f - cut;
        }
        list->AddImage(reinterpret_cast<ImTextureID>(m_picker_backend->texture_imgui_id(art.handle)), o, e,
                       ImVec2(u0, v0), ImVec2(u1, v1), IM_COL32(255, 255, 255, static_cast<int>(255 * alpha)));
    } else {
        // Generated: the board's dark tone, a horizon of its colour and an
        // arcade grid running to it, the board's numeral huge behind.
        const ImU32 top = ui::mix(s.deep, IM_COL32(0, 0, 0, 255), 0.35f);
        list->AddRectFilledMultiColor(o, e, ui::with_alpha(top, alpha), ui::with_alpha(top, alpha),
                                      ui::with_alpha(s.deep, alpha), ui::with_alpha(s.deep, alpha));
        const float horizon = oy + 330.0f * u;
        radial_gradient(list, ImVec2(cx, horizon), ImVec2(sz.x * 0.7f, 260.0f * u),
                        ui::with_alpha(s.accent, 0.30f * alpha), ui::with_alpha(s.accent, 0.0f));
        ImFont*     font = ImGui::GetFont();
        const float big  = 560.0f * u;
        const ImVec2 nsz = font->CalcTextSizeA(big, FLT_MAX, 0.0f, s.numeral);
        list->AddText(font, big, ImVec2(cx + 250.0f * u - nsz.x * 0.5f, horizon - nsz.y * 0.62f),
                      ui::with_alpha(s.accent, 0.07f * alpha), s.numeral);
        const ImU32 grid = ui::with_alpha(s.accent, 0.22f * alpha);
        for (int i = -14; i <= 14; ++i) {
            const float x = cx + static_cast<float>(i) * 46.0f * u;
            list->AddLine(ImVec2(x, horizon), ImVec2(cx + (x - cx) * 6.0f, e.y), grid, 1.0f * u);
        }
        for (int i = 1; i <= 9; ++i) {
            const float t = static_cast<float>(i) / 9.0f;
            const float y = horizon + (e.y - horizon) * t * t;
            list->AddLine(ImVec2(o.x, y), ImVec2(e.x, y), ui::with_alpha(s.accent, (0.06f + 0.2f * t) * alpha), 1.0f * u);
        }
        list->AddLine(ImVec2(o.x, horizon), ImVec2(e.x, horizon), ui::with_alpha(s.accent, 0.55f * alpha), 1.5f * u);
    }
    // Darker towards the bottom, where the text sits, a little at the top
    // for the header, and overall by `dim`.
    list->AddRectFilled(o, e, IM_COL32(2, 4, 10, static_cast<int>(255 * dim * 0.6f * alpha)));
    list->AddRectFilledMultiColor(o, ImVec2(e.x, o.y + sz.y * 0.22f), IM_COL32(2, 4, 10, static_cast<int>(150 * alpha)),
                                  IM_COL32(2, 4, 10, static_cast<int>(150 * alpha)), IM_COL32(2, 4, 10, 0),
                                  IM_COL32(2, 4, 10, 0));
    list->AddRectFilledMultiColor(ImVec2(o.x, o.y + sz.y * 0.45f), e, IM_COL32(2, 4, 10, 0), IM_COL32(2, 4, 10, 0),
                                  IM_COL32(2, 4, 10, static_cast<int>(230 * alpha)),
                                  IM_COL32(2, 4, 10, static_cast<int>(230 * alpha)));
}

void Gui::draw_system_wheel(Config& config)
{
    poll_scraper_and_load_metadata();
    if (!SDL_CursorVisible()) {
        SDL_ShowCursor();
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                                     | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus
                                     | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoScrollWithMouse
                                     | ImGuiWindowFlags_NoBackground;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (!ImGui::Begin("##picker_wheel", nullptr, flags)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }
    ImDrawList*    list = ImGui::GetWindowDrawList();
    const ImGuiIO& io   = ImGui::GetIO();
    ImFont*        font = ImGui::GetFont();
    const ImVec2   o    = viewport->WorkPos;
    const ImVec2   sz   = viewport->WorkSize;
    const float u  = std::min(sz.y / 720.0f, sz.x / 1280.0f);
    const float cx = o.x + sz.x * 0.5f;
    const float ox = cx - 640.0f * u;
    const float oy = o.y + sz.y * 0.5f - 360.0f * u;
    const float dt = std::clamp(io.DeltaTime, 0.0f, 0.05f);

    // How many sets each system has.
    std::array<int, kSystemCount> counts{};
    for (const PickerEntry& e : m_picker_entries) {
        for (usize i = 0; i < kSystemInfo.size(); ++i) {
            if (e.system == kSystemInfo[i].key) ++counts[i];
        }
    }

    // -- input ------------------------------------------------------------------
    m_wheel_frame = ImGui::GetFrameCount();
    const bool keys_ok = !io.WantTextInput && !m_load_error.has_value()
                      && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const auto key = [&](ImGuiKey k, bool repeat = false) { return keys_ok && ImGui::IsKeyPressed(k, repeat); };
    const auto back_pressed = [&] {
        return key(ImGuiKey_GamepadFaceRight) || key(ImGuiKey_Escape) || key(ImGuiKey_Backspace);
    };
    const auto ok_pressed = [&] {
        return key(ImGuiKey_GamepadFaceDown) || key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter);
    };

    // "Quit Keisho?", as PSFlyCast asks it: Circle (or Escape) here brings it
    // up, Cross quits, Circle again stays. While it is up nothing else moves.
    bool quit_opened_now = false;
    if (m_wheel_quit_open) {
        if (ok_pressed()) {
            m_quit_requested  = true;
            m_wheel_quit_open = false;
        } else if (back_pressed()) {
            m_wheel_quit_open = false;
        }
    } else if (back_pressed()) {
        m_wheel_quit_open = true;
        quit_opened_now   = true;
    }
    m_wheel_quit_anim = std::clamp(m_wheel_quit_anim + (m_wheel_quit_open ? dt : -dt) * 6.0f, 0.0f, 1.0f);
    const bool input_ok = keys_ok && !m_wheel_quit_open && !quit_opened_now;
    const auto pressed  = [&](ImGuiKey k, bool repeat = false) { return input_ok && ImGui::IsKeyPressed(k, repeat); };

    if (pressed(ImGuiKey_GamepadFaceUp)) show();
    int step = 0;
    if (pressed(ImGuiKey_GamepadDpadRight, true) || pressed(ImGuiKey_RightArrow, true) || pressed(ImGuiKey_GamepadR1)) step = 1;
    if (pressed(ImGuiKey_GamepadDpadLeft, true) || pressed(ImGuiKey_LeftArrow, true) || pressed(ImGuiKey_GamepadL1)) step = -1;
    {
        // The stick, a step per push, once seen at rest.
        const float axis = input_ok ? ImGui::GetKeyData(ImGuiKey_GamepadLStickRight)->AnalogValue
                                          - ImGui::GetKeyData(ImGuiKey_GamepadLStickLeft)->AnalogValue
                                    : 0.0f;
        if (std::fabs(axis) < 0.2f) {
            m_wheel_stick_armed = true;
            m_sys_stick_held    = false;
        } else if (m_wheel_stick_armed && std::fabs(axis) > 0.6f && !m_sys_stick_held) {
            step             = axis > 0.0f ? 1 : -1;
            m_sys_stick_held = true;
        }
    }
    if (ImGui::IsWindowHovered() && io.MouseWheel != 0.0f && input_ok) step = io.MouseWheel > 0.0f ? -1 : 1;
    if (step != 0) {
        const float want = std::round(m_sys_target) + static_cast<float>(step);
        if (want < 0.0f || want > 2.0f) m_sys_vel += static_cast<float>(step) * 3.0f;
        m_sys_target = std::clamp(want, 0.0f, static_cast<float>(kSystemCount - 1));
    }
    {
        constexpr float k = 120.0f;
        m_sys_vel += (k * (m_sys_target - m_sys_pos) - 2.0f * std::sqrt(k) * m_sys_vel) * dt;
        m_sys_pos += m_sys_vel * dt;
    }
    const int sel = static_cast<int>(std::clamp(std::lround(m_sys_target), 0L, static_cast<long>(kSystemCount - 1)));
    bool enter = pressed(ImGuiKey_GamepadFaceDown) || pressed(ImGuiKey_Enter) || pressed(ImGuiKey_KeypadEnter);

    // -- the backdrops, crossfading as the wheel turns -----------------------
    {
        const float p  = std::clamp(m_sys_pos, 0.0f, static_cast<float>(kSystemCount - 1));
        const int   lo = static_cast<int>(std::floor(p));
        const int   hi = std::min(lo + 1, kSystemCount - 1);
        const float t  = p - static_cast<float>(lo);
        draw_system_backdrop(list, lo, 1.0f, 0.25f);
        if (hi != lo && t > 0.001f) draw_system_backdrop(list, hi, t, 0.25f);
    }
    const SystemInfo& si = kSystemInfo[static_cast<usize>(sel)];
    spaced_text(list, font, 13.0f * u, ImVec2(cx, oy + 44.0f * u), kInkFaint, tr("CHOOSE YOUR SYSTEM"), 2.4f * u, true);

    // -- the three boards ------------------------------------------------------
    std::array<int, kSystemCount> order = {0, 1, 2, 3, 4, 5};
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return std::fabs(static_cast<float>(a) - m_sys_pos) > std::fabs(static_cast<float>(b) - m_sys_pos);
    });
    for (const int i : order) {
        const SystemInfo& s = kSystemInfo[static_cast<usize>(i)];
        const float d     = static_cast<float>(i) - m_sys_pos;
        const float scale = 1.0f / (1.0f + 0.42f * std::fabs(d));
        const float w = 230.0f * u * scale, h = 300.0f * u * scale;
        const float x = cx + d * 300.0f * u * (1.0f - 0.12f * std::min(std::fabs(d), 1.0f));
        const float y = oy + 252.0f * u;
        const ImVec2 a(x - w * 0.5f, y - h * 0.5f), b(x + w * 0.5f, y + h * 0.5f);
        const float near  = std::clamp(1.0f - std::fabs(d), 0.0f, 1.0f);
        const bool  empty = counts[static_cast<usize>(i)] == 0;
        const float light = (0.55f + 0.45f * near) * (empty ? 0.55f : 1.0f);
        const float round = 20.0f * u * scale;

        list->AddRectFilled(ImVec2(a.x + 8.0f * u * scale, a.y + 16.0f * u * scale),
                            ImVec2(b.x + 8.0f * u * scale, b.y + 22.0f * u * scale), IM_COL32(0, 0, 0, 110), round);
        const ImU32 top = ui::mix(s.deep, s.accent, 0.55f * light);
        const ImU32 bot = ui::mix(IM_COL32(4, 6, 14, 255), s.deep, 0.8f);
        list->AddRectFilledMultiColor(ImVec2(a.x, a.y + round), ImVec2(b.x, b.y - round), top, top, bot, bot);
        list->AddRectFilled(a, ImVec2(b.x, a.y + round * 2.0f), top, round, ImDrawFlags_RoundCornersTop);
        list->AddRectFilled(ImVec2(a.x, b.y - round * 2.0f), b, bot, round, ImDrawFlags_RoundCornersBottom);
        list->AddRect(a, b, ui::with_alpha(near > 0.5f ? s.accent : kGlassEdge, 0.4f + 0.6f * near), round, 0,
                      (near > 0.5f ? 2.5f : 1.2f) * u);

        const SystemArt& logo = m_system_logo[static_cast<usize>(i)];
        if (logo.handle != 0 && m_picker_backend != nullptr) {
            // The system's badge, as large as the card allows above the year.
            const float side = 186.0f * u * scale;
            const float lw = logo.w >= logo.h ? side : side * logo.w / logo.h;
            const float lh = logo.w >= logo.h ? side * logo.h / logo.w : side;
            const ImVec2 l0(x - lw * 0.5f, a.y + 20.0f * u * scale + (side - lh) * 0.5f);
            const int    shade = static_cast<int>(255 * std::min(1.0f, light + 0.1f));
            list->AddImage(reinterpret_cast<ImTextureID>(m_picker_backend->texture_imgui_id(logo.handle)), l0,
                           ImVec2(l0.x + lw, l0.y + lh), ImVec2(0, 0), ImVec2(1, 1),
                           IM_COL32(shade, shade, shade, 255));
        } else {
            draw_emblem(list, font, i, ImVec2(x, a.y + 112.0f * u * scale), 88.0f * u * scale, std::max(light, 0.75f));
        }
        centred_text(list, font, 22.0f * u * scale, x, a.y + 222.0f * u * scale,
                     ui::with_alpha(s.accent, light), s.year);
        char games[48];
        if (empty) {
            std::snprintf(games, sizeof games, "%s", tr("No games found"));
        } else {
            std::snprintf(games, sizeof games, "%d %s", counts[static_cast<usize>(i)],
                          counts[static_cast<usize>(i)] == 1 ? tr("game") : tr("games"));
        }
        centred_text(list, font, 15.0f * u * scale, x, a.y + 258.0f * u * scale,
                     ui::with_alpha(kInkSoft, light), games);

        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##system", ImVec2(w, h)) && !m_wheel_quit_open && !quit_opened_now) {
            if (i == sel) {
                enter = true;
            } else {
                m_sys_target = static_cast<float>(i);
            }
        }
        ImGui::PopID();
    }

    // -- the story of the board in front ----------------------------------------
    {
        const float settle = std::clamp(1.0f - std::fabs(m_sys_pos - static_cast<float>(sel)) * 3.0f, 0.0f, 1.0f);
        const float lx = ox + 92.0f * u;
        const float ty = oy + 440.0f * u;
        list->AddText(font, 30.0f * u, ImVec2(lx, ty), ui::with_alpha(kInk, settle), tr(si.tagline));
        list->AddRectFilled(ImVec2(lx, ty + 44.0f * u), ImVec2(lx + 56.0f * u, ty + 47.0f * u),
                            ui::with_alpha(si.accent, settle), 2.0f * u);
        list->AddText(font, 16.0f * u, ImVec2(lx, ty + 60.0f * u), ui::with_alpha(kInkSoft, settle), tr(si.story),
                      nullptr, 600.0f * u);
        spaced_text(list, font, 11.0f * u, ImVec2(lx, ty + 150.0f * u), ui::with_alpha(si.accent, settle),
                    tr("LANDMARK GAMES"), 1.8f * u, false);
        list->AddText(font, 15.0f * u, ImVec2(lx, ty + 168.0f * u), ui::with_alpha(kInk, 0.85f * settle),
                      fit_text(font, 15.0f * u, si.landmarks, 610.0f * u).c_str());

        const struct { const char* label; const char* value; } tiles[4] = {
            {tr("DEBUT"), si.debut}, {tr("CPU"), si.cpu}, {tr("GRAPHICS"), si.graphics}, {tr("POWER"), tr(si.power)},
        };
        const float tw = 212.0f * u, th = 70.0f * u, tg = 12.0f * u;
        const float tx = ox + 1188.0f * u - tw * 2.0f - tg;
        for (int i = 0; i < 4; ++i) {
            const ImVec2 t0(tx + static_cast<float>(i % 2) * (tw + tg), ty + 6.0f * u + static_cast<float>(i / 2) * (th + tg));
            list->AddRectFilled(t0, ImVec2(t0.x + tw, t0.y + th), ui::with_alpha(kTileFill, 0.85f * settle), 12.0f * u);
            list->AddRectFilled(ImVec2(t0.x, t0.y + 14.0f * u), ImVec2(t0.x + 3.0f * u, t0.y + th - 14.0f * u),
                                ui::with_alpha(si.accent, settle), 1.5f * u);
            spaced_text(list, font, 11.0f * u, ImVec2(t0.x + 16.0f * u, t0.y + 14.0f * u),
                        ui::with_alpha(kInkFaint, settle), tiles[i].label, 1.6f * u, false);
            list->AddText(font, 17.0f * u, ImVec2(t0.x + 16.0f * u, t0.y + 36.0f * u), ui::with_alpha(kInk, settle),
                          fit_text(font, 17.0f * u, tiles[i].value, tw - 28.0f * u).c_str());
        }
    }

    // No games anywhere yet: say so, and offer the search. Not when the ROMs
    // are bundled (there is no folder to search).
    const bool no_games = counts[0] + counts[1] + counts[2] == 0;
    if (no_games && !m_roms_fixed) {
        const ImVec2 ba(cx - 330.0f * u, oy + 60.0f * u), bb(cx + 330.0f * u, oy + 96.0f * u);
        list->AddRectFilled(ba, bb, ui::with_alpha(kGlassFill, 0.92f), 20.0f * u);
        list->AddRect(ba, bb, ui::with_alpha(si.accent, 0.8f), 20.0f * u, 0, 1.5f * u);
        pad::glyph(list, font, Glyph::Square, ImVec2(ba.x + 30.0f * u, (ba.y + bb.y) * 0.5f), 12.0f * u);
        list->AddText(font, 17.0f * u, ImVec2(ba.x + 54.0f * u, ba.y + 8.0f * u), kInk,
                      tr("No games yet. Press Square to find your ROMs on a USB drive."));
        ImGui::SetCursorScreenPos(ba);
        if ((ImGui::InvisibleButton("##find_roms", ImVec2(bb.x - ba.x, bb.y - ba.y)) || pressed(ImGuiKey_GamepadFaceLeft) || pressed(ImGuiKey_F3))
            && !m_wheel_quit_open) {
            open_rom_search();
        }
    }
    std::vector<pad::Hint> hints = {{{Glyph::DPad}, tr("Choose")}, {{Glyph::Cross}, tr("Enter")}};
    if (!m_roms_fixed) hints.push_back({{Glyph::Square}, tr("Find ROMs")});
    if (!m_roms_fixed) hints.push_back({{Glyph::Triangle}, tr("Settings")});
    hints.push_back({{Glyph::Circle}, tr("Quit")});
    hints_row(list, font, u, ox + 1216.0f * u, oy + 673.0f * u, hints);
    if (!no_games && !m_roms_fixed && (pressed(ImGuiKey_GamepadFaceLeft) || pressed(ImGuiKey_F3))) open_rom_search();

    // Into the games of the board chosen, when it has any.
    if (enter && !m_wheel_quit_open) {
        if (counts[static_cast<usize>(sel)] > 0) {
            m_picker_system = sel + 1;
            m_wheel_stage   = 1;
            m_wheel_ready   = false;
            m_wheel_details = false;
        } else {
            m_sys_vel += 4.0f;  // a nudge: nothing to play there yet
        }
    }

    // -- "Quit Keisho?" ---------------------------------------------------------
    if (m_wheel_quit_anim > 0.01f) {
        const float t = ease_out(m_wheel_quit_anim);
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        fg->AddRectFilled(o, ImVec2(o.x + sz.x, o.y + sz.y), IM_COL32(2, 4, 12, static_cast<int>(170 * t)));
        const float  lift = (1.0f - t) * 24.0f * u;
        const ImVec2 a(cx - 250.0f * u, oy + 238.0f * u + lift), b(cx + 250.0f * u, oy + 482.0f * u + lift);
        fg->AddRectFilled(ImVec2(a.x + 6.0f * u, a.y + 14.0f * u), ImVec2(b.x + 6.0f * u, b.y + 20.0f * u),
                          IM_COL32(0, 0, 0, static_cast<int>(90 * t)), 22.0f * u);
        fg->AddRectFilled(a, b, ui::with_alpha(kGlassFill, t), 22.0f * u);
        fg->AddRect(a, b, ui::with_alpha(kGlassEdge, t), 22.0f * u, 0, 1.2f * u);
        spaced_text(fg, font, 13.0f * u, ImVec2(cx, a.y + 34.0f * u), ui::with_alpha(kGold, t), SM2_BRAND, 2.4f * u, true);
        centred_text(fg, font, 30.0f * u, cx, a.y + 62.0f * u, ui::with_alpha(kInk, t),
                     branded(tr("Quit PSModelX?")).c_str());
#if defined(__PROSPERO__)
        const char* where = tr("You will return to the PS5 home screen.");
#else
        const char* where = tr("The emulator will close.");
#endif
        centred_text(fg, font, 17.0f * u, cx, a.y + 110.0f * u, ui::with_alpha(kInkSoft, t), where);

        // Two pills: Cross quits (white, the main one), Circle stays.
        const float  bw = 180.0f * u, bh = 46.0f * u, gap = 18.0f * u, by = b.y - 34.0f * u - bh;
        const ImVec2 q0(cx - gap * 0.5f - bw, by), q1(cx - gap * 0.5f, by + bh);
        const ImVec2 c0(cx + gap * 0.5f, by), c1(cx + gap * 0.5f + bw, by + bh);
        fg->AddRectFilled(q0, q1, ui::with_alpha(kInk, t), bh * 0.5f);
        fg->AddRectFilled(c0, c1, ui::with_alpha(kTileFill, t), bh * 0.5f);
        fg->AddRect(c0, c1, ui::with_alpha(kGlassEdge, t), bh * 0.5f, 0, 1.2f * u);
        const float r = 12.0f * u;
        pad::glyph(fg, font, Glyph::Cross, ImVec2(q0.x + 28.0f * u, by + bh * 0.5f), r);
        pad::glyph(fg, font, Glyph::Circle, ImVec2(c0.x + 28.0f * u, by + bh * 0.5f), r);
        fg->AddText(font, 19.0f * u, ImVec2(q0.x + 52.0f * u, by + bh * 0.5f - 11.0f * u),
                    ui::with_alpha(IM_COL32(18, 22, 40, 255), t), tr("Quit"));
        fg->AddText(font, 19.0f * u, ImVec2(c0.x + 52.0f * u, by + bh * 0.5f - 11.0f * u), ui::with_alpha(kInk, t),
                    tr("Cancel"));
        // The mouse: the same two buttons.
        if (m_wheel_quit_open && !quit_opened_now && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (ImGui::IsMouseHoveringRect(q0, q1, false)) {
                m_quit_requested  = true;
                m_wheel_quit_open = false;
            } else if (ImGui::IsMouseHoveringRect(c0, c1, false) || !ImGui::IsMouseHoveringRect(a, b, false)) {
                m_wheel_quit_open = false;
            }
        }
    }

    static_cast<void>(config);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

}  // namespace sm2::osd
