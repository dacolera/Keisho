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
// The launch sequence before the game list, after the "Launch Sequence"
// design of BlackBearReloaded's ps5-homebrew-ui (GPL-3.0-or-later, as drawn in
// mihawk-99/PS5_VKHomebrewUI's src/concepts/boot.cpp): a title over a night
// sky that waits for any button, then gives way to the list. The honest
// loading screen, shown while a chosen game loads, is drawn by the cover wheel
// (draw_launch_loading below), with no made-up progress.

#include "osd/gui.h"

#include "core/brand.h"

#include "osd/i18n.h"
#include "osd/ui/theme.h"
#include "osd/updater.h"

#include <imgui.h>
#include <imgui_internal.h>  // ImGui::ShadeVertsLinearColorGradientKeepAlpha

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#ifndef SM2_VERSION
#define SM2_VERSION "?"
#endif

namespace sm2::osd {
namespace {

using i18n::tr;

constexpr ImU32 kNightTop    = IM_COL32(20, 18, 46, 255);
constexpr ImU32 kNightBottom = IM_COL32(9, 9, 24, 255);
constexpr ImU32 kGoldLight   = IM_COL32(255, 232, 168, 255);
constexpr ImU32 kInkSoft     = IM_COL32(182, 178, 204, 255);
constexpr ImU32 kInkFaint    = IM_COL32(120, 116, 150, 255);

[[nodiscard]] float hash01(unsigned v)
{
    v ^= v >> 16;
    v *= 0x7feb352dU;
    v ^= v >> 15;
    v *= 0x846ca68bU;
    v ^= v >> 16;
    return static_cast<float>(v & 0xffffff) / static_cast<float>(0xffffff);
}

void soft_disc(ImDrawList* list, ImVec2 c, ImVec2 r, ImU32 inner)
{
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    constexpr int segments = 40;
    const ImU32 outer = inner & ~IM_COL32_A_MASK;
    list->PrimReserve(segments * 3, segments + 1);
    const ImDrawIdx base = static_cast<ImDrawIdx>(list->_VtxCurrentIdx);
    list->PrimWriteVtx(c, uv, inner);
    for (int i = 0; i < segments; ++i) {
        const float a = static_cast<float>(i) / segments * 6.2831853f;
        list->PrimWriteVtx(ImVec2(c.x + std::cos(a) * r.x, c.y + std::sin(a) * r.y), uv, outer);
    }
    for (int i = 0; i < segments; ++i) {
        list->PrimWriteIdx(base);
        list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
        list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % segments));
    }
}

void spaced(ImDrawList* list, ImFont* font, float size, float centre_x, float y, ImU32 colour, const char* text,
            float spacing)
{
    float width = -spacing;
    for (const char* c = text; *c != '\0'; ++c) {
        width += font->CalcTextSizeA(size, FLT_MAX, 0.0f, c, c + 1).x + spacing;
    }
    float x = centre_x - width * 0.5f;
    for (const char* c = text; *c != '\0'; ++c) {
        list->AddText(font, size, ImVec2(x, y), colour, c, c + 1);
        x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, c, c + 1).x + spacing;
    }
}

/// The night sky: a gradient, drifting nebulae and twinkling stars.
void night_sky(ImDrawList* list, ImVec2 o, ImVec2 sz, float u, float t, float alpha)
{
    const ImU32 top = ui::with_alpha(kNightTop, alpha), bottom = ui::with_alpha(kNightBottom, alpha);
    list->AddRectFilledMultiColor(o, ImVec2(o.x + sz.x, o.y + sz.y), top, top, bottom, bottom);
    struct Cloud {
        float x, y, rx, ry, speed;
        ImU32 colour;
    };
    static const Cloud clouds[] = {
        {0.18f, 0.32f, 0.36f, 0.30f, 0.010f, IM_COL32(88, 64, 150, 70)},
        {0.80f, 0.22f, 0.30f, 0.26f, -0.008f, IM_COL32(56, 64, 140, 60)},
        {0.62f, 0.78f, 0.40f, 0.28f, 0.006f, IM_COL32(110, 70, 140, 45)},
        {0.30f, 0.86f, 0.34f, 0.22f, -0.005f, IM_COL32(60, 50, 120, 50)},
    };
    for (const Cloud& c : clouds) {
        const float dx = std::sin(t * c.speed * 6.0f) * 0.04f;
        soft_disc(list, ImVec2(o.x + (c.x + dx) * sz.x, o.y + c.y * sz.y), ImVec2(c.rx * sz.x, c.ry * sz.y),
                  ui::with_alpha(c.colour, alpha));
    }
    for (unsigned i = 0; i < 220; ++i) {
        const float x  = hash01(i * 3 + 1) * sz.x;
        const float y  = hash01(i * 3 + 2) * sz.y;
        const float s  = 0.6f + hash01(i * 3 + 3) * 1.6f;
        const float tw = 0.55f + 0.45f * std::sin(t * (0.8f + hash01(i + 999) * 2.2f) + hash01(i + 77) * 6.28f);
        const float a  = alpha * tw * (0.35f + 0.65f * hash01(i + 555));
        list->AddCircleFilled(ImVec2(o.x + x, o.y + y), s * u, IM_COL32(255, 255, 255, static_cast<int>(a * 255)));
    }
}

}  // namespace

