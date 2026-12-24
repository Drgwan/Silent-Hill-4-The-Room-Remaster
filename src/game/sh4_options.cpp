// Silent Hill 4: The Room - Remaster: options glue.
//
// Opens/closes the HD options menu (sh4_hd_options.cpp, ported from SH3: Definitive
// Edition), draws the HD pause menu and small HUD notices (toasts).
#include "sh4_options.h"
#include "sh4_inventory.h"
#include "sh4_controls.h"
#include "sh4_photo.h"
#include "game_config.h"
#include "definitive_ui.h"
#include "../runtime/rt.h"

#include <SDL3/SDL.h>
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstdlib>

void sh4_hd_options_request_close(void);   // sh4_hd_options.cpp

namespace {

bool g_open = false;
bool g_from_title = false;
bool g_game_options_requested = false;

void render_text_badge(float vp_x, float vp_y, float vp_w, float vp_h, const char *text, float alpha, bool top) {
    float scale = std::clamp(vp_h / 1080.0f, 0.75f, 2.0f);
    ImFont *f = d3d12_get_sans_font();
    float size = 20.0f * scale;
    ImVec2 ts = f ? f->CalcTextSizeA(size, FLT_MAX, 0.0f, text) : ImGui::CalcTextSize(text);
    float pad = 10.0f * scale;
    ImVec2 p(vp_x + vp_w - ts.x - pad * 3.0f, top ? vp_y + pad * 2.0f : vp_y + vp_h - ts.y - pad * 3.0f);
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(p.x - pad, p.y - pad * 0.6f), ImVec2(p.x + ts.x + pad, p.y + ts.y + pad * 0.6f),
                      IM_COL32(10, 9, 9, static_cast<int>(200 * alpha)), 4.0f * scale);
    dl->AddText(f, size, p, IM_COL32(236, 228, 216, static_cast<int>(255 * alpha)), text);
}

}  // namespace

void sh4_options_open_from_title(void) {
    if (g_open) return;
    g_from_title = true;
    g_open = true;
    rt_set_mouse_capture(false);
    rt_log("Remaster options opened from the title screen");
}

void sh4_options_open_from_pause(void) {
    if (g_open) return;
    g_from_title = true;   // "from a game menu": offers Original Game Options
    g_open = true;
    rt_set_mouse_capture(false);
    rt_log("Remaster options opened from the pause menu");
}

bool sh4_options_from_title(void) { return g_open && g_from_title; }

void sh4_options_request_game_options(void) {
    if (g_from_title) g_game_options_requested = true;
}

bool sh4_options_take_game_options_request(void) {
    if (g_open || !g_game_options_requested) return false;   // wait until the HD menu has faded out
    g_game_options_requested = false;
    return true;
}

void sh4_options_toggle(void) {
    if (!g_open) {
        g_from_title = false;
        g_open = true;
        rt_set_mouse_capture(false);
        rt_log("Remaster options opened");
    } else {
        sh4_hd_options_request_close();   // fades out; the menu tick reports when it is done
    }
}

bool sh4_options_open(void) { return g_open; }

bool sh4_hud_wants_frame(void) {
    static bool dev_open_checked = false;
    if (!dev_open_checked) {  // dev/testing: SH4_OPEN_OPTIONS=1 opens the menu at launch
        dev_open_checked = true;
        if (getenv("SH4_OPEN_OPTIONS")) sh4_options_toggle();
    }
    if (g_open || modern_pause_menu_active() || modern_title_active() || modern_boot_splash_active()) return true;
    if (sh4_inventory_ui_active()) return true;
    if (sh4_photo_active()) return true;
    if (sh4_crosshair_wanted()) return true;
    if (sh4_hd_pause_enabled() && sh4_saveload_active()) return true;
    char tmp[8];
    return rt_get_toast(tmp, sizeof(tmp), nullptr);
}

void sh4_hud_render(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (sh4_photo_active()) {   // photo mode: only its own help / "saved" note
        sh4_photo_render_ui(vp_x, vp_y, vp_w, vp_h);
        return;
    }
    modern_render_boot_splash(vp_x, vp_y, vp_w, vp_h);  // HD boot warning
    modern_render_title_menu(vp_x, vp_y, vp_w, vp_h);   // HD title (hidden while options are open)
    modern_render_pause_menu(vp_x, vp_y, vp_w, vp_h);   // HD pause (hidden while options are open)
    modern_render_inventory_screen(vp_x, vp_y, vp_w, vp_h);   // Silent Hill 2-style inventory
    if (sh4_hd_pause_enabled()) modern_render_saveload_menu(vp_x, vp_y, vp_w, vp_h);   // HD save / load
    if (g_open) {
        if (modern_options_menu_tick() != 0u) {
            g_open = false;
            g_from_title = false;
            rt_log("Remaster options closed (saved)");
        } else {
            modern_render_options_menu(vp_x, vp_y, vp_w, vp_h);
            return;
        }
    }
    if (sh4_crosshair_wanted()) {
        // Aim crosshair (shoulder camera, gun readied): four short red lines around a gap, like the Silent
        // Hill 3 remaster's; brighter and wider while it is on an enemy that the shot will hit.
        const float s = std::clamp(vp_h / 1080.0f, 0.75f, 3.0f);
        const bool on = sh4_crosshair_on_target();
        const float cx = vp_x + vp_w * 0.5f, cy = vp_y + vp_h * 0.5f;
        const float gap = (on ? 6.0f : 4.0f) * s, len = 9.0f * s, th = 2.0f * s;
        const ImU32 col = on ? IM_COL32(255, 52, 40, 255) : IM_COL32(205, 30, 26, 230);
        const ImU32 shadow = IM_COL32(0, 0, 0, 150);
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        const ImVec2 seg[4][2] = {{{cx - gap - len, cy}, {cx - gap, cy}}, {{cx + gap, cy}, {cx + gap + len, cy}},
                                  {{cx, cy - gap - len}, {cx, cy - gap}}, {{cx, cy + gap}, {cx, cy + gap + len}}};
        for (const auto &l : seg) dl->AddLine(ImVec2(l[0].x + s, l[0].y + s), ImVec2(l[1].x + s, l[1].y + s), shadow, th + s);
        for (const auto &l : seg) dl->AddLine(l[0], l[1], col, th);
    }
    char msg[256];
    float a = 1.0f;
    if (rt_get_toast(msg, sizeof(msg), &a)) {
        render_text_badge(vp_x, vp_y, vp_w, vp_h, msg, a, true);
    }
}