void Gui::draw_launch_sequence(Config& config)
{
    static_cast<void>(config);
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                                     | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground
                                     | ImGuiWindowFlags_NoNavFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (!ImGui::Begin("##launch", nullptr, flags)) {
        ImGui::End();
        ImGui::PopStyleVar();
        return;
    }
    ImDrawList*    list = ImGui::GetWindowDrawList();
    const ImGuiIO& io   = ImGui::GetIO();
    ImFont*        font = ImGui::GetFont();
    const ImVec2   o    = viewport->WorkPos;
    const ImVec2   sz   = viewport->WorkSize;
    const float    u    = std::min(sz.y / 720.0f, sz.x / 1280.0f);
    const float    cx   = o.x + sz.x * 0.5f;
    const float    oy   = o.y + sz.y * 0.5f - 360.0f * u;

    m_boot_time += std::clamp(io.DeltaTime, 0.0f, 0.05f);
    const float t = m_boot_time;

    // Any button, key or click, once the title is up: a button still held
    // from starting the title (Cross on the console's home screen) does not
    // count, nor anything in the first moment.
    bool any = false;
    if (t > 0.6f && !m_boot_leaving) {
        for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !any; ++k) {
            const ImGuiKey key = static_cast<ImGuiKey>(k);
            if (key >= ImGuiKey_GamepadLStickLeft && key <= ImGuiKey_GamepadRStickDown) continue;
            if (key >= ImGuiKey_MouseLeft && key <= ImGuiKey_MouseWheelY) continue;
            any = ImGui::IsKeyPressed(key, false);
        }
        any = any || ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    }
    if (any) {
        m_boot_leaving = true;
        m_boot_leave_time = t;
    }
    // In, then out over the list once a button was pressed.
    const float fade_in = std::clamp(t / 0.8f, 0.0f, 1.0f);
    const float fade_out = m_boot_leaving ? std::clamp(1.0f - (t - m_boot_leave_time) / 0.45f, 0.0f, 1.0f) : 1.0f;
    const float alpha = fade_in * fade_out;
    if (m_boot_leaving && fade_out <= 0.0f) {
        m_boot_done = true;
    }

    night_sky(list, o, sz, u, t, fade_out);

    // The logo: the stacked PSModelX lockup (branding/boot_logo.png), with a
    // warm glow behind it. If the image is missing, a text fallback keeps the
    // splash whole: the name over the "Sega Model 1 / 2 / 3" ribbon.
    ensure_boot_logo();
    if (m_boot_logo.handle != 0 && m_picker_backend != nullptr) {
        const float  logo_h = 400.0f * u;
        const float  logo_w = logo_h * (m_boot_logo.w / std::max(1.0f, m_boot_logo.h));
        const float  cy     = oy + 268.0f * u;
        const ImVec2 p0(cx - logo_w * 0.5f, cy - logo_h * 0.5f);
        const ImVec2 p1(cx + logo_w * 0.5f, cy + logo_h * 0.5f);
        soft_disc(list, ImVec2(cx, cy), ImVec2(logo_w * 0.62f, logo_h * 0.55f),
                  ui::with_alpha(IM_COL32(255, 120, 50, 255), 0.12f * alpha));
        list->AddImage(reinterpret_cast<ImTextureID>(m_picker_backend->texture_imgui_id(m_boot_logo.handle)),
                       p0, p1, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                       IM_COL32(255, 255, 255, static_cast<int>(255 * alpha)));
    } else {
        const char*  title = SM2_BRAND;
        const float  size  = 108.0f * u;
        const ImVec2 tsz   = font->CalcTextSizeA(size, FLT_MAX, 0.0f, title);
        list->AddText(font, size, ImVec2(cx - tsz.x * 0.5f, oy + 210.0f * u), ui::with_alpha(kGoldLight, alpha), title);
        spaced(list, font, 14.0f * u, cx, oy + 404.0f * u, ui::with_alpha(IM_COL32(244, 238, 255, 255), alpha),
               "SEGA MODEL 1  /  2  /  3", 4.5f * u);
    }

    // Press any button, breathing.
    {
        const float breathe = 0.55f + 0.45f * std::sin(t * 2.6f);
        const char* press = tr("Press any button");
        const float size  = 21.0f * u;
        const ImVec2 psz  = font->CalcTextSizeA(size, FLT_MAX, 0.0f, press);
        list->AddText(font, size, ImVec2(cx - psz.x * 0.5f, oy + 560.0f * u),
                      ui::with_alpha(kInkSoft, breathe * alpha * (m_boot_leaving ? 0.0f : 1.0f)), press);
    }

    // The corners: the version, and the credit.
    {
        // Where it updates itself, the channel it follows and the build it is
        // say more than the version, which several builds share.
        char version[128];
        if (m_updater != nullptr && m_updater->supported()) {
            std::snprintf(version, sizeof version, "%s  /  v%s  /  %s", m_updater->channel().c_str(), SM2_VERSION,
                          Updater::running_build());
        } else {
            std::snprintf(version, sizeof version, "v%s", SM2_VERSION);
        }
        list->AddText(font, 13.0f * u, ImVec2(o.x + 64.0f * u, o.y + sz.y - 52.0f * u), ui::with_alpha(kInkFaint, alpha), version);
        const char* credit = SM2_BRAND " (c) 2026+ Dacolera, powered by Keisho (GPL-3.0)";
        const ImVec2 csz = font->CalcTextSizeA(13.0f * u, FLT_MAX, 0.0f, credit);
        list->AddText(font, 13.0f * u, ImVec2(o.x + sz.x - 64.0f * u - csz.x, o.y + sz.y - 52.0f * u),
                      ui::with_alpha(kInkFaint, alpha), credit);
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

void Gui::draw_launch_loading(const std::string& title)
{
    // The honest loading screen: the game's name and a bar that moves without
    // pretending to measure anything, as loading a set reports no progress.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImDrawList* list = ImGui::GetForegroundDrawList();
    ImFont*     font = ImGui::GetFont();
    const ImVec2 o  = viewport->WorkPos;
    const ImVec2 sz = viewport->WorkSize;
    const float  u  = std::min(sz.y / 720.0f, sz.x / 1280.0f);
    const float  cx = o.x + sz.x * 0.5f;
    const float  oy = o.y + sz.y * 0.5f - 360.0f * u;
    const float  t  = static_cast<float>(ImGui::GetTime());

    night_sky(list, o, sz, u, t, 1.0f);
    spaced(list, font, 13.0f * u, cx, oy + 300.0f * u, kInkFaint, tr("NOW LOADING"), 3.0f * u);
    const float  size = 40.0f * u;
    const ImVec2 tsz  = font->CalcTextSizeA(size, FLT_MAX, 0.0f, title.c_str());
    list->AddText(font, size, ImVec2(cx - tsz.x * 0.5f, oy + 326.0f * u), IM_COL32(255, 255, 255, 255), title.c_str());
    const float x0 = cx - 160.0f * u, x1 = cx + 160.0f * u, y = oy + 404.0f * u;
    list->AddRectFilled(ImVec2(x0, y - 2.0f * u), ImVec2(x1, y + 2.0f * u), IM_COL32(255, 255, 255, 40), 2.0f * u);
    const float seg = 90.0f * u;
    const float pos = std::fmod(t * 0.9f, 1.0f);
    const float a   = x0 - seg + (x1 - x0 + seg) * pos;
    list->PushClipRect(ImVec2(x0, y - 4.0f * u), ImVec2(x1, y + 4.0f * u), true);
    list->AddRectFilled(ImVec2(a, y - 2.0f * u), ImVec2(a + seg, y + 2.0f * u), IM_COL32(255, 210, 120, 255), 2.0f * u);
    list->PopClipRect();
}

}  // namespace sm2::osd
