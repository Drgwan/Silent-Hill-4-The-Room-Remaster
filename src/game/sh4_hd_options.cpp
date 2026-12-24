// Silent Hill 4: The Room - Remaster: HD options menu.
//
// Ported from Silent Hill 3: Definitive Edition's options screen
// (reference/sh3_game/definitive_ui.cpp, GPL-3.0, heather.masonn / detachedstar / nyeowie).
// SH3-specific game-memory hooks (native SH3 settings, SH3 sound calls) are removed;
// rows whose feature is not wired for SH4 yet are shown locked ("Coming Soon").
#include "definitive_ui.h"
#include "prompt_icons_gen.h"
#include "ui_lang.h"
#include "sh4_inventory.h"
#include "sh4_artext.h"
#include "game_config.h"
#include "sh4_options.h"
#include "sh4_photo.h"
#include "../runtime/rt.h"
#include "../d3d12/d3d12_upscaler.h"
#include "../d3d12/d3d12_raytracing.h"
#include "../d3d12/d3d12_aa.h"

#include <SDL3/SDL.h>
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstring>
#include <cstdio>
#include <cctype>
#include <unordered_map>

// ---- SH3 game-memory shim -------------------------------------------------------
// The upstream menu read/wrote Silent Hill 3's own settings directly in SH3 RAM and
// called SH3 functions (sound, settings setters). Those addresses mean something else
// in SH4, so in this file every guest-memory access goes to private storage and guest
// calls are no-ops: nothing here can touch SH4's memory. SH4-native settings get wired
// explicitly as they are reverse engineered.
namespace {
uint8_t g_sh3_shadow_blob[0x100];
std::unordered_map<uint32_t, uint64_t> &sh3_shadow_cells() {
    static std::unordered_map<uint32_t, uint64_t> m;
    return m;
}
template <typename T> inline volatile T &sh3_shadow(uint32_t va) {
    return *reinterpret_cast<volatile T *>(&sh3_shadow_cells()[va]);  // node storage is stable
}
inline uint32_t sh3_no_guest_call(uint32_t, int, const uint32_t *, int) { return 0u; }
}  // namespace
#undef MEM8
#undef MEM16
#undef MEM32
#undef MEMF
#undef GPTR
#define MEM8(a)  sh3_shadow<uint8_t>(static_cast<uint32_t>(a))
#define MEM16(a) sh3_shadow<uint16_t>(static_cast<uint32_t>(a))
#define MEM32(a) sh3_shadow<uint32_t>(static_cast<uint32_t>(a))
#define MEMF(a)  sh3_shadow<float>(static_cast<uint32_t>(a))
#define GPTR(a)  ((void *)&g_sh3_shadow_blob[0])
#define guest_call sh3_no_guest_call

// SH4 resolution presets (real game memory, see sh4_game.cpp).
int sh4_res_preset_count(void);
int sh4_res_preset_requested(void);
int sh4_res_preset_applied(void);
void sh4_res_preset_request(int idx);
void sh4_res_preset_size(int idx, uint32_t *w, uint32_t *h);
uint32_t sh4_game_fps(void);
int sh4_audio_volume(int which);              // 0 BGM, 1 SE: SH4 volume 0..10 (sh4_game.cpp)
void sh4_audio_set_volume(int which, int v);
bool sh4_subtitles_on(void);
int sh4_language_index(void);
int sh4_current_language(void);
void sh4_set_language(int v);
bool sh4_arabic_installed(void);
void sh4_set_subtitles(bool on);

const char *modern_dik_display_name(uint8_t dik);   // input_names.cpp
int modern_dik_to_sdl_scancode(uint8_t dik);
const char *modern_pad_btn_name(uint8_t pad_btn, bool is_ps);

namespace {

// ---- upstream definitive_ui.cpp 37-39
struct NormRect {
    float x0, y0, x1, y1;
};

// ---- upstream definitive_ui.cpp 103-105
static float clamp_f(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// ---- upstream definitive_ui.cpp 107-111
static float ease_out_cubic(float t) {
    t = clamp_f(t, 0.0f, 1.0f);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

// ---- upstream definitive_ui.cpp 113-116
static float ease_in_out_cubic(float t) {
    t = clamp_f(t, 0.0f, 1.0f);
    return (t < 0.5f) ? (4.0f * t * t * t) : (1.0f - powf(-2.0f * t + 2.0f, 3.0f) * 0.5f);
}

// ---- upstream definitive_ui.cpp 335-346
static const char *utf8_next(const char *p) {
    unsigned char c0 = static_cast<unsigned char>(*p);
    if ((c0 & 0xF8u) == 0xF0u && p[1] && p[2] && p[3]) return p + 4;
    if ((c0 & 0xF0u) == 0xE0u && p[1] && p[2]) return p + 3;
    if ((c0 & 0xE0u) == 0xC0u && p[1]) return p + 2;
    return p + 1;
}

static float measure_tracked_text(ImFont *font, float font_size, float tracking, const char *text) {
    text = ui_text(text);
    if (!font || !text || !*text) return 0.0f;
    if (ui_text_is_rtl(text)) return font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, text).x;   // joined script: no tracking
    float w = 0.0f;
    int n = 0;
    for (const char *p = text; *p; p = utf8_next(p)) {
        ImVec2 csz = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, p, utf8_next(p));
        w += csz.x;
        n++;
    }
    if (n > 1) w += tracking * static_cast<float>(n - 1);
    return w;
}

// ---- upstream definitive_ui.cpp 348-367
static void draw_tracked_text_centered(ImDrawList *dl, ImFont *font, float font_size,
                                       float cx, float top_y, float tracking,
                                       ImU32 col, ImU32 shadow_col, float shadow_off,
                                       const char *text) {
    if (!font || !text || !*text) return;
    text = ui_text(text);
    float total_w = measure_tracked_text(font, font_size, tracking, text);
    float x = floorf(cx - total_w * 0.5f + 0.5f);
    float y = floorf(top_y + 0.5f);
    if (ui_text_is_rtl(text)) {   // joined script: one run, no letter-spacing
        if ((shadow_col >> 24) != 0u) {
            dl->AddText(font, font_size, ImVec2(x + shadow_off, y + shadow_off * 1.15f), shadow_col, text);
            dl->AddText(font, font_size, ImVec2(x - shadow_off * 0.45f, y + shadow_off * 0.55f),
                        (shadow_col & 0x00FFFFFFu) | (((shadow_col >> 24) / 2u) << 24), text);
        }
        dl->AddText(font, font_size, ImVec2(x, y), col, text);
        return;
    }

    for (const char *p = text; *p; p = utf8_next(p)) {
        const char *nx = utf8_next(p);
        ImVec2 csz = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, p, nx);
        if ((shadow_col >> 24) != 0u) {
            dl->AddText(font, font_size, ImVec2(x + shadow_off, y + shadow_off * 1.15f), shadow_col, p, nx);
            dl->AddText(font, font_size, ImVec2(x - shadow_off * 0.45f, y + shadow_off * 0.55f),
                        (shadow_col & 0x00FFFFFFu) | (((shadow_col >> 24) / 2u) << 24), p, nx);
        }
        dl->AddText(font, font_size, ImVec2(x, y), col, p, nx);
        x += csz.x + tracking;
    }
}

// ---- upstream definitive_ui.cpp 369-387
static void draw_smooth_radial_glow(ImDrawList *dl, float cx, float cy, float half_w, float half_h,
                                    int r, int g, int b, int peak_alpha) {
    if (peak_alpha <= 0 || half_w <= 1.0f || half_h <= 1.0f) return;
    uint64_t glow_tex = d3d12_get_pause_glow_tex();
    if (glow_tex != 0ull) {
        dl->AddImage(static_cast<ImTextureID>(glow_tex),
                     ImVec2(cx - half_w, cy - half_h),
                     ImVec2(cx + half_w, cy + half_h),
                     ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                     IM_COL32(r, g, b, peak_alpha));
        return;
    }
    ImU32 c_mid = IM_COL32(r, g, b, peak_alpha);
    ImU32 c_0   = IM_COL32(r, g, b, 0);
    dl->AddRectFilledMultiColor(ImVec2(cx - half_w, cy - half_h), ImVec2(cx, cy), c_0, c_0, c_mid, c_0);
    dl->AddRectFilledMultiColor(ImVec2(cx, cy - half_h), ImVec2(cx + half_w, cy), c_0, c_0, c_0, c_mid);
    dl->AddRectFilledMultiColor(ImVec2(cx - half_w, cy), ImVec2(cx, cy + half_h), c_0, c_mid, c_0, c_0);
    dl->AddRectFilledMultiColor(ImVec2(cx, cy), ImVec2(cx + half_w, cy + half_h), c_mid, c_0, c_0, c_0);
}

// ---- Button prompt icons: Xelu's FREE Controller Prompts (CC0), assets/button_prompts.png
static int prompt_icon_index(const char *name) {
    for (const PromptIconEntry &e : kPromptIcons) if (strcmp(e.name, name) == 0) return e.index;
    return -1;
}

static bool prompt_atlas_ready(void) {
    uint32_t w = 0, h = 0;
    return d3d12_get_prompt_atlas_tex(&w, &h) != 0ull && w != 0u && h != 0u;
}

// Draws the named icon as a size x size square whose left edge is x, centred on cy.
static bool draw_prompt_icon(ImDrawList *dl, const char *name, float x, float cy, float size, float alpha) {
    int idx = prompt_icon_index(name);
    uint32_t aw = 0, ah = 0;
    uint64_t tex = d3d12_get_prompt_atlas_tex(&aw, &ah);
    if (idx < 0 || tex == 0ull || aw == 0u || ah == 0u) return false;
    const float pad = 0.5f * static_cast<float>(kPromptAtlasCell - kPromptAtlasIcon);
    const float px = static_cast<float>((idx % kPromptAtlasCols) * kPromptAtlasCell) + pad;
    const float py = static_cast<float>((idx / kPromptAtlasCols) * kPromptAtlasCell) + pad;
    const float icon = static_cast<float>(kPromptAtlasIcon);
    dl->AddImage(static_cast<ImTextureID>(tex), ImVec2(x, cy - size * 0.5f), ImVec2(x + size, cy + size * 0.5f),
                 ImVec2(px / aw, py / ah), ImVec2((px + icon) / aw, (py + icon) / ah),
                 IM_COL32(255, 255, 255, static_cast<int>(255.0f * std::clamp(alpha, 0.0f, 1.0f))));
    return true;
}

// Keyboard / mouse label ("ENTER", "LShift", "Up", "LMB", "F5", "Q") -> icon name, or nullptr.
static const char *key_label_icon(const char *lbl) {
    static char buf[48];
    char up[32] = {};
    for (int i = 0; lbl[i] && i < 31; i++) up[i] = static_cast<char>(toupper(static_cast<unsigned char>(lbl[i])));
    static const struct { const char *from, *to; } kMap[] = {
        {"ENTER", "KB_ENTER"}, {"NUM ENTER", "KB_ENTER"}, {"ESC", "KB_ESC"}, {"DEL", "KB_DEL"}, {"DELETE", "KB_DEL"},
        {"SPACE", "KB_SPACE"}, {"TAB", "KB_TAB"}, {"BACKSPACE", "KB_BACKSPACE"}, {"LSHIFT", "KB_SHIFT"},
        {"RSHIFT", "KB_SHIFT"}, {"SHIFT", "KB_SHIFT"}, {"LCTRL", "KB_CTRL"}, {"RCTRL", "KB_CTRL"}, {"CTRL", "KB_CTRL"},
        {"LALT", "KB_ALT"}, {"RALT", "KB_ALT"}, {"ALT", "KB_ALT"}, {"UP", "KB_ARROW_UP"}, {"DOWN", "KB_ARROW_DOWN"},
        {"LEFT", "KB_ARROW_LEFT"}, {"RIGHT", "KB_ARROW_RIGHT"}, {"LMB", "KB_MOUSE_LEFT"}, {"RMB", "KB_MOUSE_RIGHT"},
        {"MMB", "KB_MOUSE_MIDDLE"}, {"PGUP", "KB_PAGE_UP"}, {"PGDN", "KB_PAGE_DOWN"}, {"HOME", "KB_HOME"},
        {"END", "KB_END"}, {"INSERT", "KB_INSERT"}, {"CAPSLOCK", "KB_CAPS_LOCK"}, {"-", "KB_MINUS"},
        {"=", "KB_PLUS"}, {"[", "KB_BRACKET_LEFT"}, {"]", "KB_BRACKET_RIGHT"}, {";", "KB_SEMICOLON"},
        {"'", "KB_QUOTE"}, {"`", "KB_TILDA"}, {"/", "KB_SLASH"}, {",", "KB_MARK_LEFT"}, {".", "KB_MARK_RIGHT"},
        {"NUM *", "KB_ASTERISK"}, {"NUM +", "KB_PLUS"}, {"NUM -", "KB_MINUS"},
    };
    for (const auto &m : kMap) if (strcmp(up, m.from) == 0) return m.to;
    snprintf(buf, sizeof(buf), "KB_%s", up);   // letters, digits, F1-F12
    return prompt_icon_index(buf) >= 0 ? buf : nullptr;
}

// Controller label ("LB", "R1", "A", "Cross (X)", "D-Pad Up", "Options", ...) -> icon name, or nullptr.
static const char *pad_label_icon(const char *lbl, bool is_ps) {
    static const struct { const char *from, *xb, *ps; } kMap[] = {
        {"A", "XB_A", nullptr}, {"B", "XB_B", nullptr}, {"X", "XB_X", nullptr}, {"Y", "XB_Y", nullptr},
        {"Cross (X)", nullptr, "PS_CROSS"}, {"Circle (O)", nullptr, "PS_CIRCLE"}, {"Square", nullptr, "PS_SQUARE"},
        {"Triangle", nullptr, "PS_TRIANGLE"}, {"LB", "XB_LB", nullptr}, {"RB", "XB_RB", nullptr},
        {"LT", "XB_LT", nullptr}, {"RT", "XB_RT", nullptr}, {"L1", nullptr, "PS_L1"}, {"R1", nullptr, "PS_R1"},
        {"L2", nullptr, "PS_L2"}, {"R2", nullptr, "PS_R2"}, {"View", "XB_VIEW", nullptr}, {"Menu", "XB_MENU", nullptr},
        {"Touchpad", nullptr, "PS_TOUCHPAD"}, {"Options", nullptr, "PS_OPTIONS"}, {"L3", "XB_L3", "PS_L3"},
        {"R3", "XB_R3", "PS_R3"}, {"D-Pad Up", "XB_DPAD_UP", "PS_DPAD_UP"}, {"D-Pad Down", "XB_DPAD_DOWN", "PS_DPAD_DOWN"},
        {"D-Pad Left", "XB_DPAD_LEFT", "PS_DPAD_LEFT"}, {"D-Pad Right", "XB_DPAD_RIGHT", "PS_DPAD_RIGHT"},
    };
    for (const auto &m : kMap) if (strcmp(lbl, m.from) == 0) {
        const char *r = is_ps ? m.ps : m.xb;
        if (r) return r;
    }
    return nullptr;
}

static float prompt_icon_size(float scale) { return 34.0f * scale; }

// ---- upstream definitive_ui.cpp 389-426
static void draw_keycap_prompt(ImDrawList *dl, ImFont *sans, ImFont *serif, float x, float cy,
                               float scale, float alpha, const char *key_lbl, const char *action_lbl,
                               float *out_next_x) {
    action_lbl = ui_text(action_lbl);
    if (alpha <= 0.01f) {
        if (out_next_x) *out_next_x = x;
        return;
    }
    float k_sz = 13.5f * scale;
    float a_sz = 22.0f * scale;
    ImVec2 ksz = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, key_lbl);
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    if (const char *icon = key_label_icon(key_lbl)) {
        float isz = prompt_icon_size(scale);
        if (draw_prompt_icon(dl, icon, x, cy, isz, alpha)) {
            float ax = x + isz + 6.0f * scale;
            float ay = cy - asz.y * 0.5f - 1.0f * scale;
            dl->AddText(serif, a_sz, ImVec2(ax + 1.2f * scale, ay + 1.4f * scale), IM_COL32(0, 0, 0, static_cast<int>(210.0f * alpha)), action_lbl);
            dl->AddText(serif, a_sz, ImVec2(ax, ay), IM_COL32(230, 222, 210, static_cast<int>(240.0f * alpha)), action_lbl);
            if (out_next_x) *out_next_x = ax + asz.x;
            return;
        }
    }

    float pad_x = 9.0f * scale;
    float pad_y = 4.0f * scale;
    float box_w = ksz.x + pad_x * 2.0f;
    float box_h = ksz.y + pad_y * 2.0f;
    float bx0 = x;
    float by0 = cy - box_h * 0.5f;
    float bx1 = bx0 + box_w;
    float by1 = by0 + box_h;

    ImU32 cap_bg  = IM_COL32(18, 15, 14, static_cast<int>(205.0f * alpha));
    ImU32 cap_brd = IM_COL32(150, 136, 122, static_cast<int>(142.0f * alpha));
    ImU32 cap_txt = IM_COL32(226, 218, 206, static_cast<int>(236.0f * alpha));
    ImU32 act_txt = IM_COL32(230, 222, 210, static_cast<int>(240.0f * alpha));
    ImU32 act_shd = IM_COL32(0, 0, 0, static_cast<int>(210.0f * alpha));

    dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), cap_bg, 3.0f * scale);
    dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, by1), cap_brd, 3.0f * scale, 0, std::max(1.0f, 1.0f * scale));
    dl->AddText(sans, k_sz, ImVec2(bx0 + pad_x, by0 + pad_y - 0.5f * scale), cap_txt, key_lbl);

    float ax = bx1 + 10.0f * scale;
    float ay = cy - asz.y * 0.5f - 1.0f * scale;
    dl->AddText(serif, a_sz, ImVec2(ax + 1.2f * scale, ay + 1.4f * scale), act_shd, action_lbl);
    dl->AddText(serif, a_sz, ImVec2(ax, ay), act_txt, action_lbl);

    if (out_next_x) *out_next_x = ax + asz.x;
}

// ---- upstream definitive_ui.cpp 428-435
static float measure_keycap_prompt(ImFont *sans, ImFont *serif, float scale,
                                   const char *key_lbl, const char *action_lbl) {
    action_lbl = ui_text(action_lbl);
    float k_sz = 13.5f * scale;
    float a_sz = 22.0f * scale;
    ImVec2 ksz = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, key_lbl);
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    if (key_label_icon(key_lbl) && prompt_atlas_ready()) return prompt_icon_size(scale) + 6.0f * scale + asz.x;
    return (ksz.x + 18.0f * scale) + 10.0f * scale + asz.x;
}

// ---- upstream definitive_ui.cpp 437-492
static void draw_arrow_keycap_prompt(ImDrawList *dl, ImFont *sans, ImFont *serif, float x, float cy,
                                     float scale, float alpha, bool horizontal, const char *action_lbl,
                                     float *out_next_x) {
    action_lbl = ui_text(action_lbl);
    if (alpha <= 0.01f) {
        if (out_next_x) *out_next_x = x;
        return;
    }
    float k_sz = 13.5f * scale;
    float a_sz = 22.0f * scale;
    ImVec2 ref_k = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, "ESC");
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    if (prompt_atlas_ready()) {
        const int style = rt_get_active_prompt_style();
        const float isz = prompt_icon_size(scale);
        float ix = x;
        if (style == PROMPT_KEYBOARD) {
            draw_prompt_icon(dl, horizontal ? "KB_ARROW_LEFT" : "KB_ARROW_UP", ix, cy, isz, alpha);
            ix += isz * 0.86f;
            draw_prompt_icon(dl, horizontal ? "KB_ARROW_RIGHT" : "KB_ARROW_DOWN", ix, cy, isz, alpha);
        } else {
            draw_prompt_icon(dl, style == PROMPT_PS ? "PS_DPAD" : "XB_DPAD", ix, cy, isz, alpha);
        }
        float ax = ix + isz + 6.0f * scale;
        float ay = cy - asz.y * 0.5f - 1.0f * scale;
        dl->AddText(serif, a_sz, ImVec2(ax + 1.2f * scale, ay + 1.4f * scale), IM_COL32(0, 0, 0, static_cast<int>(210.0f * alpha)), action_lbl);
        dl->AddText(serif, a_sz, ImVec2(ax, ay), IM_COL32(230, 222, 210, static_cast<int>(240.0f * alpha)), action_lbl);
        if (out_next_x) *out_next_x = ax + asz.x;
        return;
    }

    float box_h = ref_k.y + 8.0f * scale;
    float cap_w = box_h * 1.08f;
    float cap_gap = 4.0f * scale;
    float by0 = cy - box_h * 0.5f;
    float by1 = by0 + box_h;

    ImU32 cap_bg  = IM_COL32(18, 15, 14, static_cast<int>(205.0f * alpha));
    ImU32 cap_brd = IM_COL32(150, 136, 122, static_cast<int>(142.0f * alpha));
    ImU32 tri_col = IM_COL32(226, 218, 206, static_cast<int>(236.0f * alpha));
    ImU32 act_txt = IM_COL32(230, 222, 210, static_cast<int>(240.0f * alpha));
    ImU32 act_shd = IM_COL32(0, 0, 0, static_cast<int>(210.0f * alpha));

    float tw = 4.4f * scale;
    float th = 3.6f * scale;

    for (int k = 0; k < 2; k++) {
        float bx0 = x + static_cast<float>(k) * (cap_w + cap_gap);
        float bx1 = bx0 + cap_w;
        float mcx = (bx0 + bx1) * 0.5f;
        float mcy = cy;
        dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), cap_bg, 3.0f * scale);
        dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, by1), cap_brd, 3.0f * scale, 0, std::max(1.0f, 1.0f * scale));
        if (!horizontal) {
            if (k == 0) {
                dl->AddTriangleFilled(ImVec2(mcx, mcy - th), ImVec2(mcx + tw, mcy + th), ImVec2(mcx - tw, mcy + th), tri_col);
            } else {
                dl->AddTriangleFilled(ImVec2(mcx - tw, mcy - th), ImVec2(mcx + tw, mcy - th), ImVec2(mcx, mcy + th), tri_col);
            }
        } else {
            if (k == 0) {
                dl->AddTriangleFilled(ImVec2(mcx - th, mcy), ImVec2(mcx + th, mcy - tw), ImVec2(mcx + th, mcy + tw), tri_col);
            } else {
                dl->AddTriangleFilled(ImVec2(mcx - th, mcy - tw), ImVec2(mcx + th, mcy), ImVec2(mcx - th, mcy + tw), tri_col);
            }
        }
    }

    float ax = x + cap_w * 2.0f + cap_gap + 10.0f * scale;
    float ay = cy - asz.y * 0.5f - 1.0f * scale;
    dl->AddText(serif, a_sz, ImVec2(ax + 1.2f * scale, ay + 1.4f * scale), act_shd, action_lbl);
    dl->AddText(serif, a_sz, ImVec2(ax, ay), act_txt, action_lbl);

    if (out_next_x) *out_next_x = ax + asz.x;
}

// ---- upstream definitive_ui.cpp 494-502
static float measure_arrow_keycap_prompt(ImFont *sans, ImFont *serif, float scale, const char *action_lbl) {
    action_lbl = ui_text(action_lbl);
    float k_sz = 13.5f * scale;
    float a_sz = 22.0f * scale;
    ImVec2 ref_k = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, "ESC");
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    if (prompt_atlas_ready()) {
        const float isz = prompt_icon_size(scale);
        const float icons = rt_get_active_prompt_style() == PROMPT_KEYBOARD ? isz * 1.86f : isz;
        return icons + 6.0f * scale + asz.x;
    }
    float box_h = ref_k.y + 8.0f * scale;
    float cap_w = box_h * 1.08f;
    return (cap_w * 2.0f + 4.0f * scale) + 10.0f * scale + asz.x;
}

// ---- upstream definitive_ui.cpp 504-509
enum PromptActionRole : int {
    PROMPT_ROLE_CONFIRM = 0,
    PROMPT_ROLE_CANCEL  = 1,
    PROMPT_ROLE_TABS    = 2,
    PROMPT_ROLE_RESET   = 3,
};

// ---- upstream definitive_ui.cpp 511-551
static void draw_face_btn_badge(ImDrawList *dl, ImFont *sans, float cx, float cy, float r,
                                float alpha, int style, int face_kind) {
    ImU32 bg = IM_COL32(18, 15, 14, static_cast<int>(215.0f * alpha));
    ImU32 rim = IM_COL32(168, 154, 140, static_cast<int>(165.0f * alpha));
    ImU32 sym = IM_COL32(236, 228, 218, static_cast<int>(242.0f * alpha));
    if (style == PROMPT_XBOX) {
        if (face_kind == 0)      rim = IM_COL32(118, 196, 126, static_cast<int>(195.0f * alpha));
        else if (face_kind == 1) rim = IM_COL32(214, 102, 92,  static_cast<int>(195.0f * alpha));
        else if (face_kind == 2) rim = IM_COL32(112, 166, 224, static_cast<int>(195.0f * alpha));
        else                     rim = IM_COL32(226, 188, 96,  static_cast<int>(195.0f * alpha));
    } else if (style == PROMPT_PS) {
        if (face_kind == 0)      rim = IM_COL32(132, 174, 228, static_cast<int>(195.0f * alpha));
        else if (face_kind == 1) rim = IM_COL32(224, 114, 108, static_cast<int>(195.0f * alpha));
        else if (face_kind == 2) rim = IM_COL32(214, 146, 198, static_cast<int>(195.0f * alpha));
        else                     rim = IM_COL32(116, 202, 168, static_cast<int>(195.0f * alpha));
    }
    dl->AddCircleFilled(ImVec2(cx, cy), r, bg, 24);
    dl->AddCircle(ImVec2(cx, cy), r, rim, 24, std::max(1.2f, r * 0.13f));

    if (style == PROMPT_XBOX) {
        static const char *kXboxLetters[4] = {"A", "B", "X", "Y"};
        const char *lbl = kXboxLetters[face_kind & 3];
        float fsz = r * 1.38f;
        ImVec2 tsz = sans->CalcTextSizeA(fsz, FLT_MAX, 0.0f, lbl);
        dl->AddText(sans, fsz, ImVec2(cx - tsz.x * 0.5f, cy - tsz.y * 0.52f), sym, lbl);
    } else {
        float sr = r * 0.48f;
        float th = std::max(1.35f, r * 0.145f);
        if (face_kind == 0) {
            dl->AddLine(ImVec2(cx - sr, cy - sr), ImVec2(cx + sr, cy + sr), sym, th);
            dl->AddLine(ImVec2(cx + sr, cy - sr), ImVec2(cx - sr, cy + sr), sym, th);
        } else if (face_kind == 1) {
            dl->AddCircle(ImVec2(cx, cy), sr * 1.05f, sym, 20, th);
        } else if (face_kind == 2) {
            dl->AddRect(ImVec2(cx - sr * 0.92f, cy - sr * 0.92f), ImVec2(cx + sr * 0.92f, cy + sr * 0.92f), sym, 0.0f, 0, th);
        } else {
            dl->AddTriangle(ImVec2(cx, cy - sr * 1.08f), ImVec2(cx + sr * 1.05f, cy + sr * 0.85f),
                            ImVec2(cx - sr * 1.05f, cy + sr * 0.85f), sym, th);
        }
    }
}

// ---- upstream definitive_ui.cpp 553-600
static void draw_dual_pill_prompt(ImDrawList *dl, ImFont *sans, ImFont *serif, float x, float cy,
                                  float scale, float alpha, const char *k1, const char *k2,
                                  const char *action_lbl, bool rounded_bumper, float *out_next_x) {
    action_lbl = ui_text(action_lbl);
    if (alpha <= 0.01f) {
        if (out_next_x) *out_next_x = x;
        return;
    }
    float k_sz = 13.5f * scale;
    float a_sz = 22.0f * scale;
    ImVec2 s1 = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, k1);
    ImVec2 s2 = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, k2);
    ImVec2 sl = serif->CalcTextSizeA(a_sz * 0.92f, FLT_MAX, 0.0f, "/");
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    {
        const bool ps = rt_get_active_prompt_style() == PROMPT_PS;
        const char *i1 = rounded_bumper ? pad_label_icon(k1, ps) : key_label_icon(k1);
        const char *i1c = i1;   // key_label_icon reuses a static buffer: draw the first before resolving the second
        const float isz = prompt_icon_size(scale);
        if (i1c && prompt_atlas_ready()) {
            draw_prompt_icon(dl, i1c, x, cy, isz, alpha);
            const char *i2 = rounded_bumper ? pad_label_icon(k2, ps) : key_label_icon(k2);
            if (i2 && draw_prompt_icon(dl, i2, x + isz * 0.92f, cy, isz, alpha)) {
                float ax = x + isz * 1.92f + 6.0f * scale;
                float ay = cy - asz.y * 0.5f - 1.0f * scale;
                dl->AddText(serif, a_sz, ImVec2(ax + 1.2f * scale, ay + 1.4f * scale), IM_COL32(0, 0, 0, static_cast<int>(210.0f * alpha)), action_lbl);
                dl->AddText(serif, a_sz, ImVec2(ax, ay), IM_COL32(230, 222, 210, static_cast<int>(240.0f * alpha)), action_lbl);
                if (out_next_x) *out_next_x = ax + asz.x;
                return;
            }
        }
    }

    float pad_x = (rounded_bumper ? 9.5f : 8.0f) * scale;
    float pad_y = 4.0f * scale;
    float box_h = std::max(s1.y, s2.y) + pad_y * 2.0f;
    float w1 = std::max(box_h * 1.05f, s1.x + pad_x * 2.0f);
    float w2 = std::max(box_h * 1.05f, s2.x + pad_x * 2.0f);
    float by0 = cy - box_h * 0.5f;
    float by1 = by0 + box_h;
    float rnd = rounded_bumper ? (box_h * 0.44f) : (3.0f * scale);

    ImU32 cap_bg  = IM_COL32(18, 15, 14, static_cast<int>(208.0f * alpha));
    ImU32 cap_brd = IM_COL32(154, 140, 126, static_cast<int>(150.0f * alpha));
    ImU32 cap_txt = IM_COL32(228, 220, 208, static_cast<int>(238.0f * alpha));
    ImU32 act_txt = IM_COL32(230, 222, 210, static_cast<int>(240.0f * alpha));
    ImU32 act_shd = IM_COL32(0, 0, 0, static_cast<int>(210.0f * alpha));

    dl->AddRectFilled(ImVec2(x, by0), ImVec2(x + w1, by1), cap_bg, rnd);
    dl->AddRect(ImVec2(x, by0), ImVec2(x + w1, by1), cap_brd, rnd, 0, std::max(1.0f, 1.05f * scale));
    dl->AddText(sans, k_sz, ImVec2(x + (w1 - s1.x) * 0.5f, by0 + pad_y - 0.5f * scale), cap_txt, k1);

    float sx = x + w1 + 5.0f * scale;
    dl->AddText(serif, a_sz * 0.92f, ImVec2(sx, cy - sl.y * 0.5f - 0.5f * scale),
                IM_COL32(190, 180, 168, static_cast<int>(210.0f * alpha)), "/");

    float x2 = sx + sl.x + 5.0f * scale;
    dl->AddRectFilled(ImVec2(x2, by0), ImVec2(x2 + w2, by1), cap_bg, rnd);
    dl->AddRect(ImVec2(x2, by0), ImVec2(x2 + w2, by1), cap_brd, rnd, 0, std::max(1.0f, 1.05f * scale));
    dl->AddText(sans, k_sz, ImVec2(x2 + (w2 - s2.x) * 0.5f, by0 + pad_y - 0.5f * scale), cap_txt, k2);

    float ax = x2 + w2 + 10.0f * scale;
    float ay = cy - asz.y * 0.5f - 1.0f * scale;
    dl->AddText(serif, a_sz, ImVec2(ax + 1.2f * scale, ay + 1.4f * scale), act_shd, action_lbl);
    dl->AddText(serif, a_sz, ImVec2(ax, ay), act_txt, action_lbl);
    if (out_next_x) *out_next_x = ax + asz.x;
}

// ---- upstream definitive_ui.cpp 602-616
static float measure_dual_pill_prompt(ImFont *sans, ImFont *serif, float scale,
                                      const char *k1, const char *k2, const char *action_lbl,
                                      bool rounded_bumper) {
    action_lbl = ui_text(action_lbl);
    float k_sz = 13.5f * scale;
    float a_sz = 22.0f * scale;
    ImVec2 s1 = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, k1);
    ImVec2 s2 = sans->CalcTextSizeA(k_sz, FLT_MAX, 0.0f, k2);
    ImVec2 sl = serif->CalcTextSizeA(a_sz * 0.92f, FLT_MAX, 0.0f, "/");
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    if (prompt_atlas_ready() && (rounded_bumper ? pad_label_icon(k1, rt_get_active_prompt_style() == PROMPT_PS) != nullptr
                                                : key_label_icon(k1) != nullptr))
        return prompt_icon_size(scale) * 1.92f + 6.0f * scale + asz.x;
    float pad_x = (rounded_bumper ? 9.5f : 8.0f) * scale;
    float box_h = std::max(s1.y, s2.y) + 8.0f * scale;
    float w1 = std::max(box_h * 1.05f, s1.x + pad_x * 2.0f);
    float w2 = std::max(box_h * 1.05f, s2.x + pad_x * 2.0f);
    return w1 + 10.0f * scale + sl.x + w2 + 10.0f * scale + asz.x;
}

// ---- upstream definitive_ui.cpp 618-634
static float measure_role_prompt(ImFont *sans, ImFont *serif, float scale,
                                 PromptActionRole role, const char *action_lbl) {
    action_lbl = ui_text(action_lbl);
    int style = rt_get_active_prompt_style();
    if (role == PROMPT_ROLE_TABS) {
        if (style == PROMPT_XBOX) return measure_dual_pill_prompt(sans, serif, scale, "LB", "RB", action_lbl, true);
        if (style == PROMPT_PS)   return measure_dual_pill_prompt(sans, serif, scale, "L1", "R1", action_lbl, true);
        return measure_dual_pill_prompt(sans, serif, scale, "Q", "E", action_lbl, false);
    }
    if (style == PROMPT_KEYBOARD) {
        const char *k = (role == PROMPT_ROLE_CONFIRM) ? "ENTER" : ((role == PROMPT_ROLE_CANCEL) ? "ESC" : "DEL");
        return measure_keycap_prompt(sans, serif, scale, k, action_lbl);
    }
    float r = 12.0f * scale;
    float a_sz = 22.0f * scale;
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    if (prompt_atlas_ready()) return prompt_icon_size(scale) + 6.0f * scale + asz.x;
    return r * 2.0f + 10.0f * scale + asz.x;
}

// ---- upstream definitive_ui.cpp 636-672
static void draw_role_prompt(ImDrawList *dl, ImFont *sans, ImFont *serif, float x, float cy,
                             float scale, float alpha, PromptActionRole role, const char *action_lbl,
                             float *out_next_x) {
    action_lbl = ui_text(action_lbl);
    if (alpha <= 0.01f) {
        if (out_next_x) *out_next_x = x;
        return;
    }
    int style = rt_get_active_prompt_style();
    if (role == PROMPT_ROLE_TABS) {
        if (style == PROMPT_XBOX) {
            draw_dual_pill_prompt(dl, sans, serif, x, cy, scale, alpha, "LB", "RB", action_lbl, true, out_next_x);
        } else if (style == PROMPT_PS) {
            draw_dual_pill_prompt(dl, sans, serif, x, cy, scale, alpha, "L1", "R1", action_lbl, true, out_next_x);
        } else {
            draw_dual_pill_prompt(dl, sans, serif, x, cy, scale, alpha, "Q", "E", action_lbl, false, out_next_x);
        }
        return;
    }
    if (style == PROMPT_KEYBOARD) {
        const char *k = (role == PROMPT_ROLE_CONFIRM) ? "ENTER" : ((role == PROMPT_ROLE_CANCEL) ? "ESC" : "DEL");
        draw_keycap_prompt(dl, sans, serif, x, cy, scale, alpha, k, action_lbl, out_next_x);
        return;
    }
    int fk = (role == PROMPT_ROLE_CONFIRM) ? 0 : ((role == PROMPT_ROLE_CANCEL) ? 1 : 2);
    float r = 12.0f * scale;
    static const char *kFaceXb[4] = {"XB_A", "XB_B", "XB_X", "XB_Y"};
    static const char *kFacePs[4] = {"PS_CROSS", "PS_CIRCLE", "PS_SQUARE", "PS_TRIANGLE"};
    float icon_w = r * 2.0f + 10.0f * scale;
    if (draw_prompt_icon(dl, (style == PROMPT_PS ? kFacePs : kFaceXb)[fk & 3], x, cy, prompt_icon_size(scale), alpha))
        icon_w = prompt_icon_size(scale) + 6.0f * scale;
    else
        draw_face_btn_badge(dl, sans, x + r, cy, r, alpha, style, fk);

    float a_sz = 22.0f * scale;
    ImVec2 asz = serif->CalcTextSizeA(a_sz, FLT_MAX, 0.0f, action_lbl);
    float ax = x + icon_w;
    float ay = cy - asz.y * 0.5f - 1.0f * scale;
    dl->AddText(serif, a_sz, ImVec2(ax + 1.2f * scale, ay + 1.4f * scale),
                IM_COL32(0, 0, 0, static_cast<int>(210.0f * alpha)), action_lbl);
    dl->AddText(serif, a_sz, ImVec2(ax, ay),
                IM_COL32(230, 222, 210, static_cast<int>(240.0f * alpha)), action_lbl);
    if (out_next_x) *out_next_x = ax + asz.x;
}

// ---- upstream definitive_ui.cpp 1307-1324
struct InvGuestGuard {
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, seh_ebp;
    double fp[8];
    uint32_t fp_top, fp_cc;
    int fp_cmp, df;
    InvGuestGuard() {
        eax = g_eax; ebx = g_ebx; ecx = g_ecx; edx = g_edx;
        esi = g_esi; edi = g_edi; ebp = g_ebp; seh_ebp = g_seh_ebp;
        memcpy(fp, g_fp_stack, sizeof(fp));
        fp_top = g_fp_top; fp_cmp = g_fp_cmp; fp_cc = g_fp_cc; df = g_df;
    }
    ~InvGuestGuard() {
        g_eax = eax; g_ebx = ebx; g_ecx = ecx; g_edx = edx;
        g_esi = esi; g_edi = edi; g_ebp = ebp; g_seh_ebp = seh_ebp;
        memcpy(g_fp_stack, fp, sizeof(fp));
        g_fp_top = fp_top; g_fp_cmp = fp_cmp; g_fp_cc = fp_cc; g_df = df;
    }
};

// ---- upstream definitive_ui.cpp 1326-1328
static bool valid_guest_ptr(uint32_t va) {
    return va >= 0x00400000u && va < 0xF0000000u;
}

// ---- upstream definitive_ui.cpp 1466-1489
static void draw_tracked_text_left(ImDrawList *dl, ImFont *font, float font_size,
                                   float x, float top_y, float tracking,
                                   ImU32 col, ImU32 shadow_col, float shadow_off,
                                   const char *text) {
    if (!font || !text || !*text) return;
    text = ui_text(text);
    float px = floorf(x + 0.5f);
    float py = floorf(top_y + 0.5f);
    if (ui_text_is_rtl(text)) {   // joined script: one run, no letter-spacing
        if ((shadow_col >> 24) != 0u) {
            dl->AddText(font, font_size, ImVec2(px + shadow_off, py + shadow_off * 1.15f), shadow_col, text);
            dl->AddText(font, font_size, ImVec2(px - shadow_off * 0.40f, py + shadow_off * 0.55f),
                        (shadow_col & 0x00FFFFFFu) | (((shadow_col >> 24) / 2u) << 24), text);
        }
        dl->AddText(font, font_size, ImVec2(px, py), col, text);
        return;
    }
    for (const char *p = text; *p; ) {
        const char *next = p + 1;
        unsigned char c0 = static_cast<unsigned char>(*p);
        if ((c0 & 0xE0u) == 0xC0u && p[1]) next = p + 2;
        else if ((c0 & 0xF0u) == 0xE0u && p[1] && p[2]) next = p + 3;

        ImVec2 csz = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, p, next);
        if ((shadow_col >> 24) != 0u) {
            dl->AddText(font, font_size, ImVec2(px + shadow_off, py + shadow_off * 1.15f), shadow_col, p, next);
            dl->AddText(font, font_size, ImVec2(px - shadow_off * 0.40f, py + shadow_off * 0.55f),
                        (shadow_col & 0x00FFFFFFu) | (((shadow_col >> 24) / 2u) << 24), p, next);
        }
        dl->AddText(font, font_size, ImVec2(px, py), col, p, next);
        px += csz.x + tracking;
        p = next;
    }
}

// ---- upstream definitive_ui.cpp 1491-1507
static float measure_tracked_text_utf8(ImFont *font, float font_size, float tracking, const char *text) {
    if (!font || !text || !*text) return 0.0f;
    text = ui_text(text);
    if (ui_text_is_rtl(text)) return font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, text).x;
    float w = 0.0f;
    int n = 0;
    for (const char *p = text; *p; ) {
        const char *next = p + 1;
        unsigned char c0 = static_cast<unsigned char>(*p);
        if ((c0 & 0xE0u) == 0xC0u && p[1]) next = p + 2;
        else if ((c0 & 0xF0u) == 0xE0u && p[1] && p[2]) next = p + 3;
        ImVec2 csz = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, p, next);
        w += csz.x;
        n++;
        p = next;
    }
    if (n > 1) w += tracking * static_cast<float>(n - 1);
    return w;
}

}  // namespace

// ---- upstream definitive_ui.cpp 2833-5646 (options menu)

namespace {

enum OptTab : int {
    OPT_TAB_DISPLAY  = 0,
    OPT_TAB_GRAPHICS = 1,
    OPT_TAB_AUDIO    = 2,
    OPT_TAB_CONTROLS = 3,
    OPT_TAB_GENERAL  = 4,
    OPT_TAB_COUNT    = 5,
};

static const char *kOptTabNames[OPT_TAB_COUNT] = {
    "DISPLAY",
    "GRAPHICS",
    "AUDIO",
    "CONTROLS",
    "GENERAL",
};

static const char *kSchemeTabNames[3] = {
    "KEYBOARD & MOUSE",
    "XBOX CONTROLLER",
    "PLAYSTATION CONTROLLER",
};

enum OptRowKind : int {
    OPT_KIND_ENUM    = 0,
    OPT_KIND_SLIDER  = 1,
    OPT_KIND_KEY     = 2,
    OPT_KIND_ACTION  = 3,
    OPT_KIND_HEADER  = 4,
    OPT_KIND_PAD_KEY = 5,
    OPT_KIND_SUBMENU = 6,
};

enum OptId : int {
    OPT_HDR_INPUT = 1,
    OPT_HDR_CAMERA,
    OPT_HDR_KEYBINDS,
    OPT_HDR_GFX_UPSCALING,
    OPT_HDR_GFX_RT,
    OPT_HDR_GFX_QUALITY,
    OPT_HDR_GFX_POST,
    OPT_UI_STYLE,
    OPT_SCREEN_MODE,
    OPT_RESOLUTION,
    OPT_VSYNC,
    OPT_FPS_CAP,
    OPT_HDR10_MODE,
    OPT_HDR10_PEAK,
    OPT_HDR10_PAPER,
    OPT_HDR10_HIGHLIGHTS,
    OPT_WIDESCREEN_HOR,
    OPT_ASPECT_FIX,
    OPT_UI_WIDESCREEN,
    OPT_UPSCALER,
    OPT_UPSCALE_QUALITY,
    OPT_ANTI_ALIASING,
    OPT_FRAME_GEN,
    OPT_REFLEX,
    OPT_RENDER_TIER,
    OPT_SHADOWS,
    OPT_RT_SHADOWS,
    OPT_RT_AO,
    OPT_RT_REFLECTIONS,
    OPT_RT_PATHTRACING,
    OPT_LENS_FLARE,
    OPT_NOISE_EFFECT,
    OPT_ANISO_16X,
    OPT_HDR_GFX_LIGHTING,
    OPT_PP_LIGHTING,
    OPT_BLOOM,
    OPT_FILM_GRAIN,
    OPT_POSTPROCESS,
    OPT_FLASHLIGHT_BOOST,
    OPT_GAMMA,
    OPT_GAME_BRIGHTNESS,
    OPT_PS2_BLACK,
    OPT_MASTER_VOL,
    OPT_MUSIC_VOL,
    OPT_SFX_VOL,
    OPT_SOUND_OUT,
    OPT_CONTROL_SCHEME,
    OPT_SKIP_INTRO,
    OPT_INVENTORY_MENU,
    OPT_CINEMA_BARS,
    OPT_MODERN_CONTROLS,
    OPT_BUTTON_PROMPTS,
    OPT_CAM_MODE,
    OPT_MOUSE_SENS,
    OPT_PAD_SENS,
    OPT_FOV_OTS,
    OPT_FOV_AIM,
    OPT_INVERT_Y,
    OPT_AIM_CROSSHAIR,
    OPT_VIBRATION,
    OPT_EDIT_KEYBINDS,
    OPT_KEY_FWD,
    OPT_KEY_BACK,
    OPT_KEY_LEFT,
    OPT_KEY_RIGHT,
    OPT_KEY_AIM,
    OPT_KEY_FIRE,
    OPT_KEY_RELOAD,
    OPT_KEY_INTERACT,
    OPT_KEY_RUN,
    OPT_KEY_FREELOOK,
    OPT_KEY_FLASHLIGHT,
    OPT_KEY_INVENTORY,
    OPT_KEY_MAP,
    OPT_KEY_QSAVE,
    OPT_KEY_QLOAD,
    OPT_RESET_KB_BINDS,
    OPT_PAD_AIM,
    OPT_PAD_FIRE,
    OPT_PAD_INTERACT,
    OPT_PAD_RUN,
    OPT_PAD_RELOAD,
    OPT_PAD_FLASHLIGHT,
    OPT_PAD_INVENTORY,
    OPT_PAD_MAP,
    OPT_PAD_PAUSE,
    OPT_PAD_FREELOOK,
    OPT_PAD_CANCEL,
    OPT_RESET_PAD_BINDS,
    OPT_SUBTITLES,
    OPT_LANGUAGE,
    OPT_BLOOD_COLOR,
    OPT_BLOOD_VOL,
    OPT_WALK_RUN,
    OPT_MAP_ZOOM,
    OPT_LOW_HEALTH,
    OPT_DISPLAY_SHARP,
    OPT_CONTROL_TYPE,
    OPT_BULLET_ADJUST,
    OPT_LIFE_DISPLAY,
    OPT_BEGINNER_MODE,
    OPT_CLASSIC_BACK,
    OPT_SH4_GAME_OPTIONS,   // SH4: open the original game's own options screen
};

struct OptRowDesc {
    OptId id;
    OptRowKind kind;
    const char *label;
    const char *desc;
};

struct RenderTierDef {
    const char *name;
    uint32_t w;
    uint32_t h;
};

static const RenderTierDef kRenderTiers[5] = {
    {"Very Low",   512u,  512u},
    {"Low",       1024u, 1024u},
    {"Medium",    2048u, 1024u},
    {"High",      2048u, 2048u},
    {"Very High", 4096u, 4096u},
};

static constexpr int kOptVisibleRows = 9;
static constexpr int kOptMaxRows     = 28;

struct OptUiState {
    bool active = false;
    int last_tick_frame = -1000;
    Uint64 open_ms = 0;
    Uint64 tab_change_ms = 0;
    Uint64 last_render_ms = 0;
    bool closing = false;
    Uint64 close_ms = 0;

    int cur_tab = OPT_TAB_DISPLAY;
    bool in_keybinds_screen = false;
    int kb_saved_sel_row = 0;
    int kb_saved_scroll_top = 0;
    int sel_row = 0;
    int active_row = 0;
    int scroll_top = 0;

    OptRowDesc rows[kOptMaxRows] = {};
    int row_count = 0;

    bool capturing_key = false;
    bool capturing_is_pad = false;
    OptId capturing_id = OPT_KEY_FWD;
    bool capture_wait_release = false;
    bool native_sys_dirty = false;
    uint32_t last_input_seq = 0u;

    uint32_t pending_rr_w = 0u;
    uint32_t pending_rr_h = 0u;
    Uint64 pending_rr_apply_ms = 0u;
    Uint64 last_slider_sfx_ms = 0u;

    bool dragging_slider = false;
    int drag_row_idx = -1;

    float tab_glow[OPT_TAB_COUNT] = {};
    float scheme_glow[3] = {};
    float row_glow[kOptMaxRows] = {};
    float ctrl_btn_glow[PAD_BTN_COUNT] = {};

    bool pointer_mode = false;
    float kb_anchor_mx = -1.0f;
    float kb_anchor_my = -1.0f;
    int hover_tab = -1;
    int hover_scheme = -1;
    int hover_row = -1;
    float pending_wheel = 0.0f;

    bool prev_up = false;
    bool prev_down = false;
    bool prev_left = false;
    bool prev_right = false;
    bool prev_tab_l = false;
    bool prev_tab_r = false;
    bool prev_confirm = false;
    bool prev_cancel = false;
    bool prev_del = false;
    bool prev_lmb = false;
    bool prev_rmb = false;
    Uint64 repeat_next_ms = 0;
    Uint64 lr_repeat_next_ms = 0;

    NormRect tab_rects[OPT_TAB_COUNT] = {};
    NormRect scheme_rects[3] = {};
    NormRect row_rects[kOptVisibleRows] = {};
    NormRect arrow_l_rects[kOptVisibleRows] = {};
    NormRect arrow_r_rects[kOptVisibleRows] = {};
    NormRect slider_rects[kOptVisibleRows] = {};
    int vis_row_map[kOptVisibleRows] = {};
    int vis_row_count = 0;
};

static OptUiState g_opt;

static uint8_t sdl_scancode_to_dik_opt(SDL_Scancode sc) {
    static const uint8_t kBindableDiks[] = {
        0x02u, 0x03u, 0x04u, 0x05u, 0x06u, 0x07u, 0x08u, 0x09u, 0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu,
        0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u, 0x18u, 0x19u, 0x1Au, 0x1Bu, 0x1Cu, 0x1Du,
        0x1Eu, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, 0x24u, 0x25u, 0x26u, 0x27u, 0x28u, 0x29u, 0x2Au, 0x2Bu,
        0x2Cu, 0x2Du, 0x2Eu, 0x2Fu, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x36u, 0x37u, 0x38u, 0x39u,
        0x3Au, 0x3Fu, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u, 0x47u, 0x48u, 0x49u, 0x4Au, 0x4Bu, 0x4Cu, 0x4Du,
        0x4Eu, 0x4Fu, 0x50u, 0x51u, 0x52u, 0x53u, 0x57u, 0x58u, 0x9Cu, 0x9Du, 0xB5u, 0xB8u, 0xC7u, 0xC8u,
        0xC9u, 0xCBu, 0xCDu, 0xCFu, 0xD0u, 0xD1u, 0xD2u, 0xD3u,
    };
    for (uint8_t d : kBindableDiks) {
        if (modern_dik_to_sdl_scancode(d) == static_cast<int>(sc)) return d;
    }
    return 0u;
}

static uint8_t *keybind_ptr_for_id(OptId id, uint8_t *out_default = nullptr) {
    switch (id) {
    case OPT_KEY_FWD:        if (out_default) *out_default = 0x11u;         return &g_sh3_config.key_forward;
    case OPT_KEY_BACK:       if (out_default) *out_default = 0x1Fu;         return &g_sh3_config.key_backward;
    case OPT_KEY_LEFT:       if (out_default) *out_default = 0x1Eu;         return &g_sh3_config.key_left;        // Strafe Left
    case OPT_KEY_RIGHT:      if (out_default) *out_default = 0x20u;         return &g_sh3_config.key_right;       // Strafe Right
    case OPT_KEY_AIM:        if (out_default) *out_default = kBindMouseRMB; return &g_sh3_config.key_aim;         // Ready Weapon
    case OPT_KEY_FIRE:       if (out_default) *out_default = kBindMouseLMB; return &g_sh3_config.key_fire;        // Attack / Action
    case OPT_KEY_INTERACT:   if (out_default) *out_default = 0x39u;         return &g_sh3_config.key_interact;    // Action
    case OPT_KEY_FLASHLIGHT: if (out_default) *out_default = 0x3Au;         return &g_sh3_config.key_flashlight;  // Evade
    case OPT_KEY_INVENTORY:  if (out_default) *out_default = 0x0Fu;         return &g_sh3_config.key_inventory;   // Items
    case OPT_KEY_RELOAD:     if (out_default) *out_default = 0x12u;         return &g_sh3_config.key_reload;      // Turn Right
    case OPT_KEY_RUN:        if (out_default) *out_default = 0x2Au;         return &g_sh3_config.key_run;         // Run
    case OPT_KEY_MAP:        if (out_default) *out_default = 0x32u;         return &g_sh3_config.key_map;         // Map
    case OPT_KEY_FREELOOK:   if (out_default) *out_default = 0x10u;         return &g_sh3_config.key_free_look;   // Turn Left
    case OPT_KEY_QSAVE:      if (out_default) *out_default = 0x13u;         return &g_sh3_config.key_quicksave;   // Look Behind
    case OPT_KEY_QLOAD:      if (out_default) *out_default = 0x16u;         return &g_sh3_config.key_quickload;   // Memos
    default: return nullptr;
    }
}

static uint8_t *pad_bind_ptr_for_id(OptId id, uint8_t *out_default = nullptr) {
    switch (id) {
    case OPT_PAD_AIM:        if (out_default) *out_default = PAD_LT;    return &g_sh3_config.pad_aim;
    case OPT_PAD_FIRE:       if (out_default) *out_default = PAD_RT;    return &g_sh3_config.pad_fire;
    case OPT_PAD_INTERACT:   if (out_default) *out_default = PAD_SOUTH; return &g_sh3_config.pad_interact;
    case OPT_PAD_RUN:        if (out_default) *out_default = PAD_L3;    return &g_sh3_config.pad_run;
    case OPT_PAD_RELOAD:     if (out_default) *out_default = PAD_WEST;  return &g_sh3_config.pad_reload;
    case OPT_PAD_FLASHLIGHT: if (out_default) *out_default = PAD_RB;    return &g_sh3_config.pad_flashlight;
    case OPT_PAD_INVENTORY:  if (out_default) *out_default = PAD_NORTH; return &g_sh3_config.pad_inventory;
    case OPT_PAD_MAP:        if (out_default) *out_default = PAD_BACK;  return &g_sh3_config.pad_map;
    case OPT_PAD_PAUSE:      if (out_default) *out_default = PAD_START; return &g_sh3_config.pad_pause;
    case OPT_PAD_FREELOOK:   if (out_default) *out_default = PAD_R3;    return &g_sh3_config.pad_free_look;
    case OPT_PAD_CANCEL:     if (out_default) *out_default = PAD_EAST;  return &g_sh3_config.pad_cancel;
    default: return nullptr;
    }
}

static int opt_visible_row_cap(void) {
    return kOptVisibleRows;
}

static bool opt_row_selectable(int idx) {
    return idx >= 0 && idx < g_opt.row_count && g_opt.rows[idx].kind != OPT_KIND_HEADER;
}

static int find_first_selectable_opt_row(void) {
    for (int i = 0; i < g_opt.row_count; i++) {
        if (opt_row_selectable(i)) return i;
    }
    return 0;
}

static int step_selectable_opt_row(int cur, int dir) {
    if (g_opt.row_count <= 0) return 0;
    for (int step = 1; step <= g_opt.row_count; step++) {
        int cand = (cur + dir * step + g_opt.row_count * 4) % g_opt.row_count;
        if (opt_row_selectable(cand)) return cand;
    }
    return cur;
}

static int current_render_tier(void) {
    uint32_t w = g_sh3_config.render_res_w ? g_sh3_config.render_res_w : g_sh3_config.stats.render_res_w;
    uint32_t h = g_sh3_config.render_res_h ? g_sh3_config.render_res_h : g_sh3_config.stats.render_res_h;
    if (w >= 3072u) return 4;
    if (w >= 2048u && h >= 1536u) return 3;
    if (w >= 2048u) return 2;
    if (w >= 1024u) return 1;
    return 0;
}

static void apply_sh3_u32_setter(uint32_t fn_va, uint32_t arg) {
    InvGuestGuard guard;
    guest_call(fn_va, 1, &arg, 0);
    if (fn_va != 0x0060B360u) {
        g_opt.native_sys_dirty = true;
    }
}

static void apply_sh3_ini_int(uint32_t key_va, uint32_t val) {
    InvGuestGuard guard;
    uint32_t a[2] = {key_va, val};
    guest_call(0x005F04B0u, 2, a, 0);
}

static void apply_sh3_ini_float(uint32_t key_va, float val) {
    InvGuestGuard guard;
    uint32_t bits = 0u;
    memcpy(&bits, &val, 4);
    uint32_t a[2] = {key_va, bits};
    guest_call(0x005F05B0u, 2, a, 0);
}

static void apply_sh3_volume_float(uint32_t fn_va, float vol01) {
    InvGuestGuard guard;
    uint32_t bits = 0u;
    memcpy(&bits, &vol01, 4);
    guest_call(fn_va, 1, &bits, 0);
}

static void play_opt_sfx(uint32_t sfx_id) {
    InvGuestGuard guard;
    uint32_t a[3] = {sfx_id, 0x3F800000u, 0u};
    guest_call(0x0046CD50u, 3, a, 0);
}

static void play_opt_slider_sfx(uint32_t sfx_id, float vol, Uint64 cooldown_ms) {
    Uint64 now_ms = SDL_GetTicks();
    if (g_opt.last_slider_sfx_ms != 0u && now_ms < g_opt.last_slider_sfx_ms + cooldown_ms) {
        return;
    }
    g_opt.last_slider_sfx_ms = now_ms;
    InvGuestGuard guard;
    uint32_t vol_bits = 0u;
    memcpy(&vol_bits, &vol, 4);
    uint32_t a[3] = {sfx_id, vol_bits, 0u};
    guest_call(0x0046CD50u, 3, a, 0);
}

static void flush_pending_render_res_if_ready(Uint64 now_ms, bool force) {
    if (g_opt.pending_rr_w >= 256u && g_opt.pending_rr_h >= 256u) {
        if (force || now_ms >= g_opt.pending_rr_apply_ms) {
            g_sh3_config.pending_render_w = g_opt.pending_rr_w;
            g_sh3_config.pending_render_h = g_opt.pending_rr_h;
            g_opt.pending_rr_w = 0u;
            g_opt.pending_rr_h = 0u;
            g_opt.pending_rr_apply_ms = 0u;
        }
    }
}

static void build_opt_rows_for_tab(int tab) {
    int n = 0;
    auto push = [&](OptId id, OptRowKind kind, const char *lbl, const char *desc) {
        if (n < kOptMaxRows) {
            g_opt.rows[n++] = {id, kind, lbl, desc};
        }
    };

    switch (tab) {
    case OPT_TAB_DISPLAY:
        push(OPT_UI_STYLE,       OPT_KIND_ENUM, "UI Style",              "Definitive: HD title and pause menus. Classic: Silent Hill 4's original 2004 menus.");
        push(OPT_SCREEN_MODE,    OPT_KIND_ENUM, "Screen Mode",           "Switch between Windowed, Borderless, and Full Screen display.");
        push(OPT_RESOLUTION,     OPT_KIND_ENUM, "Resolution",            "The resolution SH4 renders at (native up to 4K). With DLSS or FSR on, it is upscaled to your screen.");
        push(OPT_VSYNC,          OPT_KIND_ENUM, "VSync",                 "Synchronizes frame presentation with your monitor refresh rate.");
        push(OPT_HDR10_MODE,     OPT_KIND_ENUM, "HDR",                   "Real HDR on an HDR display. The picture keeps its look and its darkness: only lamps, fire, lit windows and screens - what is bright against its surroundings - shine brighter. Menus and subtitles stay at normal brightness.");
        if (g_sh3_config.hdr_output) {
            push(OPT_HDR10_PEAK,       OPT_KIND_SLIDER, "HDR Peak Brightness", "How bright the brightest highlights get. Auto uses what your display reports; lower it if bright lights look clipped or washed out.");
            push(OPT_HDR10_PAPER,      OPT_KIND_SLIDER, "HDR Paper White",     "Brightness of the normal picture, menus and subtitles in HDR. Raise it in a bright room, lower it in the dark.");
            push(OPT_HDR10_HIGHLIGHTS, OPT_KIND_ENUM,   "HDR Highlights",      "How much the brightest lights are boosted. Off shows the SDR picture on the HDR display.");
        }
        push(OPT_FPS_CAP,        OPT_KIND_ENUM, "Frame Rate",            "30 FPS is the original. 60 FPS runs the game itself at 60 (camera, Henry, controls), with speeds kept as made: moves are scaled and the few systems built for 30 (street traffic, some monsters) keep their 30 updates. Combine it with Frame Generation for 120.");
        push(OPT_CINEMA_BARS,    OPT_KIND_ENUM, "Cutscene Borders",      "On: the original black borders in story scenes. Off: scenes fill the screen.");
        push(OPT_WIDESCREEN_HOR, OPT_KIND_ENUM, "Widescreen (Hor+)",     "On: wide resolutions show extra picture at the sides with the original vertical view. Off: Silent Hill 4's PC behaviour (the whole view is zoomed out).");
        push(OPT_ASPECT_FIX, OPT_KIND_ENUM, "Picture Proportions",    "Correct: the picture has the proportions of the original PlayStation 2 version. Stretched: the earlier look of this remaster, where everything was drawn about a third too tall.");
        push(OPT_UI_WIDESCREEN,  OPT_KIND_ENUM, "Borderless 16:9 Menus", "Expands menu backdrops edge-to-edge without side black bars.");
        break;

    case OPT_TAB_GRAPHICS: {
        int um = std::clamp(g_sh3_config.dx12_upscaler, 0, 3);
        push(OPT_HDR_GFX_UPSCALING, OPT_KIND_HEADER, "UPSCALING & PERFORMANCE", "");
        push(OPT_UPSCALER,         OPT_KIND_ENUM,   "Upscaler",              "Anti-aliasing for the 3D world: NVIDIA DLAA, or AMD FSR Native AA. Silent Hill 4 always renders at your full resolution, so DLSS runs as DLAA and FSR at native quality. The film grain and HUD are drawn on top, untouched.");
        if (um == UPSCALER_DLSS || um == UPSCALER_FSR) {
            push(OPT_UPSCALE_QUALITY, OPT_KIND_ENUM, "Upscaler Quality",     "Adjusts internal resolution scaling preset for DLSS or FSR.");
        }
        push(OPT_ANTI_ALIASING,    OPT_KIND_ENUM,   "Anti-Aliasing",         "Selects Off, FXAA, SMAA, NVIDIA DLAA or AMD FSR Native AA.");
        push(OPT_FRAME_GEN,        OPT_KIND_ENUM,   "Frame Generation",      "Generates intermediate frames via NVIDIA DLSS-G or AMD FSR Frame Gen.");
        push(OPT_REFLEX,           OPT_KIND_ENUM,   "NVIDIA Reflex",         "Reduces system render latency on NVIDIA GPUs.");
        push(OPT_HDR_GFX_RT,       OPT_KIND_HEADER, "RAY TRACING", "");
        push(OPT_RT_SHADOWS,       OPT_KIND_ENUM,   "RT Light Shadows",      "DXR 1.1 soft ray-traced shadows from each room's light: Henry, monsters and objects shadow the floor and walls around them.");
        push(OPT_RT_AO,            OPT_KIND_ENUM,   "RT Ambient Occlusion",  "DXR 1.1 ray-traced contact shadows in corners, corridors, and creases.");
        push(OPT_RT_REFLECTIONS,   OPT_KIND_ENUM,   "RT Wet Reflections",    "DXR 1.1 glossy ray-traced reflections on damp floors and puddles.");
        push(OPT_RT_PATHTRACING,   OPT_KIND_ENUM,   "RT Path Tracing (Exp)", "Experimental multi-bounce DXR 1.1 path-traced indirect lighting.");
        push(OPT_HDR_GFX_QUALITY,  OPT_KIND_HEADER, "QUALITY", "");
        push(OPT_ANISO_16X,        OPT_KIND_ENUM,   "Anisotropic Filtering", "Sharpens floor and wall textures viewed at oblique angles.");
        push(OPT_HDR_GFX_LIGHTING, OPT_KIND_HEADER, "MODERN LIGHTING", "");
        push(OPT_PP_LIGHTING,      OPT_KIND_ENUM,   "Per-Pixel Lighting",    "Lights Henry, monsters and objects per pixel instead of per vertex, with the game's own lights: smoother, more defined shading without the blotchy look of 2004 vertex lighting.");
        push(OPT_BLOOM,            OPT_KIND_ENUM,   "Light Glow (Bloom)",    "A soft glow around lamps, lit windows and screens - what stands out from its dark surroundings glows, as the eye sees it. Drawn under the film grain and HUD.");
        push(OPT_FILM_GRAIN,       OPT_KIND_ENUM,   "Film Grain",            "Silent Hill 4's film grain, at the strength of the original PlayStation 2 version (the PC port drew it at half strength). Frame Generation has to guess the grain in its in-between frames, which can look like shimmering or melting in motion - turn it off for the cleanest image with Frame Generation.");
        push(OPT_HDR_GFX_POST,     OPT_KIND_HEADER, "POST-PROCESSING & CALIBRATION", "");
        push(OPT_POSTPROCESS,      OPT_KIND_ENUM,   "Post-Processing",       "Toggles DirectX 12 adaptive sharpening and subtle color grading.");
        push(OPT_GAMMA,            OPT_KIND_SLIDER, "Gamma",                 "Adjusts overall display brightness and gamma curve.");
        push(OPT_GAME_BRIGHTNESS,  OPT_KIND_ENUM,   "Game Brightness Setting", "On: the Brightness setting in Silent Hill 4's own Options menu changes the picture again, as on the original PC release (in this remaster it did nothing). At its default level the picture is unchanged. Off: the game's Brightness setting is ignored.");
        push(OPT_PS2_BLACK,        OPT_KIND_ENUM,   "PS2 Black Level",       "On: the darkest parts of the picture are lifted slightly, like the original PlayStation 2 version (measured against it in every world). Shadows show a little more detail and the picture is a bit softer. Off: the deeper blacks of the PC version.");
        break;
    }

    case OPT_TAB_AUDIO:
        push(OPT_MASTER_VOL, OPT_KIND_SLIDER, "Master Volume", "Adjusts overall master volume for all game audio.");
        push(OPT_MUSIC_VOL,  OPT_KIND_SLIDER, "Music Volume",  "Silent Hill 4's BGM volume (same setting as BGM Volume in the original options).");
        push(OPT_SFX_VOL,    OPT_KIND_SLIDER, "SFX Volume",    "Silent Hill 4's sound effect volume (same setting as SE Volume in the original options).");
        break;

    case OPT_TAB_CONTROLS:
        if (g_opt.in_keybinds_screen) {
            if (g_sh3_config.control_scheme == SCHEME_KB_MOUSE) {
                push(OPT_KEY_FWD,        OPT_KIND_KEY,    "Move Forward",      "Walk forward (third person: toward the camera direction).");
                push(OPT_KEY_BACK,       OPT_KIND_KEY,    "Move Backward",     "Walk backward.");
                push(OPT_KEY_LEFT,       OPT_KIND_KEY,    "Strafe Left",       "Side-step left.");
                push(OPT_KEY_RIGHT,      OPT_KIND_KEY,    "Strafe Right",      "Side-step right.");
                push(OPT_KEY_FREELOOK,   OPT_KIND_KEY,    "Turn Left",         "Turn Henry left (the mouse also turns him).");
                push(OPT_KEY_RELOAD,     OPT_KIND_KEY,    "Turn Right",        "Turn Henry right (the mouse also turns him).");
                push(OPT_KEY_FIRE,       OPT_KIND_KEY,    "Attack / Action",   "Attack with the readied weapon, otherwise examine, open and pick up.");
                push(OPT_KEY_INTERACT,   OPT_KIND_KEY,    "Action",            "Examine objects, open doors and pick up items.");
                push(OPT_KEY_AIM,        OPT_KIND_KEY,    "Ready Weapon",      "Hold to ready Henry's equipped weapon.");
                push(OPT_KEY_RUN,        OPT_KIND_KEY,    "Run",               "Hold to run.");
                push(OPT_KEY_FLASHLIGHT, OPT_KIND_KEY,    "Evade",             "Silent Hill 4's Evade action.");
                push(OPT_KEY_INVENTORY,  OPT_KIND_KEY,    "Items",             "Open the item screen.");
                push(OPT_KEY_MAP,        OPT_KIND_KEY,    "Map",               "Open the map.");
                push(OPT_KEY_QSAVE,      OPT_KIND_KEY,    "Look Behind",       "Hold to look behind Henry (rear camera).");
                push(OPT_KEY_QLOAD,      OPT_KIND_KEY,    "Memos",             "Open the scrapbook of memos.");

                push(OPT_RESET_KB_BINDS, OPT_KIND_ACTION, "Reset to Defaults", "Restore all Keyboard & Mouse bindings to their defaults.");
            } else {
                push(OPT_PAD_INTERACT,    OPT_KIND_PAD_KEY, "Action / Confirm",  "Examine, open doors, pick up items and confirm in menus.");
                push(OPT_PAD_FIRE,        OPT_KIND_PAD_KEY, "Attack",            "Attack with the readied weapon (also works as Action).");
                push(OPT_PAD_AIM,         OPT_KIND_PAD_KEY, "Ready Weapon",      "Hold to ready Henry's equipped weapon.");
                push(OPT_PAD_RUN,         OPT_KIND_PAD_KEY, "Run",               "Click to start running; Henry stops running when you let go of the stick.");
                push(OPT_PAD_RELOAD,      OPT_KIND_PAD_KEY, "Evade",             "Silent Hill 4's Evade action.");
                push(OPT_PAD_INVENTORY,   OPT_KIND_PAD_KEY, "Items",             "Open the item screen (LB shows item info there).");
                push(OPT_PAD_FLASHLIGHT,  OPT_KIND_PAD_KEY, "Memos",             "Open the scrapbook of memos.");
                push(OPT_PAD_MAP,         OPT_KIND_PAD_KEY, "Map",               "Open the map.");
                push(OPT_PAD_FREELOOK,    OPT_KIND_PAD_KEY, "Look Behind",       "Hold to look behind Henry (rear camera).");
                push(OPT_PAD_PAUSE,       OPT_KIND_PAD_KEY, "Pause Menu",        "Pause the game and open the pause menu.");
                push(OPT_PAD_CANCEL,      OPT_KIND_PAD_KEY, "Cancel / Back",     "Cancel or step back in menus.");

                push(OPT_RESET_PAD_BINDS, OPT_KIND_ACTION,  "Reset to Defaults", "Restore all Controller bindings to their defaults.");
            }
        } else {
            push(OPT_HDR_INPUT,      OPT_KIND_HEADER,  "INPUT",             "");
            push(OPT_CONTROL_SCHEME, OPT_KIND_ENUM,    "Control Scheme",    "Select Keyboard & Mouse, Xbox Controller, or PlayStation Controller layout.");
            push(OPT_MODERN_CONTROLS, OPT_KIND_ENUM,   "Modern Controls",   "On: mouse look, WASD strafe, rebindable keys and buttons, modern stick layout and the over-the-shoulder camera. Off: Silent Hill 4's original controls.");
            push(OPT_BUTTON_PROMPTS, OPT_KIND_ENUM,    "Button Prompts",    "Choose Auto live device detection or force Keyboard, Xbox, or PlayStation icons.");
            push(OPT_HDR_CAMERA,     OPT_KIND_HEADER,  "CAMERA & AIM",      "");
            push(OPT_CAM_MODE,       OPT_KIND_ENUM,    "Camera Mode",       "Over-the-Shoulder: modern mouse/stick camera in third-person areas. Original: SH4's fixed angles.");
            if (g_sh3_config.control_scheme == SCHEME_KB_MOUSE) {
                push(OPT_MOUSE_SENS, OPT_KIND_SLIDER,  "Mouse Sensitivity",      "Adjusts mouse camera look and free-aim sensitivity.");
            } else {
                push(OPT_PAD_SENS,   OPT_KIND_SLIDER,  "Controller Sensitivity", "Adjusts right-stick speed of the over-the-shoulder camera.");
            }
            push(OPT_FOV_OTS,        OPT_KIND_SLIDER,  "Camera FOV",        "Horizontal field of view of the over-the-shoulder camera while exploring (75 is close to Silent Hill 2 remake).");
            push(OPT_FOV_AIM,        OPT_KIND_SLIDER,  "Aiming FOV",        "Field of view while a weapon is readied: lower zooms in for precise aim.");
            push(OPT_INVERT_Y,       OPT_KIND_ENUM,    "Invert Y-Axis",     "Inverts vertical camera look and aiming direction.");
            push(OPT_AIM_CROSSHAIR,  OPT_KIND_ENUM,    "Aim Crosshair",     "Shows a crosshair while aiming a gun with the Over-the-Shoulder camera. Shots hit the enemy under it.");
            if (g_sh3_config.control_scheme != SCHEME_KB_MOUSE) {
                push(OPT_VIBRATION,  OPT_KIND_ENUM,    "Vibration",         "Controller rumble strength. Silent Hill 4's own Vibration option (Original Game Options) must be On.");
            }
            push(OPT_HDR_KEYBINDS,   OPT_KIND_HEADER,  "KEYBINDINGS",       "");
            push(OPT_EDIT_KEYBINDS,  OPT_KIND_SUBMENU, "Edit Keybindings",  "Open the dedicated keybindings menu for Keyboard & Mouse or Controllers.");
        }
        break;

    case OPT_TAB_GENERAL:
        push(OPT_SKIP_INTRO,     OPT_KIND_ENUM, "Skip Intro",           "On: the game starts at the title menu, skipping the logos and the boot screens.");
        push(OPT_INVENTORY_MENU, OPT_KIND_ENUM, "Inventory Menu",       "On: a Silent Hill 2-style inventory with your carried items and the Room 302 item box together. Open it with I or Pause > Inventory; the box in Room 302 opens it too. Off: the original item box.");
        push(OPT_SUBTITLES,     OPT_KIND_ENUM, "Subtitles",            "Silent Hill 4's subtitles for dialogue and cutscenes (same as Subtitles in the original options).");
        push(OPT_LANGUAGE,      OPT_KIND_ENUM, "Language",             sh4_arabic_installed()
            ? "Text and subtitle language. English and Arabic switch at once; other languages take full effect after a restart. Arabic: community translation by the Al-Hulm Al-Mutajaddid team (etrdream.com)."
            : "Text and subtitle language. English and Arabic switch at once; other languages take full effect after a restart. Arabic appears once installed with scripts\\install_arabic.ps1 (see README).");
        if (sh4_options_from_title()) {
            push(OPT_SH4_GAME_OPTIONS, OPT_KIND_SUBMENU, "Original Game Options",
                 "Opens Silent Hill 4's own options screen (brightness, volume, subtitles, controls).");
        }
        break;
    }

    g_opt.row_count = n;
    if (g_opt.sel_row >= n) g_opt.sel_row = std::max(0, n - 1);
    if (!opt_row_selectable(g_opt.sel_row)) g_opt.sel_row = find_first_selectable_opt_row();
    if (g_opt.active_row >= n || (g_opt.active_row >= 0 && !opt_row_selectable(g_opt.active_row))) {
        g_opt.active_row = g_opt.pointer_mode ? -1 : g_opt.sel_row;
    }
    int vis_cap = opt_visible_row_cap();
    int max_scroll = std::max(0, n - vis_cap);
    if (g_opt.scroll_top > max_scroll) g_opt.scroll_top = max_scroll;
    if (g_opt.scroll_top < 0) g_opt.scroll_top = 0;
}

static void ensure_opt_sel_visible(void) {
    int vis_cap = opt_visible_row_cap();
    if (g_opt.sel_row < g_opt.scroll_top) {
        g_opt.scroll_top = g_opt.sel_row;
        if (g_opt.scroll_top > 0 && g_opt.rows[g_opt.scroll_top - 1].kind == OPT_KIND_HEADER) {
            g_opt.scroll_top--;
        }
    } else if (g_opt.sel_row >= g_opt.scroll_top + vis_cap) {
        g_opt.scroll_top = g_opt.sel_row - vis_cap + 1;
    }
    int max_scroll = std::max(0, g_opt.row_count - vis_cap);
    if (g_opt.scroll_top > max_scroll) g_opt.scroll_top = max_scroll;
    if (g_opt.scroll_top < 0) g_opt.scroll_top = 0;
}

// SH4: rows whose feature is not hooked into Silent Hill 4 yet. They stay visible and
// selectable (so the footer can explain why), but their value cannot be changed.
static const char *sh4_locked_reason(OptId id) {
    const auto &st = g_sh3_config.stats;
    switch (id) {
    case OPT_UI_WIDESCREEN:
        return "Coming soon: the HD menus already fill 16:9; SH4's own 2D screens stay 4:3.";
    case OPT_UPSCALER:
    case OPT_UPSCALE_QUALITY:
        if (!st.dlss_supported && !st.fsr_upscale_supported) return "Your GPU supports neither DLSS nor FSR.";
        return nullptr;
    case OPT_FRAME_GEN:
        if (!st.dlssg_supported && !st.fsr_fg_supported) return "Your GPU does not support Frame Generation.";
        return nullptr;
    case OPT_REFLEX:
        if (!st.reflex_supported) return "NVIDIA Reflex needs an NVIDIA GPU.";
        return nullptr;
    case OPT_RT_SHADOWS:
        return st.dxr_supported ? nullptr : "Ray tracing needs a DXR-capable GPU.";
    case OPT_RT_AO:
    case OPT_RT_REFLECTIONS:
    case OPT_RT_PATHTRACING:
        return st.dxr_supported ? nullptr : "Ray tracing needs a DXR-capable GPU.";
    case OPT_FPS_CAP:
        return nullptr;
    case OPT_HDR10_MODE:
    case OPT_HDR10_PEAK:
    case OPT_HDR10_PAPER:
    case OPT_HDR10_HIGHLIGHTS:
        if (!st.hdr_display && !getenv("SH4_HDR_FORCE"))
            return "Your display is not in HDR mode. Turn on 'Use HDR' in Windows (Settings > System > Display), then come back here.";
        return nullptr;
    case OPT_FOV_OTS:
    case OPT_FOV_AIM:
        if (!g_sh3_config.sh4_modern_mkb || g_sh3_config.camera_mode != CAM_OTS)
            return "Only for the Over-the-Shoulder camera (Modern Controls on, Camera Mode: Over-the-Shoulder).";
        return nullptr;
    case OPT_AIM_CROSSHAIR:
        if (!g_sh3_config.sh4_modern_mkb || g_sh3_config.camera_mode != CAM_OTS)
            return "Only for the Over-the-Shoulder camera (Modern Controls on, Camera Mode: Over-the-Shoulder).";
        return nullptr;
    case OPT_EDIT_KEYBINDS:
        if (!g_sh3_config.sh4_modern_mkb) return "Turn on Modern Controls to rebind (Classic uses Silent Hill 4's own layout).";
        return nullptr;
    default:
        return nullptr;
    }
}

static void format_opt_value(OptId id, char *buf, size_t cap, float *out_slider_t = nullptr) {
    if (out_slider_t) *out_slider_t = 0.0f;
    if (sh4_locked_reason(id)) {
        snprintf(buf, cap, "%s", (id >= OPT_HDR10_MODE && id <= OPT_HDR10_HIGHLIGHTS) ? "Unavailable" : "Coming Soon");
        return;
    }
    if (id == OPT_SH4_GAME_OPTIONS) {
        buf[0] = '\0';
        return;
    }
    switch (id) {
    case OPT_UI_STYLE:
        snprintf(buf, cap, "%s", g_sh3_config.modern_mode ? "Definitive" : "Classic");
        break;
    case OPT_CLASSIC_BACK:
        buf[0] = '\0';
        break;
    case OPT_SCREEN_MODE: {
        static const char *kModes[3] = {"Windowed", "Borderless", "Full Screen"};
        int sm = std::clamp(g_sh3_config.screen_mode, 0, 2);
        snprintf(buf, cap, "%s", kModes[sm]);
        break;
    }
    case OPT_RESOLUTION: {
        int req = sh4_res_preset_requested();
        uint32_t w = 0, h = 0;
        sh4_res_preset_size(req, &w, &h);
        snprintf(buf, cap, "%u x %u%s", w, h, req == sh4_res_preset_applied() ? "" : " (applying)");
        break;
    }
    case OPT_VSYNC:          snprintf(buf, cap, "%s", g_sh3_config.vsync ? "On" : "Off"); break;
    case OPT_FPS_CAP:
        if (kSh4HighFpsEnabled) {   // (parked: game logic at higher rates)
            int f = g_sh3_config.game_fps;
            uint32_t run = sh4_game_fps();
            if (f == 60 || f == 120 || f == 144 || f == 240) {
                if (run != 0u && run < static_cast<uint32_t>(f)) snprintf(buf, cap, "%d FPS (display: %u)", f, run);
                else snprintf(buf, cap, "%d FPS", f);
            } else {
                snprintf(buf, cap, "%s", "30 FPS (Original)");
            }
        } else {
            snprintf(buf, cap, "%s", g_sh3_config.game_fps >= 60 ? "60 FPS (Smoothed)" : "30 FPS (Original)");   // (parked build)
        }
        break;
    case OPT_WIDESCREEN_HOR: snprintf(buf, cap, "%s", g_sh3_config.widescreen_fix ? "On" : "Off"); break;
    case OPT_ASPECT_FIX: snprintf(buf, cap, "%s", g_sh3_config.aspect_fix ? "Correct" : "Stretched"); break;
    case OPT_UI_WIDESCREEN:  snprintf(buf, cap, "%s", g_sh3_config.modern_ui_widescreen ? "On" : "Off"); break;

    case OPT_UPSCALER: {
        static const char *kUp[4] = {"Off", "DLSS", "DLAA", "FSR"};
        int um = std::clamp(g_sh3_config.dx12_upscaler, 0, 3);
        snprintf(buf, cap, "%s", kUp[um]);
        break;
    }
    case OPT_UPSCALE_QUALITY: {
        int um = std::clamp(g_sh3_config.dx12_upscaler, 0, 3);
        if (um == UPSCALER_OFF) {
            snprintf(buf, cap, "Off");
        } else if (um == UPSCALER_DLAA) {
            snprintf(buf, cap, "Native (DLAA)");
        } else {
            static const char *kQual[5] = {"Quality", "Balanced", "Performance", "Ultra Perf", "Native AA"};
            int q = std::clamp(g_sh3_config.dx12_upscale_quality, 0, (um == UPSCALER_FSR) ? 4 : 3);
            snprintf(buf, cap, "%s", kQual[q]);
        }
        break;
    }
    case OPT_ANTI_ALIASING: {
        int um = std::clamp(g_sh3_config.dx12_upscaler, 0, 3);
        if (um == UPSCALER_DLSS) {
            snprintf(buf, cap, "Auto (DLSS)");
        } else if (um == UPSCALER_FSR) {
            snprintf(buf, cap, "Auto (FSR)");
        } else if (um == UPSCALER_DLAA) {
            snprintf(buf, cap, "DLAA");
        } else {
            static const char *kAa[7] = {"Off", "FXAA", "SMAA", "MSAA 2x", "MSAA 4x", "DLAA", "FSR Native AA"};
            int am = std::clamp(g_sh3_config.dx12_aa_mode, 0, 6);
            if (am == AA_MSAA_2X || am == AA_MSAA_4X) am = AA_OFF;  // SH4: MSAA not wired yet
            snprintf(buf, cap, "%s", kAa[am]);
        }
        break;
    }
    case OPT_FRAME_GEN:
        if (!dx_upscaler_fg_any_available()) {
            snprintf(buf, cap, "Unavailable");
        } else if (g_sh3_config.dx12_frame_gen) {
            snprintf(buf, cap, "%s", dx_upscaler_fg_resolved_label());
        } else {
            snprintf(buf, cap, "Off");
        }
        break;
    case OPT_REFLEX: {
        static const char *kRef[3] = {"Off", "On", "On + Boost"};
        int rm = std::clamp(g_sh3_config.dx12_reflex, 0, 2);
        bool fg_forces_reflex = g_sh3_config.dx12_frame_gen && dx_upscaler_dlssg_available() &&
                                g_sh3_config.dx12_upscaler != UPSCALER_FSR &&
                                g_sh3_config.dx12_fg_backend != FG_BACKEND_FSR_FG;
        if (fg_forces_reflex && rm == REFLEX_OFF) {
            snprintf(buf, cap, "On (DLSS FG)");
        } else {
            snprintf(buf, cap, "%s", kRef[rm]);
        }
        break;
    }
    case OPT_RENDER_TIER:
        if (dx_upscaler_is_scaling_active()) {
            uint32_t rw = g_sh3_config.stats.upscale_in_w ? g_sh3_config.stats.upscale_in_w : g_sh3_config.stats.render_res_w;
            uint32_t rh = g_sh3_config.stats.upscale_in_h ? g_sh3_config.stats.upscale_in_h : g_sh3_config.stats.render_res_h;
            if (rw > 0u && rh > 0u) snprintf(buf, cap, "Auto (%ux%u)", rw, rh);
            else snprintf(buf, cap, "Auto (Upscaler)");
        } else {
            snprintf(buf, cap, "%s", kRenderTiers[current_render_tier()].name);
        }
        break;
    case OPT_SHADOWS:        snprintf(buf, cap, "%s", (MEM8(0x00BCC1BAu) == 0u) ? "On" : "Off"); break;
    case OPT_RT_SHADOWS:     snprintf(buf, cap, "%s", g_sh3_config.dx12_rt_shadows ? "On" : "Off"); break;
    case OPT_RT_AO:          snprintf(buf, cap, "%s", g_sh3_config.dx12_rt_ao ? "On" : "Off"); break;
    case OPT_RT_REFLECTIONS: snprintf(buf, cap, "%s", g_sh3_config.dx12_rt_reflections ? "On" : "Off"); break;
    case OPT_RT_PATHTRACING: snprintf(buf, cap, "%s", g_sh3_config.dx12_rt_pathtracing ? "On" : "Off"); break;
    case OPT_LENS_FLARE:     snprintf(buf, cap, "%s", (MEM8(0x00BCC1B9u) == 0u) ? "High" : "Low"); break;
    case OPT_NOISE_EFFECT:   snprintf(buf, cap, "%s", (MEM8(0x00BCC1AEu) != 0u) ? "On" : "Off"); break;
    case OPT_ANISO_16X:      snprintf(buf, cap, "%s", g_sh3_config.dx12_aniso_16x ? "16x" : "Off"); break;
    case OPT_POSTPROCESS:    snprintf(buf, cap, "%s", g_sh3_config.dx12_postprocess ? "On" : "Off"); break;
    case OPT_FILM_GRAIN:     snprintf(buf, cap, "%s", g_sh3_config.dx12_film_grain ? "On" : "Off"); break;
    case OPT_PP_LIGHTING:    snprintf(buf, cap, "%s", g_sh3_config.dx12_pp_lighting ? "On" : "Off (Original)"); break;
    case OPT_HDR10_MODE:
        snprintf(buf, cap, "%s", g_sh3_config.hdr_output ? "On" : "Off");
        break;
    case OPT_HDR10_PEAK: {
        float disp = g_sh3_config.stats.hdr_display_peak > 1.0f ? g_sh3_config.stats.hdr_display_peak : 1000.0f;
        float v = g_sh3_config.hdr_peak_nits >= 1.0f ? g_sh3_config.hdr_peak_nits : disp;
        if (out_slider_t) *out_slider_t = clamp_f((v - 400.0f) / (4000.0f - 400.0f), 0.0f, 1.0f);
        char tmp[96];
        if (g_sh3_config.hdr_peak_nits >= 1.0f) snprintf(tmp, sizeof(tmp), "%.0f %s", v, ui_text_raw("nits"));
        else snprintf(tmp, sizeof(tmp), "%s %.0f", ui_text_raw("Auto"), v);   // short: slider rows have little room
        snprintf(buf, cap, "%s", ui_display(tmp));   // composed Arabic: shape + order it for drawing
        break;
    }
    case OPT_HDR10_PAPER: {
        float v = clamp_f(g_sh3_config.hdr_paper_white, 80.0f, 400.0f);
        if (out_slider_t) *out_slider_t = (v - 80.0f) / (400.0f - 80.0f);
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%.0f %s", v, ui_text_raw("nits"));
        snprintf(buf, cap, "%s", ui_display(tmp));
        break;
    }
    case OPT_HDR10_HIGHLIGHTS:
        snprintf(buf, cap, "%s", g_sh3_config.hdr_highlights <= 0.001f ? "Off" : g_sh3_config.hdr_highlights < 0.75f ? "Low"
                                 : g_sh3_config.hdr_highlights < 1.5f ? "Medium" : "High");
        break;
    case OPT_BLOOM:
        snprintf(buf, cap, "%s", g_sh3_config.dx12_bloom <= 0.001f ? "Off" : g_sh3_config.dx12_bloom < 0.75f ? "Low"
                                 : g_sh3_config.dx12_bloom < 1.5f ? "Medium" : "High");
        break;
    case OPT_FLASHLIGHT_BOOST: {
        float v = clamp_f(g_sh3_config.dx12_flashlight_boost, 0.5f, 2.2f);
        if (out_slider_t) *out_slider_t = (v - 0.5f) / (2.2f - 0.5f);
        snprintf(buf, cap, "%.2fx", v);
        break;
    }
    case OPT_GAMMA: {
        float v = clamp_f(g_sh3_config.dx12_gamma, 0.5f, 2.0f);
        if (out_slider_t) *out_slider_t = (v - 0.5f) / (2.0f - 0.5f);
        snprintf(buf, cap, "%.1f", v);
        break;
    }
    case OPT_GAME_BRIGHTNESS: snprintf(buf, cap, "%s", g_sh3_config.sh4_game_brightness ? "On" : "Off"); break;
    case OPT_PS2_BLACK: snprintf(buf, cap, "%s", g_sh3_config.ps2_black_level ? "On" : "Off"); break;

    case OPT_MASTER_VOL: {
        float v = clamp_f(g_sh3_config.master_volume, 0.0f, 1.0f);
        if (out_slider_t) *out_slider_t = v;
        snprintf(buf, cap, "%d%%", static_cast<int>(v * 100.0f + 0.5f));
        break;
    }
    case OPT_MUSIC_VOL:
    case OPT_SFX_VOL: {
        int v = sh4_audio_volume(id == OPT_SFX_VOL ? 1 : 0);
        if (out_slider_t) *out_slider_t = static_cast<float>(v) / 10.0f;
        snprintf(buf, cap, "%d%%", v * 10);
        break;
    }
    case OPT_SOUND_OUT:      snprintf(buf, cap, "%s", (MEM8(0x00BCC1A5u) == 0u) ? "Stereo" : "Monaural"); break;

    case OPT_CONTROL_SCHEME: {
        static const char *kSchemes[3] = {"Keyboard & Mouse", "Xbox Controller", "PlayStation Controller"};
        int cs = std::clamp(g_sh3_config.control_scheme, 0, 2);
        snprintf(buf, cap, "%s", kSchemes[cs]);
        break;
    }
    case OPT_BUTTON_PROMPTS: {
        static const char *kPrompts[4] = {"Auto", "Keyboard", "Xbox", "PlayStation"};
        int bp = std::clamp(g_sh3_config.button_prompts, 0, 3);
        snprintf(buf, cap, "%s", kPrompts[bp]);
        break;
    }
    case OPT_SKIP_INTRO:     snprintf(buf, cap, "%s", g_sh3_config.sh4_skip_intro ? "On" : "Off"); break;
    case OPT_INVENTORY_MENU: snprintf(buf, cap, "%s", g_sh3_config.sh4_inventory_menu ? "On" : "Off"); break;
    case OPT_CINEMA_BARS:    snprintf(buf, cap, "%s", g_sh3_config.sh4_cinema_bars ? "On" : "Off"); break;
    case OPT_MODERN_CONTROLS: snprintf(buf, cap, "%s", g_sh3_config.sh4_modern_mkb ? "On" : "Off"); break;
    case OPT_CAM_MODE:       snprintf(buf, cap, "%s", g_sh3_config.camera_mode == CAM_OTS ? "Over-the-Shoulder" : "Original"); break;
    case OPT_MOUSE_SENS: {
        float v = clamp_f(g_sh3_config.mouse_sensitivity, 0.2f, 3.0f);
        if (out_slider_t) *out_slider_t = (v - 0.2f) / (3.0f - 0.2f);
        snprintf(buf, cap, "%.2f", v);
        break;
    }
    case OPT_PAD_SENS: {
        float v = clamp_f(g_sh3_config.controller_sensitivity, 0.2f, 3.0f);
        if (out_slider_t) *out_slider_t = (v - 0.2f) / (3.0f - 0.2f);
        snprintf(buf, cap, "%.2f", v);
        break;
    }
    case OPT_FOV_OTS: {
        float v = clamp_f(g_sh3_config.fov_ots, 55.0f, 100.0f);
        if (out_slider_t) *out_slider_t = (v - 55.0f) / (100.0f - 55.0f);
        snprintf(buf, cap, "%.0f\xC2\xB0", v);
        break;
    }
    case OPT_FOV_AIM: {
        float v = clamp_f(g_sh3_config.fov_aim, 40.0f, 85.0f);
        if (out_slider_t) *out_slider_t = (v - 40.0f) / (85.0f - 40.0f);
        snprintf(buf, cap, "%.0f\xC2\xB0", v);
        break;
    }
    case OPT_INVERT_Y:       snprintf(buf, cap, "%s", g_sh3_config.invert_y ? "On" : "Off"); break;
    case OPT_AIM_CROSSHAIR:  snprintf(buf, cap, "%s", g_sh3_config.modern_hud ? "On" : "Off"); break;
    case OPT_VIBRATION: {
        static const char *kVib[4] = {"Off", "Soft", "Normal", "Hard"};
        int v = g_sh3_config.sh3_vibration < 0 ? 2 : std::clamp(g_sh3_config.sh3_vibration, 0, 3);
        snprintf(buf, cap, "%s", kVib[v]);
        break;
    }
    case OPT_EDIT_KEYBINDS: {
        static const char *kShortScheme[3] = {"Keyboard & Mouse", "Xbox Controller", "PlayStation"};
        int cs = std::clamp(g_sh3_config.control_scheme, 0, 2);
        snprintf(buf, cap, "%s", kShortScheme[cs]);
        break;
    }
    case OPT_RESET_KB_BINDS:
    case OPT_RESET_PAD_BINDS:
        snprintf(buf, cap, "Restore Defaults");
        break;

    case OPT_SUBTITLES:      snprintf(buf, cap, "%s", sh4_subtitles_on() ? "On" : "Off"); break;
    case OPT_LANGUAGE: {
        static const char *kLang[6] = {"English", "English", "French", "German", "Italian", "Spanish"};
        int v = sh4_current_language();
        if (v == 9) snprintf(buf, cap, "%s", "Arabic");
        else snprintf(buf, cap, "%s", kLang[std::clamp(v, 1, 5)]);
        break;
    }
    case OPT_BLOOD_COLOR: {
        static const char *kBC[4] = {"Normal", "Green", "Violet", "Black"};
        int v = std::clamp(static_cast<int>(MEM8(0x00BCC1AAu)), 0, 3);
        snprintf(buf, cap, "%s", kBC[v]);
        break;
    }
    case OPT_BLOOD_VOL: {
        static const char *kBV[3] = {"Little", "Normal", "Much"};
        int v = std::clamp(static_cast<int>(MEM8(0x00BCC1ABu)), 0, 2);
        snprintf(buf, cap, "%s", kBV[v]);
        break;
    }
    case OPT_WALK_RUN:       snprintf(buf, cap, "%s", (MEM8(0x00BCC1ACu) == 0u) ? "Normal" : "Reverse"); break;
    case OPT_MAP_ZOOM:       snprintf(buf, cap, "%s", (MEM8(0x00BCC1ADu) == 0u) ? "Zoom In" : "Zoom Out"); break;
    case OPT_LOW_HEALTH:     snprintf(buf, cap, "%s", (MEM8(0x00BCC1B0u) != 0u) ? "On" : "Off"); break;
    case OPT_DISPLAY_SHARP:  snprintf(buf, cap, "%s", (MEM8(0x00BCC1AFu) == 0u) ? "Normal" : "Sharp"); break;
    case OPT_CONTROL_TYPE:   snprintf(buf, cap, "%s", (MEM8(0x00BCC1A8u) == 0u) ? "3D Type" : "2D Type"); break;
    case OPT_BULLET_ADJUST: {
        int v = std::clamp(static_cast<int>(MEM8(0x00BCC1B1u)), 1, 5);
        snprintf(buf, cap, "x%d", v);
        break;
    }
    case OPT_LIFE_DISPLAY:   snprintf(buf, cap, "%s", (MEM8(0x00BCC1B2u) != 0u) ? "On" : "Off"); break;
    case OPT_BEGINNER_MODE:  snprintf(buf, cap, "%s", (MEM8(0x00BCC1B3u) != 0u) ? "On" : "Off"); break;

    default: {
        uint8_t *kp = keybind_ptr_for_id(id);
        if (kp) {
            if (g_opt.capturing_key && !g_opt.capturing_is_pad && g_opt.capturing_id == id) {
                snprintf(buf, cap, "Press key / mouse...");
            } else {
                snprintf(buf, cap, "%s", modern_dik_display_name(*kp));
            }
            break;
        }
        uint8_t *pp = pad_bind_ptr_for_id(id);
        if (pp) {
            bool is_ps = (g_sh3_config.control_scheme == SCHEME_PS);
            if (g_opt.capturing_key && g_opt.capturing_is_pad && g_opt.capturing_id == id) {
                snprintf(buf, cap, "Press button...");
            } else {
                snprintf(buf, cap, "%s", modern_pad_btn_name(*pp, is_ps));
            }
            break;
        }
        buf[0] = '\0';
        break;
    }
    }
}

static void set_opt_slider_norm(OptId id, float t, bool play_tick) {
    if (sh4_locked_reason(id)) return;
    t = clamp_f(t, 0.0f, 1.0f);
    switch (id) {
    case OPT_HDR10_PEAK: {
        float v = floorf((400.0f + t * (4000.0f - 400.0f)) / 50.0f + 0.5f) * 50.0f;
        if (fabsf(v - g_sh3_config.hdr_peak_nits) > 0.5f) {
            g_sh3_config.hdr_peak_nits = v;
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    case OPT_HDR10_PAPER: {
        float v = floorf((80.0f + t * (400.0f - 80.0f)) / 10.0f + 0.5f) * 10.0f;
        if (fabsf(v - g_sh3_config.hdr_paper_white) > 0.5f) {
            g_sh3_config.hdr_paper_white = v;
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    case OPT_FLASHLIGHT_BOOST: {
        float v = 0.5f + t * (2.2f - 0.5f);
        v = floorf(v * 20.0f + 0.5f) / 20.0f;
        if (fabsf(v - g_sh3_config.dx12_flashlight_boost) > 0.001f) {
            g_sh3_config.dx12_flashlight_boost = v;
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    case OPT_GAMMA: {
        float v = 0.5f + t * (2.0f - 0.5f);
        v = floorf(v * 20.0f + 0.5f) / 20.0f;
        if (fabsf(v - g_sh3_config.dx12_gamma) > 0.001f) {
            g_sh3_config.dx12_gamma = v;
            apply_sh3_ini_float(0x0068EEA8u, v);
            apply_sh3_ini_float(0x0068EEA0u, v);
            apply_sh3_ini_float(0x0068EE98u, v);
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    case OPT_MASTER_VOL: {
        float v = floorf(t * 20.0f + 0.5f) / 20.0f;
        if (fabsf(v - g_sh3_config.master_volume) > 0.001f) {
            g_sh3_config.master_volume = v;
            if (play_tick) play_opt_slider_sfx(7u, 0.56f, 240u);
        }
        break;
    }
    case OPT_MUSIC_VOL:
    case OPT_SFX_VOL: {   // SH4's own BGM / SE volume (0..10), applied live
        int which = (id == OPT_SFX_VOL) ? 1 : 0;
        int iv = std::clamp(static_cast<int>(t * 10.0f + 0.5f), 0, 10);
        if (iv != sh4_audio_volume(which)) sh4_audio_set_volume(which, iv);
        (void)play_tick;
        break;
    }
    case OPT_MOUSE_SENS: {
        float v = 0.2f + t * (3.0f - 0.2f);
        v = floorf(v * 20.0f + 0.5f) / 20.0f;
        if (fabsf(v - g_sh3_config.mouse_sensitivity) > 0.001f) {
            g_sh3_config.mouse_sensitivity = v;
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    case OPT_FOV_OTS: {
        float v = floorf(55.0f + t * (100.0f - 55.0f) + 0.5f);
        if (fabsf(v - g_sh3_config.fov_ots) > 0.01f) {
            g_sh3_config.fov_ots = v;
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    case OPT_FOV_AIM: {
        float v = floorf(40.0f + t * (85.0f - 40.0f) + 0.5f);
        if (fabsf(v - g_sh3_config.fov_aim) > 0.01f) {
            g_sh3_config.fov_aim = v;
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    case OPT_PAD_SENS: {
        float v = 0.2f + t * (3.0f - 0.2f);
        v = floorf(v * 20.0f + 0.5f) / 20.0f;
        if (fabsf(v - g_sh3_config.controller_sensitivity) > 0.001f) {
            g_sh3_config.controller_sensitivity = v;
            if (play_tick) play_opt_slider_sfx(5u, 0.65f, 140u);
        }
        break;
    }
    default:
        break;
    }
}

static void step_opt_row(OptId id, int delta) {
    if (sh4_locked_reason(id)) return;
    if (delta == 0) return;
    switch (id) {
    case OPT_UI_STYLE:
        // SH4: Definitive = HD title + pause menus; Classic = the game's original 2004 menus.
        g_sh3_config.modern_mode = !g_sh3_config.modern_mode;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_SCREEN_MODE: {
        int sm = (g_sh3_config.screen_mode + delta + 3) % 3;
        rt_set_screen_mode(sm, g_sh3_config.default_game_w, g_sh3_config.default_game_h);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_RESOLUTION: {
        // SH4: the game's own resolution presets (applied by the game on the next frame).
        int n = sh4_res_preset_count();
        int cur = sh4_res_preset_requested();
        if (n > 0) {
            int next = (cur + delta + n) % n;
            sh4_res_preset_request(next);
            sh3_save_config();
        }
        break;
    }

    case OPT_VSYNC:
        g_sh3_config.vsync = !g_sh3_config.vsync;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_HDR10_MODE:
        g_sh3_config.hdr_output = !g_sh3_config.hdr_output;   // the renderer switches the swapchain after this frame
        play_opt_sfx(5u);
        sh3_save_config();
        build_opt_rows_for_tab(OPT_TAB_DISPLAY);   // the HDR sliders appear / disappear
        for (int r = 0; r < g_opt.row_count; r++) {
            if (g_opt.rows[r].id == OPT_HDR10_MODE) {
                g_opt.sel_row = r;
                g_opt.active_row = g_opt.pointer_mode ? -1 : r;
                break;
            }
        }
        break;
    case OPT_HDR10_PEAK: {
        float disp = g_sh3_config.stats.hdr_display_peak > 1.0f ? g_sh3_config.stats.hdr_display_peak : 1000.0f;
        float cur = g_sh3_config.hdr_peak_nits >= 1.0f ? g_sh3_config.hdr_peak_nits : disp;
        set_opt_slider_norm(OPT_HDR10_PEAK, (cur + static_cast<float>(delta) * 100.0f - 400.0f) / (4000.0f - 400.0f), true);
        sh3_save_config();
        break;
    }
    case OPT_HDR10_PAPER:
        set_opt_slider_norm(OPT_HDR10_PAPER, (g_sh3_config.hdr_paper_white + static_cast<float>(delta) * 10.0f - 80.0f) / (400.0f - 80.0f), true);
        sh3_save_config();
        break;
    case OPT_HDR10_HIGHLIGHTS: {
        static const float kLv[4] = {0.0f, 0.5f, 1.0f, 2.0f};
        int pos = 2;
        for (int i = 0; i < 4; i++) if (fabsf(kLv[i] - g_sh3_config.hdr_highlights) < 0.05f) pos = i;
        pos = (pos + (delta < 0 ? -1 : 1) + 4) % 4;
        g_sh3_config.hdr_highlights = kLv[pos];
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
        break;
    case OPT_FPS_CAP: {
        static const int kRates[5] = {30, 60, 120, 144, 240};
        const int n = 2;   // 30 (original) / 60 (real 60 FPS logic, or in-between frames when parked); FG gives 120
        int pos = 0;
        for (int i = 0; i < n; i++) if (kRates[i] == g_sh3_config.game_fps) pos = i;
        pos = (pos + (delta < 0 ? -1 : 1) + n) % n;
        g_sh3_config.game_fps = kRates[pos];   // applied at the end of the frame
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_WIDESCREEN_HOR:
        g_sh3_config.widescreen_fix = !g_sh3_config.widescreen_fix;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_ASPECT_FIX:
        g_sh3_config.aspect_fix = !g_sh3_config.aspect_fix;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_GAME_BRIGHTNESS:
        g_sh3_config.sh4_game_brightness = !g_sh3_config.sh4_game_brightness;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_PS2_BLACK:
        g_sh3_config.ps2_black_level = !g_sh3_config.ps2_black_level;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_UI_WIDESCREEN:
        g_sh3_config.modern_ui_widescreen = !g_sh3_config.modern_ui_widescreen;
        play_opt_sfx(5u);
        sh3_save_config();
        break;

    case OPT_UPSCALER: {
        int avail[4];
        int count = 0;
        avail[count++] = UPSCALER_OFF;
        if (dx_upscaler_dlss_available()) {
            avail[count++] = UPSCALER_DLSS;
            avail[count++] = UPSCALER_DLAA;
        }
        if (dx_upscaler_fsr_available()) {
            avail[count++] = UPSCALER_FSR;
        }
        int pos = 0;
        for (int i = 0; i < count; i++) {
            if (avail[i] == g_sh3_config.dx12_upscaler) { pos = i; break; }
        }
        pos = (pos + delta + count) % count;
        g_sh3_config.dx12_upscaler = avail[pos];
        if (g_sh3_config.dx12_upscaler == UPSCALER_DLAA) {
            g_sh3_config.dx12_aa_mode = AA_DLAA;
        } else if (g_sh3_config.dx12_upscaler == UPSCALER_OFF &&
                   (g_sh3_config.dx12_aa_mode == AA_DLAA || g_sh3_config.dx12_aa_mode == AA_FSR_NATIVE)) {
            g_sh3_config.dx12_aa_mode = AA_OFF;
        }
        if (g_sh3_config.dx12_upscaler == UPSCALER_DLSS && g_sh3_config.dx12_upscale_quality > UPSCALE_ULTRA_PERF) {
            g_sh3_config.dx12_upscale_quality = UPSCALE_QUALITY;
        }
        build_opt_rows_for_tab(OPT_TAB_GRAPHICS);
        for (int r = 0; r < g_opt.row_count; r++) {
            if (g_opt.rows[r].id == OPT_UPSCALER) {
                g_opt.sel_row = r;
                g_opt.active_row = g_opt.pointer_mode ? -1 : r;
                break;
            }
        }
        ensure_opt_sel_visible();
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_ANTI_ALIASING: {
        int um = g_sh3_config.dx12_upscaler;
        if (um == UPSCALER_DLSS || um == UPSCALER_FSR) break;
        int avail[7];
        int count = 0;
        avail[count++] = AA_OFF;
        avail[count++] = AA_FXAA;
        avail[count++] = AA_SMAA;
        // SH4: MSAA is not wired yet (the 3D world draws straight into the backbuffer).
        if (dx_upscaler_dlss_available()) avail[count++] = AA_DLAA;
        if (dx_upscaler_fsr_available()) avail[count++] = AA_FSR_NATIVE;
        int cur = (um == UPSCALER_DLAA) ? AA_DLAA : g_sh3_config.dx12_aa_mode;
        int pos = 0;
        for (int i = 0; i < count; i++) {
            if (avail[i] == cur) { pos = i; break; }
        }
        pos = (pos + delta + count) % count;
        int next_aa = avail[pos];
        g_sh3_config.dx12_aa_mode = next_aa;
        if (next_aa == AA_DLAA) {
            g_sh3_config.dx12_upscaler = UPSCALER_DLAA;
        } else if (g_sh3_config.dx12_upscaler == UPSCALER_DLAA) {
            g_sh3_config.dx12_upscaler = UPSCALER_OFF;
        }
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_UPSCALE_QUALITY: {
        int um = g_sh3_config.dx12_upscaler;
        if (um == UPSCALER_DLSS || um == UPSCALER_FSR) {
            int nq = (um == UPSCALER_FSR) ? 5 : 4;
            int q = std::clamp(g_sh3_config.dx12_upscale_quality, 0, nq - 1);
            g_sh3_config.dx12_upscale_quality = (q + delta + nq) % nq;
            play_opt_sfx(5u);
            sh3_save_config();
        }
        break;
    }
    case OPT_FRAME_GEN:
        if (dx_upscaler_fg_any_available()) {
            g_sh3_config.dx12_frame_gen = !g_sh3_config.dx12_frame_gen;
            play_opt_sfx(5u);
            sh3_save_config();
        }
        break;
    case OPT_REFLEX:
        if (dx_upscaler_reflex_available()) {
            g_sh3_config.dx12_reflex = (g_sh3_config.dx12_reflex + delta + 3) % 3;
            play_opt_sfx(5u);
            sh3_save_config();
        }
        break;
    case OPT_RENDER_TIER: {
        if (dx_upscaler_is_scaling_active()) break;
        int tier = (current_render_tier() + delta + 5) % 5;
        uint32_t rw = kRenderTiers[tier].w;
        uint32_t rh = kRenderTiers[tier].h;
        g_sh3_config.render_res_w = rw;
        g_sh3_config.render_res_h = rh;
        g_sh3_config.user_render_res_w = rw;
        g_sh3_config.user_render_res_h = rh;
        g_sh3_config.stats.render_res_w = rw;
        g_sh3_config.stats.render_res_h = rh;
        g_opt.pending_rr_w = rw;
        g_opt.pending_rr_h = rh;
        g_opt.pending_rr_apply_ms = SDL_GetTicks() + 240u;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_SHADOWS: {
        uint8_t nv = (MEM8(0x00BCC1BAu) == 0u) ? 1u : 0u;
        MEM8(0x00BCC1BAu) = nv;
        g_sh3_config.sh3_shadows = static_cast<int>(nv);
        apply_sh3_ini_int(0x006942ACu, nv);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_RT_SHADOWS:
        if (dx_rt_supported()) {
            g_sh3_config.dx12_rt_shadows = !g_sh3_config.dx12_rt_shadows;
            play_opt_sfx(5u);
            sh3_save_config();
        }
        break;
    case OPT_RT_AO:
        if (dx_rt_supported()) {
            g_sh3_config.dx12_rt_ao = !g_sh3_config.dx12_rt_ao;
            play_opt_sfx(5u);
            sh3_save_config();
        }
        break;
    case OPT_RT_REFLECTIONS:
        if (dx_rt_supported()) {
            g_sh3_config.dx12_rt_reflections = !g_sh3_config.dx12_rt_reflections;
            play_opt_sfx(5u);
            sh3_save_config();
        }
        break;
    case OPT_RT_PATHTRACING:
        if (dx_rt_supported()) {
            g_sh3_config.dx12_rt_pathtracing = !g_sh3_config.dx12_rt_pathtracing;
            play_opt_sfx(5u);
            sh3_save_config();
        }
        break;
    case OPT_LENS_FLARE: {
        uint8_t nv = (MEM8(0x00BCC1B9u) == 0u) ? 1u : 0u;
        MEM8(0x00BCC1B9u) = nv;
        g_sh3_config.sh3_lens_flare = static_cast<int>(nv);
        apply_sh3_ini_int(0x00691250u, nv);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_NOISE_EFFECT: {
        uint8_t nv = (MEM8(0x00BCC1AEu) != 0u) ? 0u : 1u;
        MEM8(0x00BCC1AEu) = nv;
        g_sh3_config.sh3_noise_effect = static_cast<int>(nv);
        apply_sh3_u32_setter(0x0060CCE0u, nv);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_ANISO_16X:
        g_sh3_config.dx12_aniso_16x = !g_sh3_config.dx12_aniso_16x;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_POSTPROCESS:
        g_sh3_config.dx12_postprocess = !g_sh3_config.dx12_postprocess;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_FILM_GRAIN:
        g_sh3_config.dx12_film_grain = !g_sh3_config.dx12_film_grain;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_PP_LIGHTING:
        g_sh3_config.dx12_pp_lighting = !g_sh3_config.dx12_pp_lighting;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_BLOOM: {
        static const float kLv[4] = {0.0f, 0.5f, 1.0f, 2.0f};
        int pos = 2;
        for (int i = 0; i < 4; i++) if (fabsf(kLv[i] - g_sh3_config.dx12_bloom) < 0.05f) pos = i;
        pos = (pos + (delta < 0 ? -1 : 1) + 4) % 4;
        g_sh3_config.dx12_bloom = kLv[pos];
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_FLASHLIGHT_BOOST: {
        float t = (g_sh3_config.dx12_flashlight_boost - 0.5f) / (2.2f - 0.5f) + static_cast<float>(delta) * 0.05f;
        set_opt_slider_norm(OPT_FLASHLIGHT_BOOST, t, true);
        sh3_save_config();
        break;
    }
    case OPT_GAMMA: {
        float v = clamp_f(g_sh3_config.dx12_gamma + static_cast<float>(delta) * 0.1f, 0.5f, 2.0f);
        set_opt_slider_norm(OPT_GAMMA, (v - 0.5f) / (2.0f - 0.5f), true);
        sh3_save_config();
        break;
    }

    case OPT_MASTER_VOL: {
        float v = clamp_f(g_sh3_config.master_volume + static_cast<float>(delta) * 0.05f, 0.0f, 1.0f);
        set_opt_slider_norm(OPT_MASTER_VOL, v, true);
        sh3_save_config();
        break;
    }
    case OPT_MUSIC_VOL:
    case OPT_SFX_VOL: {
        int nv = std::clamp(sh4_audio_volume(id == OPT_SFX_VOL ? 1 : 0) + delta, 0, 10);
        set_opt_slider_norm(id, static_cast<float>(nv) / 10.0f, true);
        sh3_save_config();
        break;
    }
    case OPT_SOUND_OUT: {
        uint8_t nv = (MEM8(0x00BCC1A5u) == 0u) ? 2u : 0u;
        MEM8(0x00BCC1A5u) = nv;
        g_sh3_config.sh3_sound_output = static_cast<int>(nv);
        apply_sh3_u32_setter(0x0060CBD0u, nv);
        apply_sh3_u32_setter(0x0046BAA0u, (nv == 2u) ? 1u : 0u);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }

    case OPT_CONTROL_SCHEME:
        g_sh3_config.control_scheme = (g_sh3_config.control_scheme + delta + 3) % 3;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_BUTTON_PROMPTS:
        g_sh3_config.button_prompts = (g_sh3_config.button_prompts + delta + 4) % 4;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_SKIP_INTRO:
        g_sh3_config.sh4_skip_intro = !g_sh3_config.sh4_skip_intro;
        sh3_save_config();
        break;
    case OPT_INVENTORY_MENU:
        g_sh3_config.sh4_inventory_menu = !g_sh3_config.sh4_inventory_menu;
        sh3_save_config();
        break;
    case OPT_CINEMA_BARS:
        g_sh3_config.sh4_cinema_bars = !g_sh3_config.sh4_cinema_bars;
        sh3_save_config();
        break;
    case OPT_MODERN_CONTROLS:
        g_sh3_config.sh4_modern_mkb = !g_sh3_config.sh4_modern_mkb;
        sh3_save_config();
        break;
    case OPT_CAM_MODE:
        g_sh3_config.camera_mode = (g_sh3_config.camera_mode == CAM_OTS) ? CAM_ORIGINAL : CAM_OTS;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_MOUSE_SENS: {
        float v = clamp_f(g_sh3_config.mouse_sensitivity + static_cast<float>(delta) * 0.1f, 0.2f, 3.0f);
        set_opt_slider_norm(OPT_MOUSE_SENS, (v - 0.2f) / (3.0f - 0.2f), true);
        sh3_save_config();
        break;
    }
    case OPT_PAD_SENS: {
        float v = clamp_f(g_sh3_config.controller_sensitivity + static_cast<float>(delta) * 0.1f, 0.2f, 3.0f);
        set_opt_slider_norm(OPT_PAD_SENS, (v - 0.2f) / (3.0f - 0.2f), true);
        sh3_save_config();
        break;
    }
    case OPT_FOV_OTS: {
        float v = clamp_f(g_sh3_config.fov_ots + static_cast<float>(delta), 55.0f, 100.0f);
        set_opt_slider_norm(OPT_FOV_OTS, (v - 55.0f) / (100.0f - 55.0f), true);
        sh3_save_config();
        break;
    }
    case OPT_FOV_AIM: {
        float v = clamp_f(g_sh3_config.fov_aim + static_cast<float>(delta), 40.0f, 85.0f);
        set_opt_slider_norm(OPT_FOV_AIM, (v - 40.0f) / (85.0f - 40.0f), true);
        sh3_save_config();
        break;
    }
    case OPT_INVERT_Y:
        g_sh3_config.invert_y = !g_sh3_config.invert_y;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_AIM_CROSSHAIR:
        g_sh3_config.modern_hud = !g_sh3_config.modern_hud;
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    case OPT_VIBRATION: {
        int cur = g_sh3_config.sh3_vibration < 0 ? 2 : std::clamp(g_sh3_config.sh3_vibration, 0, 3);
        g_sh3_config.sh3_vibration = (cur + delta + 4) % 4;   // applied in dinput8_sdl3.cpp do_rumble()
        sh3_save_config();
        break;
    }

    case OPT_SUBTITLES: {
        sh4_set_subtitles(!sh4_subtitles_on());   // SH4's own Subtitles setting
        sh3_save_config();
        break;
    }
    case OPT_LANGUAGE: {
        // English, French, German, Italian, Spanish, Arabic (only when the translation is installed)
        static const int kOrder[6] = {1, 2, 3, 4, 5, 9};
        int n = sh4_arabic_installed() ? 6 : 5;
        int cur = sh4_current_language(), pos = 0;
        for (int k = 0; k < n; k++) if (kOrder[k] == cur) pos = k;
        pos = (pos + (delta < 0 ? -1 : 1) + n) % n;
        sh4_set_language(kOrder[pos]);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_BLOOD_COLOR: {
        int nv = (static_cast<int>(MEM8(0x00BCC1AAu)) + delta + 4) % 4;
        MEM8(0x00BCC1AAu) = static_cast<uint8_t>(nv);
        g_sh3_config.sh3_blood_color = nv;
        apply_sh3_u32_setter(0x0060CC20u, static_cast<uint32_t>(nv));
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_BLOOD_VOL: {
        int nv = (static_cast<int>(MEM8(0x00BCC1ABu)) + delta + 3) % 3;
        MEM8(0x00BCC1ABu) = static_cast<uint8_t>(nv);
        g_sh3_config.sh3_blood_volume = nv;
        apply_sh3_u32_setter(0x0060CC40u, static_cast<uint32_t>(nv));
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_WALK_RUN: {
        uint8_t nv = (MEM8(0x00BCC1ACu) == 0u) ? 1u : 0u;
        MEM8(0x00BCC1ACu) = nv;
        g_sh3_config.sh3_walk_run = static_cast<int>(nv);
        apply_sh3_u32_setter(0x0060CC60u, nv);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_MAP_ZOOM: {
        uint8_t nv = (MEM8(0x00BCC1ADu) == 0u) ? 1u : 0u;
        MEM8(0x00BCC1ADu) = nv;
        g_sh3_config.sh3_map_zoom = static_cast<int>(nv);
        apply_sh3_u32_setter(0x0060CCC0u, nv);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_LOW_HEALTH: {
        uint8_t nv = (MEM8(0x00BCC1B0u) != 0u) ? 0u : 1u;
        MEM8(0x00BCC1B0u) = nv;
        g_sh3_config.sh3_low_health = static_cast<int>(nv);
        apply_sh3_u32_setter(0x0060CB90u, nv);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_DISPLAY_SHARP: {
        uint8_t nv = (MEM8(0x00BCC1AFu) == 0u) ? 1u : 0u;
        MEM8(0x00BCC1AFu) = nv;
        g_sh3_config.sh3_display_sharp = static_cast<int>(nv);
        apply_sh3_u32_setter(0x0060CF20u, nv);
        {
            InvGuestGuard guard;
            guest_call(nv ? 0x00426D30u : 0x00426D50u, 0, nullptr, 0);
        }
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_CONTROL_TYPE: {
        uint8_t nv = (MEM8(0x00BCC1A8u) == 0u) ? 1u : 0u;
        MEM8(0x00BCC1A8u) = nv;
        g_sh3_config.sh3_control_type = static_cast<int>(nv);
        apply_sh3_u32_setter(0x0060CC80u, nv);
        play_opt_sfx(5u);
        sh3_save_config();
        break;
    }
    case OPT_BULLET_ADJUST: {
        int cur = std::clamp(static_cast<int>(MEM8(0x00BCC1B1u)), 1, 5);
        int nv = ((cur - 1 + delta + 5) % 5) + 1;
        MEM8(0x00BCC1B1u) = static_cast<uint8_t>(nv);
        apply_sh3_u32_setter(0x0060CCA0u, static_cast<uint32_t>(nv));
        play_opt_sfx(5u);
        break;
    }
    case OPT_LIFE_DISPLAY: {
        uint8_t nv = (MEM8(0x00BCC1B2u) != 0u) ? 0u : 1u;
        MEM8(0x00BCC1B2u) = nv;
        apply_sh3_u32_setter(0x0060CE50u, nv);
        play_opt_sfx(5u);
        break;
    }
    case OPT_BEGINNER_MODE: {
        uint8_t nv = (MEM8(0x00BCC1B3u) != 0u) ? 0u : 1u;
        MEM8(0x00BCC1B3u) = nv;
        apply_sh3_u32_setter(0x0060CEB0u, nv);
        play_opt_sfx(5u);
        break;
    }
    default:
        break;
    }
}

static void assign_keybind_no_conflict(OptId target_id, uint8_t new_dik) {
    uint8_t *dst = keybind_ptr_for_id(target_id);
    if (!dst || new_dik == 0u) return;
    uint8_t old_dik = *dst;
    static const OptId kAllKeys[] = {
        OPT_KEY_FWD, OPT_KEY_BACK, OPT_KEY_LEFT, OPT_KEY_RIGHT,
        OPT_KEY_AIM, OPT_KEY_FIRE, OPT_KEY_INTERACT,
        OPT_KEY_FLASHLIGHT, OPT_KEY_INVENTORY, OPT_KEY_RELOAD, OPT_KEY_RUN,
        OPT_KEY_MAP, OPT_KEY_FREELOOK, OPT_KEY_QSAVE, OPT_KEY_QLOAD,
    };
    for (OptId other : kAllKeys) {
        if (other == target_id) continue;
        uint8_t *op = keybind_ptr_for_id(other);
        if (op && *op == new_dik) {
            *op = old_dik;
        }
    }
    *dst = new_dik;
    sh3_save_config();
}

static void assign_pad_bind_no_conflict(OptId target_id, uint8_t new_pad) {
    uint8_t *dst = pad_bind_ptr_for_id(target_id);
    if (!dst || new_pad >= PAD_BTN_COUNT) return;
    uint8_t old_pad = *dst;
    static const OptId kAllPads[] = {
        OPT_PAD_AIM, OPT_PAD_FIRE, OPT_PAD_INTERACT, OPT_PAD_RUN, OPT_PAD_RELOAD,
        OPT_PAD_FLASHLIGHT, OPT_PAD_INVENTORY, OPT_PAD_MAP, OPT_PAD_PAUSE,
        OPT_PAD_FREELOOK, OPT_PAD_CANCEL,
    };
    for (OptId other : kAllPads) {
        if (other == target_id) continue;
        uint8_t *op = pad_bind_ptr_for_id(other);
        if (op && *op == new_pad) {
            *op = old_pad;
        }
    }
    *dst = new_pad;
    sh3_save_config();
}

static void draw_sh3_options_subway_bg(void) {
    InvGuestGuard guard;
    guest_call(0x005FAAD0u, 0, nullptr, 0);
    uint32_t zero = 0u, four = 4u;
    uint32_t esi_va = guest_call(0x004DC540u, 1, &zero, 0);
    uint32_t tex_va = guest_call(0x004DC530u, 1, &four, 0);
    if (valid_guest_ptr(esi_va)) {
        MEM32(esi_va)       = tex_va;
        MEM32(esi_va + 4u)  = 0xFFFFFFFFu;
        MEM32(esi_va + 8u)  = 0xFFFFFFFFu;
        MEM16(esi_va + 0xCu) = 0u;
        guest_call(0x004DCCB0u, 1, &esi_va, 0);
    }
    uint32_t ebp_va = guest_call(0x004DC510u, 1, &zero, 0);
    if (valid_guest_ptr(ebp_va)) {
        memcpy(GPTR(ebp_va), GPTR(0x00BB3100u), 0x11u * 4u);
        uint32_t tex2_va = guest_call(0x004DC530u, 1, &four, 0);
        MEM32(ebp_va)       = tex2_va;
        MEM32(ebp_va + 4u)  = 0xFFFFFFFFu;
        MEM32(ebp_va + 8u)  = 0xFFFFFFFFu;
        MEM16(ebp_va + 0x40u) = 1u;
        MEM16(ebp_va + 0x42u) = static_cast<uint16_t>(MEM16(ebp_va + 0x42u) | 1u);
        guest_call(0x004DCCC0u, 1, &ebp_va, 0);
    }
}

static int detected_device_to_scheme(int dev) {
    if (dev == PROMPT_PS) return SCHEME_PS;
    if (dev == PROMPT_XBOX) return SCHEME_XBOX;
    return SCHEME_KB_MOUSE;
}

static void switch_opt_tab(int new_tab, Uint64 now_ms) {
    new_tab = (new_tab + OPT_TAB_COUNT) % OPT_TAB_COUNT;
    if (new_tab == g_opt.cur_tab && !g_opt.in_keybinds_screen) return;
    g_opt.cur_tab = new_tab;
    g_opt.in_keybinds_screen = false;
    g_opt.scroll_top = 0;
    g_opt.capturing_key = false;
    g_opt.capturing_is_pad = false;
    g_opt.dragging_slider = false;
    g_opt.tab_change_ms = now_ms;
    build_opt_rows_for_tab(new_tab);
    g_opt.sel_row = find_first_selectable_opt_row();
    g_opt.active_row = g_opt.pointer_mode ? -1 : g_opt.sel_row;
    memset(g_opt.row_glow, 0, sizeof(g_opt.row_glow));
    if (!g_opt.pointer_mode && g_opt.sel_row >= 0 && g_opt.sel_row < kOptMaxRows) {
        g_opt.row_glow[g_opt.sel_row] = 1.0f;
    }
    play_opt_sfx(1u);
}

static void enter_keybinds_screen(Uint64 now_ms) {
    g_opt.kb_saved_sel_row = g_opt.sel_row;
    g_opt.kb_saved_scroll_top = g_opt.scroll_top;
    g_opt.in_keybinds_screen = true;
    g_opt.scroll_top = 0;
    g_opt.capturing_key = false;
    g_opt.capturing_is_pad = false;
    g_opt.dragging_slider = false;
    g_opt.tab_change_ms = now_ms;
    build_opt_rows_for_tab(OPT_TAB_CONTROLS);
    g_opt.sel_row = find_first_selectable_opt_row();
    g_opt.active_row = g_opt.pointer_mode ? -1 : g_opt.sel_row;
    memset(g_opt.row_glow, 0, sizeof(g_opt.row_glow));
    memset(g_opt.scheme_glow, 0, sizeof(g_opt.scheme_glow));
    int cs = std::clamp(g_sh3_config.control_scheme, 0, 2);
    g_opt.scheme_glow[cs] = 1.0f;
    if (!g_opt.pointer_mode && g_opt.sel_row >= 0 && g_opt.sel_row < kOptMaxRows) {
        g_opt.row_glow[g_opt.sel_row] = 1.0f;
    }
    play_opt_sfx(3u);
}

static void exit_keybinds_screen(Uint64 now_ms) {
    g_opt.in_keybinds_screen = false;
    g_opt.capturing_key = false;
    g_opt.capturing_is_pad = false;
    g_opt.dragging_slider = false;
    g_opt.tab_change_ms = now_ms;
    build_opt_rows_for_tab(OPT_TAB_CONTROLS);
    g_opt.sel_row = std::clamp(g_opt.kb_saved_sel_row, 0, std::max(0, g_opt.row_count - 1));
    if (!opt_row_selectable(g_opt.sel_row)) g_opt.sel_row = find_first_selectable_opt_row();
    g_opt.scroll_top = g_opt.kb_saved_scroll_top;
    ensure_opt_sel_visible();
    g_opt.active_row = g_opt.pointer_mode ? -1 : g_opt.sel_row;
    memset(g_opt.row_glow, 0, sizeof(g_opt.row_glow));
    if (!g_opt.pointer_mode && g_opt.sel_row >= 0 && g_opt.sel_row < kOptMaxRows) {
        g_opt.row_glow[g_opt.sel_row] = 1.0f;
    }
    play_opt_sfx(4u);
}

static void switch_keybind_scheme(int new_scheme, Uint64 now_ms) {
    new_scheme = (new_scheme + 3) % 3;
    if (new_scheme == g_sh3_config.control_scheme) return;
    g_sh3_config.control_scheme = new_scheme;
    sh3_save_config();
    g_opt.capturing_key = false;
    g_opt.capturing_is_pad = false;
    g_opt.scroll_top = 0;
    g_opt.tab_change_ms = now_ms;
    build_opt_rows_for_tab(OPT_TAB_CONTROLS);
    g_opt.sel_row = find_first_selectable_opt_row();
    g_opt.active_row = g_opt.pointer_mode ? -1 : g_opt.sel_row;
    memset(g_opt.row_glow, 0, sizeof(g_opt.row_glow));
    if (!g_opt.pointer_mode && g_opt.sel_row >= 0 && g_opt.sel_row < kOptMaxRows) {
        g_opt.row_glow[g_opt.sel_row] = 1.0f;
    }
    play_opt_sfx(1u);
}

static void draw_controller_diagram(ImDrawList *dl, ImFont *serif, ImFont *sans,
                                    float vp_x, float vp_y, float vp_w, float vp_h,
                                    float scale, float alpha, float pulse, float glow_in, float glow_out,
                                    bool is_ps, int highlighted_pad_btn) {
    if (alpha <= 0.01f) return;

    uint32_t tex_w = 0, tex_h = 0;
    uint64_t tex_id = is_ps ? d3d12_get_ps_ctrl_tex(&tex_w, &tex_h)
                            : d3d12_get_xbox_ctrl_tex(&tex_w, &tex_h);
    if (tex_id == 0ull || tex_w == 0 || tex_h == 0) return;

    float aspect = static_cast<float>(tex_w) / static_cast<float>(tex_h);
    float img_w  = vp_w * 0.252f;
    float img_h  = img_w / aspect;
    float diag_cx = vp_x + vp_w * 0.742f;
    float diag_cy = vp_y + vp_h * 0.486f;
    float img_x0 = diag_cx - img_w * 0.5f;
    float img_y0 = diag_cy - img_h * 0.5f;
    float img_x1 = img_x0 + img_w;
    float img_y1 = img_y0 + img_h;

    draw_smooth_radial_glow(dl, diag_cx, diag_cy, img_w * 0.68f, img_h * 0.74f,
                            18, 11, 10, static_cast<int>(135.0f * alpha));

    struct CtrlPt { float u; float v; float ax; float ay; int align; };
    static const CtrlPt kXboxPts[PAD_BTN_COUNT] = {
         {0.754f, 0.402f,  1.075f,  0.56f, +1},
         {0.822f, 0.309f,  1.075f,  0.40f, +1},
         {0.687f, 0.309f,  1.075f,  0.72f, +1},
         {0.754f, 0.218f,  1.075f,  0.24f, +1},
         {0.245f, 0.085f, -0.075f,  0.09f, -1},
         {0.755f, 0.085f,  1.075f,  0.08f, +1},
         {0.265f, 0.048f, -0.075f, -0.09f, -1},
         {0.735f, 0.048f,  1.075f, -0.09f, +1},
         {0.427f, 0.309f,  0.340f, -0.19f,  0},
         {0.573f, 0.309f,  0.660f, -0.19f,  0},
         {0.242f, 0.312f, -0.075f,  0.30f, -1},
         {0.625f, 0.525f,  0.640f,  1.06f,  0},
         {0.371f, 0.458f, -0.075f,  0.48f, -1},
         {0.371f, 0.598f, -0.075f,  0.80f, -1},
         {0.322f, 0.528f, -0.075f,  0.64f, -1},
         {0.420f, 0.528f,  0.380f,  1.06f,  0},
    };
    static const CtrlPt kPsPts[PAD_BTN_COUNT] = {
         {0.803f, 0.411f,  1.075f,  0.56f, +1},
         {0.873f, 0.309f,  1.075f,  0.40f, +1},
         {0.733f, 0.309f,  1.075f,  0.72f, +1},
         {0.803f, 0.207f,  1.075f,  0.24f, +1},
         {0.198f, 0.068f, -0.075f,  0.09f, -1},
         {0.802f, 0.068f,  1.075f,  0.08f, +1},
         {0.200f, 0.036f, -0.075f, -0.09f, -1},
         {0.800f, 0.036f,  1.075f, -0.09f, +1},
         {0.500f, 0.210f,  0.380f, -0.19f,  0},
         {0.726f, 0.155f,  0.680f, -0.19f,  0},
         {0.346f, 0.505f,  0.340f,  1.06f,  0},
         {0.654f, 0.505f,  0.660f,  1.06f,  0},
         {0.197f, 0.236f, -0.075f,  0.28f, -1},
         {0.197f, 0.382f, -0.075f,  0.60f, -1},
         {0.149f, 0.309f, -0.075f,  0.44f, -1},
         {0.245f, 0.309f, -0.075f,  0.76f, -1},
    };
    const CtrlPt *pts = is_ps ? kPsPts : kXboxPts;

    for (int b = 0; b < PAD_BTN_COUNT; b++) {
        float target = (b == highlighted_pad_btn) ? 1.0f : 0.0f;
        float rate = (target > g_opt.ctrl_btn_glow[b]) ? glow_in : glow_out;
        g_opt.ctrl_btn_glow[b] += (target - g_opt.ctrl_btn_glow[b]) * rate;
    }

    dl->AddImage(static_cast<ImTextureID>(tex_id),
                 ImVec2(img_x0, img_y0), ImVec2(img_x1, img_y1),
                 ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                 IM_COL32(236, 228, 218, static_cast<int>(212.0f * alpha)));

    for (int b = 0; b < PAD_BTN_COUNT; b++) {
        float bg = clamp_f(g_opt.ctrl_btn_glow[b], 0.0f, 1.0f);
        if (bg <= 0.005f) continue;
        float bx = img_x0 + pts[b].u * img_w;
        float by = img_y0 + pts[b].v * img_h;
        float r_outer = 34.0f * scale * (0.92f + 0.14f * pulse);
        float r_inner = 15.0f * scale;
        draw_smooth_radial_glow(dl, bx, by, r_outer, r_outer,
                                204, 62, 46, static_cast<int>(225.0f * alpha * bg * pulse));
        draw_smooth_radial_glow(dl, bx, by, r_inner, r_inner,
                                255, 194, 162, static_cast<int>(165.0f * alpha * bg * pulse));
    }

    struct LiveBindItem { uint8_t btn; const char *short_lbl; };
    const LiveBindItem live_binds[11] = {
        {g_sh3_config.pad_aim,        "Ready Weapon"},
        {g_sh3_config.pad_fire,       "Attack"},
        {g_sh3_config.pad_interact,   "Action"},
        {g_sh3_config.pad_run,        "Run"},
        {g_sh3_config.pad_reload,     "Evade"},
        {g_sh3_config.pad_flashlight, "Memos"},
        {g_sh3_config.pad_inventory,  "Items"},
        {g_sh3_config.pad_map,        "Map"},
        {g_sh3_config.pad_pause,      "Pause"},
        {g_sh3_config.pad_free_look,  "Look Behind"},
        {g_sh3_config.pad_cancel,     "Cancel"},
    };

    float lbl_sz = 17.5f * scale;
    float key_sz = 12.5f * scale;
    float line_th = std::max(1.0f, 1.15f * scale);

    for (const LiveBindItem &bi : live_binds) {
        if (bi.btn >= PAD_BTN_COUNT) continue;
        const CtrlPt &pt = pts[bi.btn];
        float bg = clamp_f(g_opt.ctrl_btn_glow[bi.btn], 0.0f, 1.0f);

        float bx = img_x0 + pt.u * img_w;
        float by = img_y0 + pt.v * img_h;
        float ax = img_x0 + pt.ax * img_w;
        float ay = img_y0 + pt.ay * img_h;

        ImU32 ln_col = IM_COL32(
            static_cast<int>(184.0f + (246.0f - 184.0f) * bg),
            static_cast<int>(172.0f + (152.0f - 172.0f) * bg),
            static_cast<int>(160.0f + (126.0f - 160.0f) * bg),
            static_cast<int>((78.0f + 150.0f * bg) * alpha));
        ImU32 dot_col = IM_COL32(
            static_cast<int>(218.0f + (255.0f - 218.0f) * bg),
            static_cast<int>(204.0f + (208.0f - 204.0f) * bg),
            static_cast<int>(188.0f + (178.0f - 188.0f) * bg),
            static_cast<int>((135.0f + 120.0f * bg) * alpha));

        float mid_x = (pt.align != 0) ? (ax + (pt.align < 0 ? 18.0f : -18.0f) * scale) : ax;
        float mid_y = (pt.align != 0) ? ay : (ay + ((ay < by) ? 14.0f : -14.0f) * scale);
        dl->AddLine(ImVec2(bx, by), ImVec2(mid_x, mid_y), ln_col, line_th * (1.0f + 0.35f * bg));
        dl->AddLine(ImVec2(mid_x, mid_y), ImVec2(ax, ay), ln_col, line_th * (1.0f + 0.35f * bg));
        dl->AddCircleFilled(ImVec2(bx, by), (2.4f + 1.4f * bg) * scale, dot_col, 12);

        const char *bname = ui_text(modern_pad_btn_name(bi.btn, is_ps));
        const char *slbl = ui_text(bi.short_lbl);
        ImVec2 lsz = serif->CalcTextSizeA(lbl_sz, FLT_MAX, 0.0f, slbl);
        ImVec2 bsz = sans->CalcTextSizeA(key_sz, FLT_MAX, 0.0f, bname);

        ImU32 txt_col = IM_COL32(
            static_cast<int>(184.0f + (255.0f - 184.0f) * bg),
            static_cast<int>(176.0f + (246.0f - 176.0f) * bg),
            static_cast<int>(166.0f + (236.0f - 166.0f) * bg),
            static_cast<int>((182.0f + 73.0f * bg) * alpha));
        ImU32 tag_col = IM_COL32(
            static_cast<int>(174.0f + (236.0f - 174.0f) * bg),
            static_cast<int>(142.0f + (146.0f - 142.0f) * bg),
            static_cast<int>(124.0f + (116.0f - 124.0f) * bg),
            static_cast<int>((165.0f + 85.0f * bg) * alpha));
        ImU32 shd_col = IM_COL32(0, 0, 0, static_cast<int>(205.0f * alpha));

        float pad = 7.0f * scale;
        float tx = ax;
        float ty = ay - lsz.y * 0.56f;
        float sub_x = ax;
        float sub_y = ay + lsz.y * 0.40f;

        if (pt.align < 0) {
            tx    = ax - pad - lsz.x;
            sub_x = ax - pad - bsz.x;
        } else if (pt.align > 0) {
            tx    = ax + pad;
            sub_x = ax + pad;
        } else {
            bool above = (ay < by);
            tx    = ax - lsz.x * 0.5f;
            sub_x = ax - bsz.x * 0.5f;
            ty    = above ? (ay - lsz.y - bsz.y - 3.0f * scale) : (ay + 4.0f * scale);
            sub_y = ty + lsz.y - 1.0f * scale;
        }

        if (bg > 0.05f) {
            float gcx = tx + lsz.x * 0.5f;
            float gcy = ty + lsz.y * 0.5f;
            draw_smooth_radial_glow(dl, gcx, gcy, lsz.x * 0.75f + 16.0f * scale, 16.0f * scale,
                                    186, 72, 54, static_cast<int>(110.0f * alpha * bg));
        }

        dl->AddText(serif, lbl_sz, ImVec2(tx + 1.2f * scale, ty + 1.3f * scale), shd_col, slbl);
        dl->AddText(serif, lbl_sz, ImVec2(tx, ty), txt_col, slbl);
        dl->AddText(sans,  key_sz, ImVec2(sub_x + 1.0f * scale, sub_y + 1.0f * scale), shd_col, bname);
        dl->AddText(sans,  key_sz, ImVec2(sub_x, sub_y), tag_col, bname);
    }
}

}

bool modern_options_active(void) {
    if (!g_opt.active) return false;
    return (rt_frame - g_opt.last_tick_frame) <= 3;
}

void modern_options_on_close_cleanup(void) {
    flush_pending_render_res_if_ready(SDL_GetTicks(), true);
    g_opt.active = false;
    g_opt.closing = false;
    g_opt.in_keybinds_screen = false;
    g_opt.capturing_key = false;
    g_opt.capturing_is_pad = false;
    g_opt.dragging_slider = false;
}

static bool g_saved_native_opts_applied = false;

static void apply_saved_native_options_once(void) {
    // SH3:DE pushed its saved settings into SH3's memory here. On SH4 every setting is applied through
    // SH4's own option bytes (sh4_game.cpp, 0x00524320 wrapper), so nothing is written from here.
    g_saved_native_opts_applied = true;
}

uint32_t modern_options_menu_tick(void) {
    apply_saved_native_options_once();
    Uint64 now_ms = SDL_GetTicks();
    flush_pending_render_res_if_ready(now_ms, false);
    bool fresh_open = !g_opt.active || (rt_frame - g_opt.last_tick_frame > 4);
    g_opt.last_tick_frame = rt_frame;



    if (fresh_open) {
        g_opt.active = true;
        g_opt.closing = false;
        g_opt.open_ms = now_ms;
        g_opt.tab_change_ms = now_ms;
        g_opt.last_render_ms = now_ms;
        g_opt.cur_tab = OPT_TAB_DISPLAY;
        g_opt.in_keybinds_screen = false;
        g_opt.kb_saved_sel_row = 0;
        g_opt.kb_saved_scroll_top = 0;
        g_opt.sel_row = 0;
        g_opt.active_row = 0;
        g_opt.scroll_top = 0;
        g_opt.capturing_key = false;
        g_opt.capturing_is_pad = false;
        g_opt.capture_wait_release = false;
        g_opt.native_sys_dirty = false;
        g_opt.dragging_slider = false;
        g_opt.drag_row_idx = -1;
        g_opt.pointer_mode = false;
        g_opt.hover_tab = -1;
        g_opt.hover_scheme = -1;
        g_opt.hover_row = -1;
        g_opt.pending_wheel = 0.0f;
        memset(g_opt.tab_glow, 0, sizeof(g_opt.tab_glow));
        memset(g_opt.scheme_glow, 0, sizeof(g_opt.scheme_glow));
        memset(g_opt.row_glow, 0, sizeof(g_opt.row_glow));
        memset(g_opt.ctrl_btn_glow, 0, sizeof(g_opt.ctrl_btn_glow));
        g_opt.tab_glow[OPT_TAB_DISPLAY] = 1.0f;
        g_opt.row_glow[0] = 1.0f;

        g_opt.prev_up = g_opt.prev_down = g_opt.prev_left = g_opt.prev_right = true;
        g_opt.prev_tab_l = g_opt.prev_tab_r = true;
        g_opt.prev_confirm = g_opt.prev_cancel = g_opt.prev_del = true;
        g_opt.prev_lmb = g_opt.prev_rmb = true;
        g_opt.repeat_next_ms = now_ms + 300u;
        g_opt.lr_repeat_next_ms = now_ms + 300u;

        float mx = 0.0f, my = 0.0f;
        bool lmb = false, rmb = false;
        if (rt_get_ui_mouse_norm(&mx, &my, &lmb, &rmb)) {
            g_opt.kb_anchor_mx = mx;
            g_opt.kb_anchor_my = my;
            g_opt.prev_lmb = lmb;
            g_opt.prev_rmb = rmb;
        } else {
            g_opt.kb_anchor_mx = -1.0f;
            g_opt.kb_anchor_my = -1.0f;
        }

        g_sh3_config.control_scheme = detected_device_to_scheme(rt_get_detected_input_device());
        g_opt.last_input_seq = rt_get_input_device_seq();

        build_opt_rows_for_tab(g_opt.cur_tab);
        g_opt.sel_row = find_first_selectable_opt_row();
        g_opt.active_row = g_opt.sel_row;
        return 0u;
    }

    if (g_opt.closing) {
        if (now_ms >= g_opt.close_ms + 220u) {
            if (g_opt.native_sys_dirty) {
                apply_sh3_u32_setter(0x0060B360u, 0xEu);
            }
            flush_pending_render_res_if_ready(now_ms, true);
            sh3_save_config();
            g_opt.active = false;
            g_opt.closing = false;
            g_opt.in_keybinds_screen = false;
            g_opt.capturing_key = false;
            g_opt.capturing_is_pad = false;
            g_opt.dragging_slider = false;
            return 1u;
        }
        return 0u;
    }

    if (!g_opt.capturing_key && !g_sh3_config.show_overlay) {
        uint32_t cur_seq = rt_get_input_device_seq();
        if (cur_seq != g_opt.last_input_seq) {
            g_opt.last_input_seq = cur_seq;
            int auto_scheme = detected_device_to_scheme(rt_get_detected_input_device());
            if (auto_scheme != g_sh3_config.control_scheme) {
                OptId prev_id = (g_opt.sel_row >= 0 && g_opt.sel_row < g_opt.row_count)
                    ? g_opt.rows[g_opt.sel_row].id : OPT_CONTROL_SCHEME;
                g_sh3_config.control_scheme = auto_scheme;
                g_opt.dragging_slider = false;
                g_opt.drag_row_idx = -1;
                if (g_opt.cur_tab == OPT_TAB_CONTROLS) {
                    if (prev_id == OPT_MOUSE_SENS && auto_scheme != SCHEME_KB_MOUSE) prev_id = OPT_PAD_SENS;
                    else if (prev_id == OPT_PAD_SENS && auto_scheme == SCHEME_KB_MOUSE) prev_id = OPT_MOUSE_SENS;
                    build_opt_rows_for_tab(OPT_TAB_CONTROLS);
                    if (g_opt.in_keybinds_screen) {
                        g_opt.scroll_top = 0;
                        g_opt.sel_row = find_first_selectable_opt_row();
                        g_opt.tab_change_ms = now_ms;
                        memset(g_opt.row_glow, 0, sizeof(g_opt.row_glow));
                        memset(g_opt.scheme_glow, 0, sizeof(g_opt.scheme_glow));
                        g_opt.scheme_glow[auto_scheme] = 1.0f;
                    } else {
                        int found = -1;
                        for (int r = 0; r < g_opt.row_count; r++) {
                            if (g_opt.rows[r].id == prev_id && opt_row_selectable(r)) { found = r; break; }
                        }
                        if (found >= 0) g_opt.sel_row = found;
                        ensure_opt_sel_visible();
                    }
                    g_opt.active_row = g_opt.pointer_mode ? -1 : g_opt.sel_row;
                }
            }
        }
    }

    build_opt_rows_for_tab(g_opt.cur_tab);

    if (g_sh3_config.show_overlay) {
        return 0u;
    }

    if (g_opt.capturing_key) {
        int nkeys = 0;
        const bool *ks = SDL_GetKeyboardState(&nkeys);
        SDL_MouseButtonFlags mb = SDL_GetMouseState(nullptr, nullptr);
        int pad_down = dinput_pad_poll_any_pressed();

        if (g_opt.capture_wait_release) {
            bool any_down = (mb != 0u) || (pad_down >= 0);
            if (!any_down && ks) {
                for (int i = 0; i < nkeys; i++) {
                    if (ks[i]) { any_down = true; break; }
                }
            }
            if (!any_down) {
                g_opt.capture_wait_release = false;
                g_opt.prev_lmb = false;
                g_opt.prev_rmb = false;
            }
            return 0u;
        }

        if (ks && rt_window_focused() && SDL_SCANCODE_ESCAPE < nkeys && ks[SDL_SCANCODE_ESCAPE]) {
            g_opt.capturing_key = false;
            g_opt.capturing_is_pad = false;
            g_opt.prev_cancel = true;
            play_opt_sfx(4u);
            return 0u;
        }

        if (g_opt.capturing_is_pad) {
            if (pad_down >= 0 && pad_down < PAD_BTN_COUNT) {
                assign_pad_bind_no_conflict(g_opt.capturing_id, static_cast<uint8_t>(pad_down));
                g_opt.capturing_key = false;
                g_opt.capturing_is_pad = false;
                g_opt.prev_confirm = g_opt.prev_cancel = g_opt.prev_del = true;
                g_opt.prev_up = g_opt.prev_down = g_opt.prev_left = g_opt.prev_right = true;
                g_opt.prev_tab_l = g_opt.prev_tab_r = true;
                play_opt_sfx(3u);
                return 0u;
            }
            float mx = 0.0f, my = 0.0f;
            bool lmb = false, rmb = false;
            if (rt_get_ui_mouse_norm(&mx, &my, &lmb, &rmb)) {
                if (rmb && !g_opt.prev_rmb) {
                    g_opt.capturing_key = false;
                    g_opt.capturing_is_pad = false;
                    play_opt_sfx(4u);
                }
                g_opt.prev_lmb = lmb;
                g_opt.prev_rmb = rmb;
            }
            return 0u;
        } else {
            if (rt_window_focused()) {
                uint8_t mbind = 0u;
                if (mb & SDL_BUTTON_LMASK)       mbind = kBindMouseLMB;
                else if (mb & SDL_BUTTON_RMASK)  mbind = kBindMouseRMB;
                else if (mb & SDL_BUTTON_MMASK)  mbind = kBindMouseMMB;
                else if (mb & SDL_BUTTON_X1MASK) mbind = kBindMouseX1;
                else if (mb & SDL_BUTTON_X2MASK) mbind = kBindMouseX2;
                if (mbind != 0u) {
                    assign_keybind_no_conflict(g_opt.capturing_id, mbind);
                    g_opt.capturing_key = false;
                    g_opt.prev_lmb = g_opt.prev_rmb = true;
                    g_opt.prev_confirm = g_opt.prev_cancel = true;
                    play_opt_sfx(3u);
                    return 0u;
                }
                if (ks) {
                    for (int i = 0; i < nkeys; i++) {
                        if (!ks[i]) continue;
                        uint8_t dik = sdl_scancode_to_dik_opt(static_cast<SDL_Scancode>(i));
                        if (dik != 0u) {
                            assign_keybind_no_conflict(g_opt.capturing_id, dik);
                            g_opt.capturing_key = false;
                            g_opt.prev_confirm = true;
                            g_opt.prev_up = g_opt.prev_down = g_opt.prev_left = g_opt.prev_right = true;
                            g_opt.prev_tab_l = g_opt.prev_tab_r = true;
                            play_opt_sfx(3u);
                            return 0u;
                        }
                    }
                }
            }
            return 0u;
        }
    }

    uint32_t pad = dinput_pad_menu_mask();
    bool up_now      = dinput_key_down(SDL_SCANCODE_UP)    || dinput_key_down(SDL_SCANCODE_W) || ((pad & 1u) != 0u);
    bool down_now    = dinput_key_down(SDL_SCANCODE_DOWN)  || dinput_key_down(SDL_SCANCODE_S) || ((pad & 2u) != 0u);
    bool left_now    = dinput_key_down(SDL_SCANCODE_LEFT)  || dinput_key_down(SDL_SCANCODE_A) || ((pad & 4u) != 0u);
    bool right_now   = dinput_key_down(SDL_SCANCODE_RIGHT) || dinput_key_down(SDL_SCANCODE_D) || ((pad & 8u) != 0u);
    bool tab_l_now   = dinput_key_down(SDL_SCANCODE_Q)     || dinput_key_down(SDL_SCANCODE_LEFTBRACKET)  || ((pad & 64u) != 0u);
    bool tab_r_now   = dinput_key_down(SDL_SCANCODE_E)     || dinput_key_down(SDL_SCANCODE_RIGHTBRACKET) || ((pad & 128u) != 0u);
    bool confirm_now = dinput_key_down(SDL_SCANCODE_RETURN)|| dinput_key_down(SDL_SCANCODE_KP_ENTER) ||
                       dinput_key_down(SDL_SCANCODE_SPACE) || ((pad & 16u) != 0u);
    bool cancel_now  = dinput_key_down(SDL_SCANCODE_ESCAPE)|| dinput_key_down(SDL_SCANCODE_BACKSPACE) || ((pad & 32u) != 0u);
    bool del_now     = dinput_key_down(SDL_SCANCODE_DELETE)|| ((pad & 256u) != 0u);

    bool up_trig = up_now && !g_opt.prev_up;
    bool down_trig = down_now && !g_opt.prev_down;
    if ((up_now || down_now) && !(up_trig || down_trig) && now_ms >= g_opt.repeat_next_ms) {
        up_trig = up_now;
        down_trig = down_now;
        g_opt.repeat_next_ms = now_ms + 115u;
    } else if (up_trig || down_trig) {
        g_opt.repeat_next_ms = now_ms + 320u;
    }

    bool left_trig = left_now && !g_opt.prev_left;
    bool right_trig = right_now && !g_opt.prev_right;
    if ((left_now || right_now) && !(left_trig || right_trig) && now_ms >= g_opt.lr_repeat_next_ms) {
        left_trig = left_now;
        right_trig = right_now;
        g_opt.lr_repeat_next_ms = now_ms + 85u;
    } else if (left_trig || right_trig) {
        g_opt.lr_repeat_next_ms = now_ms + 290u;
    }

    bool tab_l_trig   = tab_l_now && !g_opt.prev_tab_l;
    bool tab_r_trig   = tab_r_now && !g_opt.prev_tab_r;
    bool confirm_trig = confirm_now && !g_opt.prev_confirm;
    bool cancel_trig  = cancel_now && !g_opt.prev_cancel;
    bool del_trig     = del_now && !g_opt.prev_del;

    g_opt.prev_up = up_now;
    g_opt.prev_down = down_now;
    g_opt.prev_left = left_now;
    g_opt.prev_right = right_now;
    g_opt.prev_tab_l = tab_l_now;
    g_opt.prev_tab_r = tab_r_now;
    g_opt.prev_confirm = confirm_now;
    g_opt.prev_cancel = cancel_now;
    g_opt.prev_del = del_now;

    float mx = 0.0f, my = 0.0f;
    bool lmb = false, rmb = false;
    bool has_mouse = rt_get_ui_mouse_norm(&mx, &my, &lmb, &rmb);
    bool lmb_click = has_mouse && lmb && !g_opt.prev_lmb;
    bool rmb_click = has_mouse && rmb && !g_opt.prev_rmb;
    g_opt.prev_lmb = has_mouse ? lmb : false;
    g_opt.prev_rmb = has_mouse ? rmb : false;

    if (!lmb) {
        if (g_opt.dragging_slider) {
            g_opt.dragging_slider = false;
            g_opt.drag_row_idx = -1;
            sh3_save_config();
        }
    }

    int vis_cap = opt_visible_row_cap();
    if (fabsf(g_opt.pending_wheel) > 0.1f && g_opt.row_count > vis_cap) {
        int dir = (g_opt.pending_wheel > 0.0f) ? -1 : 1;
        g_opt.pending_wheel = 0.0f;
        int max_scroll = std::max(0, g_opt.row_count - vis_cap);
        g_opt.scroll_top = std::clamp(g_opt.scroll_top + dir, 0, max_scroll);
        if (!g_opt.pointer_mode) {
            int clamped = std::clamp(g_opt.sel_row, g_opt.scroll_top, g_opt.scroll_top + vis_cap - 1);
            if (!opt_row_selectable(clamped)) clamped = step_selectable_opt_row(clamped, dir > 0 ? 1 : -1);
            g_opt.sel_row = clamped;
        }
    } else {
        g_opt.pending_wheel = 0.0f;
    }

    if (g_opt.dragging_slider && has_mouse && lmb &&
        g_opt.drag_row_idx >= 0 && g_opt.drag_row_idx < g_opt.vis_row_count) {
        const NormRect &sr = g_opt.slider_rects[g_opt.drag_row_idx];
        int r_idx = g_opt.vis_row_map[g_opt.drag_row_idx];
        if (r_idx >= 0 && r_idx < g_opt.row_count && sr.x1 > sr.x0 + 0.005f) {
            float t = clamp_f((mx - sr.x0) / (sr.x1 - sr.x0), 0.0f, 1.0f);
            set_opt_slider_norm(g_opt.rows[r_idx].id, t, true);
            g_opt.sel_row = r_idx;
            g_opt.active_row = r_idx;
        }
        return 0u;
    }

    if (has_mouse) {
        if (g_opt.kb_anchor_mx < 0.0f) {
            g_opt.kb_anchor_mx = mx;
            g_opt.kb_anchor_my = my;
        }
        float adx = mx - g_opt.kb_anchor_mx;
        float ady = my - g_opt.kb_anchor_my;
        if (adx * adx + ady * ady > 0.000018f || lmb_click) {
            g_opt.pointer_mode = true;
            g_opt.kb_anchor_mx = mx;
            g_opt.kb_anchor_my = my;
        }
    }

    if (up_trig || down_trig || left_trig || right_trig || tab_l_trig || tab_r_trig || confirm_trig) {
        g_opt.pointer_mode = false;
        if (has_mouse) {
            g_opt.kb_anchor_mx = mx;
            g_opt.kb_anchor_my = my;
        }
    }

    if (tab_l_trig || tab_r_trig) {
        int dir = tab_r_trig ? 1 : -1;
        if (g_opt.in_keybinds_screen) {
            switch_keybind_scheme(g_sh3_config.control_scheme + dir, now_ms);
        } else {
            switch_opt_tab(g_opt.cur_tab + dir, now_ms);
        }
        return 0u;
    }

    if (up_trig && g_opt.row_count > 0) {
        g_opt.sel_row = step_selectable_opt_row(g_opt.sel_row, -1);
        g_opt.active_row = g_opt.sel_row;
        ensure_opt_sel_visible();
        play_opt_sfx(1u);
    } else if (down_trig && g_opt.row_count > 0) {
        g_opt.sel_row = step_selectable_opt_row(g_opt.sel_row, 1);
        g_opt.active_row = g_opt.sel_row;
        ensure_opt_sel_visible();
        play_opt_sfx(1u);
    }

    if ((left_trig || right_trig) && g_opt.sel_row >= 0 && g_opt.sel_row < g_opt.row_count) {
        const OptRowDesc &row = g_opt.rows[g_opt.sel_row];
        g_opt.active_row = g_opt.sel_row;
        if (row.kind == OPT_KIND_ENUM || row.kind == OPT_KIND_SLIDER) {
            step_opt_row(row.id, right_trig ? 1 : -1);
        } else if (g_opt.in_keybinds_screen) {
        }
    }

    if (confirm_trig && g_opt.sel_row >= 0 && g_opt.sel_row < g_opt.row_count) {
        const OptRowDesc &row = g_opt.rows[g_opt.sel_row];
        g_opt.active_row = g_opt.sel_row;
        if (row.kind == OPT_KIND_SUBMENU && row.id == OPT_EDIT_KEYBINDS && !sh4_locked_reason(row.id)) {
            enter_keybinds_screen(now_ms);
            return 0u;
        } else if (row.kind == OPT_KIND_KEY) {
            g_opt.capturing_key = true;
            g_opt.capturing_is_pad = false;
            g_opt.capturing_id = row.id;
            g_opt.capture_wait_release = true;
            play_opt_sfx(3u);
        } else if (row.kind == OPT_KIND_PAD_KEY) {
            g_opt.capturing_key = true;
            g_opt.capturing_is_pad = true;
            g_opt.capturing_id = row.id;
            g_opt.capture_wait_release = true;
            play_opt_sfx(3u);
        } else if (row.kind == OPT_KIND_ACTION && row.id == OPT_RESET_KB_BINDS) {
            sh3_reset_default_keybinds();
            sh3_save_config();
            play_opt_sfx(3u);
        } else if (row.kind == OPT_KIND_SUBMENU && row.id == OPT_SH4_GAME_OPTIONS) {
            play_opt_sfx(3u);
            sh4_options_request_game_options();
            g_opt.closing = true;
            g_opt.close_ms = now_ms;
        } else if (row.kind == OPT_KIND_ACTION && row.id == OPT_RESET_PAD_BINDS) {
            sh3_reset_default_pad_binds();
            sh3_save_config();
            play_opt_sfx(3u);
        } else if (row.kind == OPT_KIND_ENUM) {
            step_opt_row(row.id, 1);
        }
    }

    if (del_trig && g_opt.sel_row >= 0 && g_opt.sel_row < g_opt.row_count) {
        const OptRowDesc &row = g_opt.rows[g_opt.sel_row];
        uint8_t def_val = 0u;
        if (row.kind == OPT_KIND_KEY && keybind_ptr_for_id(row.id, &def_val)) {
            assign_keybind_no_conflict(row.id, def_val);
            play_opt_sfx(5u);
        } else if (row.kind == OPT_KIND_PAD_KEY && pad_bind_ptr_for_id(row.id, &def_val)) {
            assign_pad_bind_no_conflict(row.id, def_val);
            play_opt_sfx(5u);
        }
    }

    if (has_mouse && g_opt.pointer_mode) {
        if (g_opt.in_keybinds_screen) {
            g_opt.hover_tab = -1;
            int h_sch = -1;
            for (int s = 0; s < 3; s++) {
                const NormRect &r = g_opt.scheme_rects[s];
                if (mx >= r.x0 && mx <= r.x1 && my >= r.y0 && my <= r.y1) {
                    h_sch = s;
                    break;
                }
            }
            g_opt.hover_scheme = h_sch;
            if (lmb_click && h_sch >= 0) {
                switch_keybind_scheme(h_sch, now_ms);
                return 0u;
            }
        } else {
            g_opt.hover_scheme = -1;
            int h_tab = -1;
            for (int t = 0; t < OPT_TAB_COUNT; t++) {
                const NormRect &r = g_opt.tab_rects[t];
                if (mx >= r.x0 && mx <= r.x1 && my >= r.y0 && my <= r.y1) {
                    h_tab = t;
                    break;
                }
            }
            g_opt.hover_tab = h_tab;
            if (lmb_click && h_tab >= 0) {
                switch_opt_tab(h_tab, now_ms);
                return 0u;
            }
        }

        int h_vis = -1;
        for (int v = 0; v < g_opt.vis_row_count; v++) {
            int r_idx = g_opt.vis_row_map[v];
            if (!opt_row_selectable(r_idx)) continue;
            const NormRect &r = g_opt.row_rects[v];
            if (mx >= r.x0 && mx <= r.x1 && my >= r.y0 && my <= r.y1) {
                h_vis = v;
                break;
            }
        }

        if (h_vis >= 0) {
            int r_idx = g_opt.vis_row_map[h_vis];
            g_opt.hover_row = r_idx;
            if (r_idx != g_opt.active_row) {
                g_opt.active_row = r_idx;
                g_opt.sel_row = r_idx;
                play_opt_sfx(1u);
            }
            if (lmb_click && r_idx >= 0 && r_idx < g_opt.row_count) {
                const OptRowDesc &row = g_opt.rows[r_idx];
                if (row.kind == OPT_KIND_SLIDER) {
                    const NormRect &sr = g_opt.slider_rects[h_vis];
                    if (sr.x1 > sr.x0 + 0.005f && mx >= sr.x0 - 0.015f && mx <= sr.x1 + 0.015f) {
                        float t = clamp_f((mx - sr.x0) / (sr.x1 - sr.x0), 0.0f, 1.0f);
                        set_opt_slider_norm(row.id, t, true);
                        g_opt.dragging_slider = true;
                        g_opt.drag_row_idx = h_vis;
                    }
                } else if (row.kind == OPT_KIND_ENUM) {
                    const NormRect &al = g_opt.arrow_l_rects[h_vis];
                    const NormRect &ar = g_opt.arrow_r_rects[h_vis];
                    if (mx >= al.x0 && mx <= al.x1 && my >= al.y0 && my <= al.y1) {
                        step_opt_row(row.id, -1);
                    } else if (mx >= ar.x0 && mx <= ar.x1 && my >= ar.y0 && my <= ar.y1) {
                        step_opt_row(row.id, 1);
                    } else {
                        step_opt_row(row.id, 1);
                    }
                } else if (row.kind == OPT_KIND_SUBMENU && row.id == OPT_EDIT_KEYBINDS && !sh4_locked_reason(row.id)) {
                    enter_keybinds_screen(now_ms);
                    return 0u;
                } else if (row.kind == OPT_KIND_KEY) {
                    g_opt.capturing_key = true;
                    g_opt.capturing_is_pad = false;
                    g_opt.capturing_id = row.id;
                    g_opt.capture_wait_release = true;
                    play_opt_sfx(3u);
                } else if (row.kind == OPT_KIND_PAD_KEY) {
                    g_opt.capturing_key = true;
                    g_opt.capturing_is_pad = true;
                    g_opt.capturing_id = row.id;
                    g_opt.capture_wait_release = true;
                    play_opt_sfx(3u);
                } else if (row.kind == OPT_KIND_ACTION && row.id == OPT_RESET_KB_BINDS) {
                    sh3_reset_default_keybinds();
                    sh3_save_config();
                    play_opt_sfx(3u);
                } else if (row.kind == OPT_KIND_ACTION && row.id == OPT_RESET_PAD_BINDS) {
                    sh3_reset_default_pad_binds();
                    sh3_save_config();
                    play_opt_sfx(3u);
                } else if (row.kind == OPT_KIND_SUBMENU && row.id == OPT_SH4_GAME_OPTIONS) {
                    play_opt_sfx(3u);
                    sh4_options_request_game_options();
                    g_opt.closing = true;
                    g_opt.close_ms = now_ms;
                }
            }
        } else {
            g_opt.hover_row = -1;
            g_opt.active_row = -1;
        }
    } else if (!g_opt.pointer_mode) {
        g_opt.hover_tab = -1;
        g_opt.hover_scheme = -1;
        g_opt.hover_row = -1;
        g_opt.active_row = g_opt.sel_row;
    }

    if (cancel_trig || rmb_click) {
        if (g_opt.in_keybinds_screen) {
            exit_keybinds_screen(now_ms);
            return 0u;
        }
        play_opt_sfx(4u);
        g_opt.closing = true;
        g_opt.close_ms = now_ms;
        g_opt.capturing_key = false;
        g_opt.capturing_is_pad = false;
        g_opt.dragging_slider = false;
        return 0u;
    }

    return 0u;
}

void modern_render_options_menu(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (!modern_options_active()) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (!dl || vp_w < 100.0f || vp_h < 100.0f) return;

    ImFont *serif = d3d12_get_serif_font();
    ImFont *sans  = d3d12_get_sans_font();
    if (!serif) serif = ImGui::GetFont();
    if (!sans)  sans  = ImGui::GetFont();

    const ImGuiIO &io = ImGui::GetIO();
    if (!g_sh3_config.show_overlay && fabsf(io.MouseWheel) > 0.01f) {
        g_opt.pending_wheel += io.MouseWheel;
    }

    Uint64 now_ms = SDL_GetTicks();
    float dt = (g_opt.last_render_ms > 0) ? clamp_f(static_cast<float>(now_ms - g_opt.last_render_ms) * 0.001f, 0.001f, 0.05f) : (1.0f / 60.0f);
    g_opt.last_render_ms = now_ms;

    float ui_fade = ease_out_cubic(clamp_f(static_cast<float>(now_ms - g_opt.open_ms) * 0.001f / 0.34f, 0.0f, 1.0f));
    float tab_fade = ease_out_cubic(clamp_f(static_cast<float>(now_ms - g_opt.tab_change_ms) * 0.001f / 0.22f, 0.0f, 1.0f));
    float body_alpha = ui_fade * (0.20f + 0.80f * tab_fade);

    const float scale = clamp_f(vp_h / 1080.0f, 0.55f, 2.2f);
    const float t_sec = static_cast<float>(now_ms) * 0.001f;
    const float pulse = 0.94f + 0.06f * sinf(t_sec * 2.2f);
    const float glow_in  = 1.0f - expf(-11.0f * dt);
    const float glow_out = 1.0f - expf(-9.0f * dt);

    const bool show_ctrl_diag = (g_opt.cur_tab == OPT_TAB_CONTROLS) &&
                                (g_sh3_config.control_scheme == SCHEME_XBOX ||
                                 g_sh3_config.control_scheme == SCHEME_PS);
    const bool diag_is_ps     = (g_sh3_config.control_scheme == SCHEME_PS);

    {
        uint32_t bg_w = 0, bg_h = 0;
        uint64_t bg_tex = d3d12_get_options_bg_tex(&bg_w, &bg_h);
        if (bg_tex != 0ull && bg_w > 0u && bg_h > 0u) {
            float src_asp = static_cast<float>(bg_w) / static_cast<float>(bg_h);
            float dst_asp = vp_w / vp_h;
            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
            if (dst_asp > src_asp) {
                float keep = src_asp / dst_asp;
                v0 = (1.0f - keep) * 0.5f;
                v1 = 1.0f - v0;
            } else if (dst_asp < src_asp) {
                float keep = dst_asp / src_asp;
                u0 = (1.0f - keep) * 0.5f;
                u1 = 1.0f - u0;
            }
            dl->AddImage(static_cast<ImTextureID>(bg_tex),
                         ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h),
                         ImVec2(u0, v0), ImVec2(u1, v1),
                         IM_COL32(255, 255, 255, 255));
        }
    }

    {
        ImU32 blk_hi  = IM_COL32(4, 3, 3, static_cast<int>(246.0f * ui_fade));
        ImU32 blk_mid = IM_COL32(4, 3, 3, static_cast<int>(195.0f * ui_fade));
        ImU32 blk_0   = IM_COL32(4, 3, 3, 0);

        float top_solid = vp_y + vp_h * 0.118f;
        float top_fade  = vp_y + vp_h * 0.185f;
        dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, top_solid), blk_hi);
        dl->AddRectFilledMultiColor(ImVec2(vp_x, top_solid), ImVec2(vp_x + vp_w, top_fade),
                                    blk_hi, blk_hi, blk_0, blk_0);

        float bot_fade  = vp_y + vp_h * 0.775f;
        float bot_solid = vp_y + vp_h * 0.835f;
        dl->AddRectFilledMultiColor(ImVec2(vp_x, bot_fade), ImVec2(vp_x + vp_w, bot_solid),
                                    blk_0, blk_0, blk_hi, blk_hi);
        dl->AddRectFilled(ImVec2(vp_x, bot_solid), ImVec2(vp_x + vp_w, vp_y + vp_h), blk_hi);

        if (show_ctrl_diag) {
            draw_smooth_radial_glow(dl, vp_x + vp_w * 0.275f, vp_y + vp_h * 0.485f,
                                    vp_w * 0.28f, vp_h * 0.37f,
                                    8, 5, 5, static_cast<int>(178.0f * ui_fade));
            draw_smooth_radial_glow(dl, vp_x + vp_w * 0.742f, vp_y + vp_h * 0.485f,
                                    vp_w * 0.29f, vp_h * 0.36f,
                                    6, 4, 4, static_cast<int>(165.0f * ui_fade));
        } else {
            draw_smooth_radial_glow(dl, vp_x + vp_w * 0.535f, vp_y + vp_h * 0.485f,
                                    vp_w * 0.36f, vp_h * 0.36f,
                                    8, 5, 5, static_cast<int>(165.0f * ui_fade));
        }
        dl->AddRectFilledMultiColor(ImVec2(vp_x, top_solid), ImVec2(vp_x + vp_w * 0.09f, bot_solid),
                                    blk_mid, blk_0, blk_0, blk_mid);
        dl->AddRectFilledMultiColor(ImVec2(vp_x + vp_w * 0.91f, top_solid), ImVec2(vp_x + vp_w, bot_solid),
                                    blk_0, blk_mid, blk_mid, blk_0);
    }

    if (!g_opt.in_keybinds_screen) {
        float tab_sz    = 33.5f * scale;
        float tab_track = 3.0f * scale;
        float tab_gap   = 56.0f * scale;
        float tab_cy    = vp_y + vp_h * 0.068f;

        float widths[OPT_TAB_COUNT] = {};
        float total_w = 0.0f;
        for (int i = 0; i < OPT_TAB_COUNT; i++) {
            widths[i] = measure_tracked_text_utf8(serif, tab_sz, tab_track, kOptTabNames[i]);
            total_w += widths[i];
            if (i + 1 < OPT_TAB_COUNT) total_w += tab_gap;
        }

        float cur_x = vp_x + (vp_w - total_w) * 0.5f;
        for (int i = 0; i < OPT_TAB_COUNT; i++) {
            bool is_cur = (i == g_opt.cur_tab);
            bool is_hov = (g_opt.pointer_mode && g_opt.hover_tab == i);
            float target = is_cur ? 1.0f : (is_hov ? 0.45f : 0.0f);
            float rate = (target > g_opt.tab_glow[i]) ? glow_in : glow_out;
            g_opt.tab_glow[i] += (target - g_opt.tab_glow[i]) * rate;
            float g = clamp_f(g_opt.tab_glow[i], 0.0f, 1.0f);

            float tcx = cur_x + widths[i] * 0.5f;
            float hit_pad_x = 22.0f * scale;
            float hit_pad_y = 22.0f * scale;
            g_opt.tab_rects[i] = {
                (cur_x - hit_pad_x - vp_x) / vp_w,
                (tab_cy - hit_pad_y - vp_y) / vp_h,
                (cur_x + widths[i] + hit_pad_x - vp_x) / vp_w,
                (tab_cy + hit_pad_y - vp_y) / vp_h,
            };

            if (g > 0.005f) {
                float gw = widths[i] * 0.72f + 46.0f * scale;
                float gh = 36.0f * scale;
                draw_smooth_radial_glow(dl, tcx, tab_cy, gw, gh,
                                        186, 108, 76, static_cast<int>(138.0f * ui_fade * g * pulse));
            }

            int tr = static_cast<int>(148.0f + (254.0f - 148.0f) * g);
            int tg = static_cast<int>(140.0f + (248.0f - 140.0f) * g);
            int tb = static_cast<int>(132.0f + (238.0f - 132.0f) * g);
            int ta = static_cast<int>((188.0f + (255.0f - 188.0f) * g) * ui_fade);
            ImU32 col = IM_COL32(tr, tg, tb, ta);
            ImU32 shd = IM_COL32(0, 0, 0, static_cast<int>((190.0f + 50.0f * g) * ui_fade));

            draw_tracked_text_left(dl, serif, tab_sz, cur_x, tab_cy - tab_sz * 0.52f, tab_track,
                                   col, shd, 1.8f * scale, kOptTabNames[i]);
            cur_x += widths[i] + tab_gap;
        }
    } else {
        static const char *kSchemeTabs[3] = {"KEYBOARD & MOUSE", "XBOX CONTROLLER", "PLAYSTATION CONTROLLER"};
        float sub_sz = 15.0f * scale;
        draw_tracked_text_centered(dl, sans, sub_sz, vp_x + vp_w * 0.50f, vp_y + vp_h * 0.024f, 4.2f * scale,
                                   IM_COL32(182, 166, 152, static_cast<int>(198.0f * ui_fade)),
                                   IM_COL32(0, 0, 0, static_cast<int>(185.0f * ui_fade)),
                                   1.2f * scale, "CONTROLS  /  EDIT KEYBINDINGS");

        float tab_sz    = 28.5f * scale;
        float tab_track = 2.6f * scale;
        float tab_gap   = 52.0f * scale;
        float tab_cy    = vp_y + vp_h * 0.077f;

        float widths[3] = {};
        float total_w = 0.0f;
        for (int s = 0; s < 3; s++) {
            widths[s] = measure_tracked_text_utf8(serif, tab_sz, tab_track, kSchemeTabs[s]);
            total_w += widths[s];
            if (s + 1 < 3) total_w += tab_gap;
        }

        int cur_scheme = std::clamp(g_sh3_config.control_scheme, 0, 2);
        float cur_x = vp_x + (vp_w - total_w) * 0.5f;
        for (int s = 0; s < 3; s++) {
            bool is_cur = (s == cur_scheme);
            bool is_hov = (g_opt.pointer_mode && g_opt.hover_scheme == s);
            float target = is_cur ? 1.0f : (is_hov ? 0.45f : 0.0f);
            float rate = (target > g_opt.scheme_glow[s]) ? glow_in : glow_out;
            g_opt.scheme_glow[s] += (target - g_opt.scheme_glow[s]) * rate;
            float g = clamp_f(g_opt.scheme_glow[s], 0.0f, 1.0f);

            float tcx = cur_x + widths[s] * 0.5f;
            float hit_pad_x = 18.0f * scale;
            float hit_pad_y = 20.0f * scale;
            g_opt.scheme_rects[s] = {
                (cur_x - hit_pad_x - vp_x) / vp_w,
                (tab_cy - hit_pad_y - vp_y) / vp_h,
                (cur_x + widths[s] + hit_pad_x - vp_x) / vp_w,
                (tab_cy + hit_pad_y - vp_y) / vp_h,
            };

            if (g > 0.005f) {
                float gw = widths[s] * 0.68f + 42.0f * scale;
                float gh = 32.0f * scale;
                draw_smooth_radial_glow(dl, tcx, tab_cy, gw, gh,
                                        186, 108, 76, static_cast<int>(136.0f * ui_fade * g * pulse));
            }

            int tr = static_cast<int>(146.0f + (254.0f - 146.0f) * g);
            int tg = static_cast<int>(138.0f + (248.0f - 138.0f) * g);
            int tb = static_cast<int>(130.0f + (238.0f - 130.0f) * g);
            int ta = static_cast<int>((185.0f + (255.0f - 185.0f) * g) * ui_fade);
            ImU32 col = IM_COL32(tr, tg, tb, ta);
            ImU32 shd = IM_COL32(0, 0, 0, static_cast<int>((190.0f + 50.0f * g) * ui_fade));

            draw_tracked_text_left(dl, serif, tab_sz, cur_x, tab_cy - tab_sz * 0.52f, tab_track,
                                   col, shd, 1.8f * scale, kSchemeTabs[s]);
            cur_x += widths[s] + tab_gap;
        }
    }

    {
        int vis_cap = opt_visible_row_cap();
        int vis_n = std::min(vis_cap, std::max(0, g_opt.row_count - g_opt.scroll_top));
        g_opt.vis_row_count = vis_n;

        float row_sz    = (show_ctrl_diag ? 27.5f : 31.5f) * scale;
        float row_track = (show_ctrl_diag ? 0.6f : 0.9f) * scale;
        float row_step  = (g_opt.row_count >= 9) ? (vp_h * 0.0605f) : (vp_h * 0.0645f);
        float list_h    = static_cast<float>(std::max(vis_n, 1) - 1) * row_step;
        float start_cy  = (vis_n <= 6) ? (vp_y + vp_h * 0.475f - list_h * 0.5f) : (vp_y + vp_h * 0.222f);

        float label_x = vp_x + vp_w * (show_ctrl_diag ? 0.082f : 0.348f);
        float val_x   = vp_x + vp_w * (show_ctrl_diag ? 0.292f : 0.628f);
        float row_x0  = vp_x + vp_w * (show_ctrl_diag ? 0.064f : 0.320f);
        float row_x1  = vp_x + vp_w * (show_ctrl_diag ? 0.472f : 0.805f);
        float glow_cx = vp_x + vp_w * (show_ctrl_diag ? 0.268f : 0.550f);
        float glow_hw = vp_w * (show_ctrl_diag ? 0.228f : 0.280f);
        float glow_hh = (show_ctrl_diag ? 26.5f : 30.0f) * scale;
        float sb_x    = vp_x + vp_w * (show_ctrl_diag ? 0.484f : 0.820f);

        for (int r = 0; r < g_opt.row_count; r++) {
            bool is_act = (r == g_opt.active_row && opt_row_selectable(r));
            float target = is_act ? 1.0f : 0.0f;
            float rate = (target > g_opt.row_glow[r]) ? glow_in : glow_out;
            g_opt.row_glow[r] += (target - g_opt.row_glow[r]) * rate;
        }

        for (int v = 0; v < vis_n; v++) {
            int r_idx = g_opt.scroll_top + v;
            g_opt.vis_row_map[v] = r_idx;
            const OptRowDesc &row = g_opt.rows[r_idx];

            float cy = start_cy + static_cast<float>(v) * row_step;
            float g  = clamp_f(g_opt.row_glow[r_idx], 0.0f, 1.0f);

            g_opt.row_rects[v] = {
                (row_x0 - vp_x) / vp_w,
                (cy - row_step * 0.48f - vp_y) / vp_h,
                (row_x1 - vp_x) / vp_w,
                (cy + row_step * 0.48f - vp_y) / vp_h,
            };
            g_opt.arrow_l_rects[v] = {0, 0, 0, 0};
            g_opt.arrow_r_rects[v] = {0, 0, 0, 0};
            g_opt.slider_rects[v]  = {0, 0, 0, 0};

            if (row.kind == OPT_KIND_HEADER) {
                float hdr_sz = (show_ctrl_diag ? 16.5f : 18.0f) * scale;
                float hdr_tr = 4.2f * scale;
                ImU32 hcol = IM_COL32(204, 152, 128, static_cast<int>(195.0f * body_alpha));
                ImU32 hshd = IM_COL32(0, 0, 0, static_cast<int>(190.0f * body_alpha));
                draw_tracked_text_left(dl, sans, hdr_sz, label_x, cy - hdr_sz * 0.42f + 2.0f * scale,
                                       hdr_tr, hcol, hshd, 1.2f * scale, row.label);
                continue;
            }

            if (g > 0.005f) {
                draw_smooth_radial_glow(dl, glow_cx, cy, glow_hw, glow_hh,
                                        178, 72, 54, static_cast<int>(158.0f * body_alpha * g * pulse));
                draw_smooth_radial_glow(dl, glow_cx, cy, glow_hw * 0.72f, glow_hh * 0.56f,
                                        236, 168, 138, static_cast<int>(68.0f * body_alpha * g * pulse));
            }

            int tr = static_cast<int>(184.0f + (255.0f - 184.0f) * g);
            int tg = static_cast<int>(177.0f + (250.0f - 177.0f) * g);
            int tb = static_cast<int>(167.0f + (242.0f - 167.0f) * g);
            int ta = static_cast<int>((218.0f + (255.0f - 218.0f) * g) * body_alpha);
            ImU32 col = IM_COL32(tr, tg, tb, ta);
            ImU32 shd = IM_COL32(0, 0, 0, static_cast<int>((205.0f + 38.0f * g) * body_alpha));

            draw_tracked_text_left(dl, serif, row_sz, label_x, cy - row_sz * 0.52f, row_track,
                                   col, shd, 1.8f * scale, row.label);

            char val_str[64] = {};
            float slider_t = 0.0f;
            format_opt_value(row.id, val_str, sizeof(val_str), &slider_t);

            const bool sh4_lock = sh4_locked_reason(row.id) != nullptr;
            if (row.kind == OPT_KIND_SLIDER && !sh4_lock) {
                float rail_x0 = val_x + 8.0f * scale;
                float rail_w  = vp_w * (show_ctrl_diag ? 0.105f : 0.125f);
                float rail_x1 = rail_x0 + rail_w;
                float brk_h   = 6.5f * scale;
                float brk_w   = 3.8f * scale;
                float thick   = std::max(1.1f, 1.4f * scale);

                g_opt.slider_rects[v] = {
                    (rail_x0 - vp_x) / vp_w,
                    (cy - row_step * 0.42f - vp_y) / vp_h,
                    (rail_x1 - vp_x) / vp_w,
                    (cy + row_step * 0.42f - vp_y) / vp_h,
                };

                ImU32 brk_col  = IM_COL32(188, 178, 166, static_cast<int>((165.0f + 75.0f * g) * body_alpha));
                ImU32 rail_bg  = IM_COL32(142, 134, 126, static_cast<int>((140.0f + 50.0f * g) * body_alpha));
                ImU32 rail_fg  = IM_COL32(246, 236, 224, static_cast<int>((195.0f + 60.0f * g) * body_alpha));
                ImU32 thumb_c  = IM_COL32(255, 250, 242, static_cast<int>((220.0f + 35.0f * g) * body_alpha));

                dl->AddLine(ImVec2(rail_x0 - brk_w, cy - brk_h), ImVec2(rail_x0 - brk_w, cy + brk_h), brk_col, thick);
                dl->AddLine(ImVec2(rail_x0 - brk_w, cy - brk_h), ImVec2(rail_x0, cy - brk_h), brk_col, thick);
                dl->AddLine(ImVec2(rail_x0 - brk_w, cy + brk_h), ImVec2(rail_x0, cy + brk_h), brk_col, thick);

                dl->AddLine(ImVec2(rail_x1 + brk_w, cy - brk_h), ImVec2(rail_x1 + brk_w, cy + brk_h), brk_col, thick);
                dl->AddLine(ImVec2(rail_x1, cy - brk_h), ImVec2(rail_x1 + brk_w, cy - brk_h), brk_col, thick);
                dl->AddLine(ImVec2(rail_x1, cy + brk_h), ImVec2(rail_x1 + brk_w, cy + brk_h), brk_col, thick);

                float thumb_x = rail_x0 + rail_w * clamp_f(slider_t, 0.0f, 1.0f);
                dl->AddLine(ImVec2(rail_x0, cy), ImVec2(rail_x1, cy), rail_bg, thick);
                if (thumb_x > rail_x0 + 1.0f) {
                    dl->AddLine(ImVec2(rail_x0, cy), ImVec2(thumb_x, cy), rail_fg, thick * 1.45f);
                }

                float thumb_r = (4.5f + 1.1f * g) * scale;
                if (g > 0.05f) {
                    dl->AddCircleFilled(ImVec2(thumb_x, cy), thumb_r * 2.1f,
                                        IM_COL32(236, 152, 118, static_cast<int>(72.0f * body_alpha * g)), 20);
                }
                dl->AddCircleFilled(ImVec2(thumb_x, cy), thumb_r, thumb_c, 20);

                draw_tracked_text_left(dl, serif, row_sz * 0.94f, rail_x1 + 16.0f * scale, cy - row_sz * 0.49f,
                                       row_track, col, shd, 1.6f * scale, val_str);
            } else if (row.kind == OPT_KIND_ENUM || sh4_lock) {
                bool is_locked_enum = sh4_lock || (row.id == OPT_RENDER_TIER && dx_upscaler_is_scaling_active()) ||
                                      (row.id == OPT_ANTI_ALIASING &&
                                       (g_sh3_config.dx12_upscaler == UPSCALER_DLSS || g_sh3_config.dx12_upscaler == UPSCALER_FSR));
                ImU32 vcol = is_locked_enum
                    ? IM_COL32(168, 158, 148, static_cast<int>((150.0f + 50.0f * g) * body_alpha))
                    : col;
                float vw = measure_tracked_text_utf8(serif, row_sz, row_track, val_str);
                draw_tracked_text_left(dl, serif, row_sz, val_x, cy - row_sz * 0.52f, row_track,
                                       vcol, shd, 1.8f * scale, val_str);

                if (g > 0.04f && !is_locked_enum) {
                    float arr_a = body_alpha * g;
                    ImU32 arr_c = IM_COL32(246, 236, 224, static_cast<int>(235.0f * arr_a));
                    float chev_w = 5.2f * scale;
                    float chev_h = 5.8f * scale;
                    float thick  = std::max(1.35f, 1.65f * scale);

                    float lx = val_x - 18.0f * scale;
                    dl->AddLine(ImVec2(lx + chev_w, cy - chev_h), ImVec2(lx, cy), arr_c, thick);
                    dl->AddLine(ImVec2(lx, cy), ImVec2(lx + chev_w, cy + chev_h), arr_c, thick);

                    float rx = val_x + vw + 18.0f * scale;
                    dl->AddLine(ImVec2(rx - chev_w, cy - chev_h), ImVec2(rx, cy), arr_c, thick);
                    dl->AddLine(ImVec2(rx, cy), ImVec2(rx - chev_w, cy + chev_h), arr_c, thick);

                    g_opt.arrow_l_rects[v] = {
                        (lx - 14.0f * scale - vp_x) / vp_w,
                        (cy - row_step * 0.45f - vp_y) / vp_h,
                        (lx + 16.0f * scale - vp_x) / vp_w,
                        (cy + row_step * 0.45f - vp_y) / vp_h,
                    };
                    g_opt.arrow_r_rects[v] = {
                        (rx - 16.0f * scale - vp_x) / vp_w,
                        (cy - row_step * 0.45f - vp_y) / vp_h,
                        (rx + 18.0f * scale - vp_x) / vp_w,
                        (cy + row_step * 0.45f - vp_y) / vp_h,
                    };
                }
            } else if (row.kind == OPT_KIND_SUBMENU) {
                float vw = measure_tracked_text_utf8(serif, row_sz * 0.94f, row_track, val_str);
                draw_tracked_text_left(dl, serif, row_sz * 0.94f, val_x, cy - row_sz * 0.49f, row_track,
                                       col, shd, 1.8f * scale, val_str);
                float rx = val_x + vw + 16.0f * scale;
                float chev_w = 5.2f * scale;
                float chev_h = 5.8f * scale;
                ImU32 chev_c = IM_COL32(236, 222, 206, static_cast<int>((145.0f + 100.0f * g) * body_alpha));
                dl->AddLine(ImVec2(rx - chev_w, cy - chev_h), ImVec2(rx, cy), chev_c, std::max(1.3f, 1.6f * scale));
                dl->AddLine(ImVec2(rx, cy), ImVec2(rx - chev_w, cy + chev_h), chev_c, std::max(1.3f, 1.6f * scale));
            } else if (row.kind == OPT_KIND_KEY || row.kind == OPT_KIND_PAD_KEY) {
                bool is_cap = (g_opt.capturing_key && g_opt.capturing_id == row.id);
                ImU32 kcol = is_cap
                    ? IM_COL32(252, 198, 134, static_cast<int>((185.0f + 70.0f * sinf(t_sec * 6.0f)) * body_alpha))
                    : col;
                float tx = val_x;
                if (!is_cap) {   // icon of the bound key / button in front of its name
                    const char *icon = (row.kind == OPT_KIND_KEY)
                        ? key_label_icon(val_str)
                        : pad_label_icon(val_str, g_sh3_config.control_scheme == SCHEME_PS);
                    const float isz = row_sz * 1.45f;
                    if (icon && draw_prompt_icon(dl, icon, val_x - 4.0f * scale, cy, isz, body_alpha))
                        tx = val_x + isz + 2.0f * scale;
                }
                draw_tracked_text_left(dl, serif, row_sz, tx, cy - row_sz * 0.52f, row_track,
                                       kcol, shd, 1.8f * scale, val_str);
            } else {
                draw_tracked_text_left(dl, serif, row_sz * 0.94f, val_x, cy - row_sz * 0.50f, row_track,
                                       col, shd, 1.8f * scale, val_str);
            }
        }

        if (g_opt.row_count > vis_cap) {
            float track_y0 = start_cy - row_step * 0.42f;
            float track_y1 = start_cy + static_cast<float>(vis_n - 1) * row_step + row_step * 0.42f;
            float track_h  = std::max(24.0f, track_y1 - track_y0);
            float track_w  = std::max(1.5f, 2.2f * scale);
            int max_scroll = std::max(1, g_opt.row_count - vis_cap);
            float vis_frac = clamp_f(static_cast<float>(vis_cap) / static_cast<float>(g_opt.row_count), 0.18f, 0.92f);
            float thumb_h  = std::max(20.0f * scale, track_h * vis_frac);
            float scroll_t = clamp_f(static_cast<float>(g_opt.scroll_top) / static_cast<float>(max_scroll), 0.0f, 1.0f);
            float thumb_y0 = track_y0 + (track_h - thumb_h) * scroll_t;

            dl->AddRectFilled(ImVec2(sb_x, track_y0), ImVec2(sb_x + track_w, track_y1),
                              IM_COL32(150, 138, 128, static_cast<int>(54.0f * body_alpha)), track_w * 0.5f);
            dl->AddRectFilled(ImVec2(sb_x - 0.3f * scale, thumb_y0), ImVec2(sb_x + track_w + 0.3f * scale, thumb_y0 + thumb_h),
                              IM_COL32(226, 178, 152, static_cast<int>(188.0f * body_alpha)),
                              track_w * 0.6f);
        }
    }

    if (show_ctrl_diag) {
        int highlighted_btn = -1;
        int cur_idx = (g_opt.active_row >= 0 && g_opt.active_row < g_opt.row_count) ? g_opt.active_row : -1;
        if (cur_idx >= 0 && g_opt.rows[cur_idx].kind == OPT_KIND_PAD_KEY) {
            uint8_t *pp = pad_bind_ptr_for_id(g_opt.rows[cur_idx].id);
            if (pp && *pp < PAD_BTN_COUNT) {
                highlighted_btn = static_cast<int>(*pp);
            }
        }
        draw_controller_diagram(dl, serif, sans, vp_x, vp_y, vp_w, vp_h, scale, body_alpha, pulse,
                                glow_in, glow_out, diag_is_ps, highlighted_btn);
    }

    {
        int desc_idx = (g_opt.active_row >= 0 && g_opt.active_row < g_opt.row_count)
            ? g_opt.active_row
            : g_opt.sel_row;
        const char *desc = (desc_idx >= 0 && desc_idx < g_opt.row_count) ? g_opt.rows[desc_idx].desc : "";
        if (desc_idx >= 0 && desc_idx < g_opt.row_count) {
            if (const char *why = sh4_locked_reason(g_opt.rows[desc_idx].id)) desc = why;
        }
        if (g_opt.capturing_key) {
            desc = g_opt.capturing_is_pad
                ? "Press any controller button or trigger to bind this action, or press ESC to cancel."
                : "Press any keyboard key or mouse button to bind this action, or press ESC to cancel.";
        }
        if (desc && *desc) {
            float desc_sz = 23.5f * scale;
            float desc_y  = vp_y + vp_h * 0.858f;
            draw_tracked_text_centered(dl, serif, desc_sz, vp_x + vp_w * 0.50f, desc_y, 0.5f * scale,
                                       IM_COL32(204, 196, 186, static_cast<int>(232.0f * ui_fade)),
                                       IM_COL32(0, 0, 0, static_cast<int>(215.0f * ui_fade)),
                                       1.4f * scale, desc);
        }
    }

    {
        float bar_cy     = vp_y + vp_h * 0.942f;
        float right_edge = vp_x + vp_w * 0.952f;
        float gap        = 24.0f * scale;

        if (g_opt.capturing_key) {
            float w_esc = measure_keycap_prompt(sans, serif, scale, "ESC", "Cancel");
            draw_keycap_prompt(dl, sans, serif, right_edge - w_esc, bar_cy, scale, ui_fade, "ESC", "Cancel", nullptr);
        } else {
            int cur_idx = (g_opt.active_row >= 0 && g_opt.active_row < g_opt.row_count) ? g_opt.active_row : g_opt.sel_row;
            OptRowKind rkind = (cur_idx >= 0 && cur_idx < g_opt.row_count) ? g_opt.rows[cur_idx].kind : OPT_KIND_ENUM;
            const char *tab_lbl = g_opt.in_keybinds_screen ? "Scheme" : "Tab";

            float w_tab = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_TABS, tab_lbl);
            float w_esc = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CANCEL, "Back");
            if (rkind == OPT_KIND_KEY || rkind == OPT_KIND_PAD_KEY) {
                float w_ent = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CONFIRM, "Rebind");
                float w_del = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_RESET, "Default");
                float total = w_ent + gap + w_del + gap + w_tab + gap + w_esc;
                float nx = right_edge - total;
                draw_role_prompt(dl, sans, serif, nx, bar_cy, scale, ui_fade, PROMPT_ROLE_CONFIRM, "Rebind", &nx);
                draw_role_prompt(dl, sans, serif, nx + gap, bar_cy, scale, ui_fade, PROMPT_ROLE_RESET, "Default", &nx);
                draw_role_prompt(dl, sans, serif, nx + gap, bar_cy, scale, ui_fade, PROMPT_ROLE_TABS, tab_lbl, &nx);
                draw_role_prompt(dl, sans, serif, nx + gap, bar_cy, scale, ui_fade, PROMPT_ROLE_CANCEL, "Back", nullptr);
            } else if (rkind == OPT_KIND_SUBMENU || rkind == OPT_KIND_ACTION) {
                float w_sel = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CONFIRM, "Select");
                float total = w_sel + gap + w_tab + gap + w_esc;
                float nx = right_edge - total;
                draw_role_prompt(dl, sans, serif, nx, bar_cy, scale, ui_fade, PROMPT_ROLE_CONFIRM, "Select", &nx);
                draw_role_prompt(dl, sans, serif, nx + gap, bar_cy, scale, ui_fade, PROMPT_ROLE_TABS, tab_lbl, &nx);
                draw_role_prompt(dl, sans, serif, nx + gap, bar_cy, scale, ui_fade, PROMPT_ROLE_CANCEL, "Back", nullptr);
            } else {
                float w_adj = measure_arrow_keycap_prompt(sans, serif, scale, "Adjust");
                float total = w_adj + gap + w_tab + gap + w_esc;
                float nx = right_edge - total;
                draw_arrow_keycap_prompt(dl, sans, serif, nx, bar_cy, scale, ui_fade, true, "Adjust", &nx);
                draw_role_prompt(dl, sans, serif, nx + gap, bar_cy, scale, ui_fade, PROMPT_ROLE_TABS, tab_lbl, &nx);
                draw_role_prompt(dl, sans, serif, nx + gap, bar_cy, scale, ui_fade, PROMPT_ROLE_CANCEL, "Back", nullptr);
            }
        }
    }

    {
        float in_black = 1.0f - ease_out_cubic(clamp_f(static_cast<float>(now_ms - g_opt.open_ms) * 0.001f / 0.26f, 0.0f, 1.0f));
        float out_black = g_opt.closing
            ? ease_in_out_cubic(clamp_f(static_cast<float>(now_ms - g_opt.close_ms) * 0.001f / 0.22f, 0.0f, 1.0f))
            : 0.0f;
        float native_black = 0.0f;
        float native_white = 0.0f;
        uint8_t ftype = MEM8(0x00897E38u);
        float fcurt = MEMF(0x00897E2Cu);
        if (std::isfinite(fcurt)) {
            fcurt = clamp_f(fcurt, 0.0f, 1.0f);
            if (fcurt > 0.004f && ((ftype >= 2u && ftype <= 5u) || (ftype >= 10u && ftype <= 13u))) {
                native_black = fcurt;
            } else if (fcurt > 0.004f && (ftype >= 6u && ftype <= 9u)) {
                native_white = fcurt;
            }
        }
        float total_black = std::max(native_black, std::max(in_black, out_black));
        if (total_black > 0.004f) {
            dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h),
                              IM_COL32(0, 0, 0, static_cast<int>(total_black * 255.0f + 0.5f)));
        } else if (native_white > 0.004f) {
            dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h),
                              IM_COL32(255, 255, 255, static_cast<int>(native_white * 255.0f + 0.5f)));
        }
    }
}

// SH4: close the menu with the same fade-out as Back/Esc (used by F1 / Back+Start).
void sh4_hd_options_request_close(void) {
    if (!g_opt.active || g_opt.closing) return;
    if (g_opt.in_keybinds_screen || g_opt.capturing_key) return;
    g_opt.closing = true;
    g_opt.close_ms = SDL_GetTicks();
    g_opt.dragging_slider = false;
}
bool sh4_hd_options_is_open(void) { return g_opt.active; }


// ======================================================================================
// SH4 HD pause menu (Escape / Start in gameplay). Visual port of SH3: Definitive Edition's
// pause menu (modern_render_pause_menu), driving Silent Hill 4's own pause actions.
// The game layer (sh4_game.cpp) wraps SH4's pause tick 0x004F8E90 / draw 0x004F8A30.
// ======================================================================================
namespace {

// Item ids 0..4 are SH4's own pause items (executed natively); Photo Mode is ours. kSh4PauseOrder = shown order.
enum Sh4PauseItem : int { SH4P_RESUME = 0, SH4P_OPTIONS, SH4P_MAP, SH4P_SCRAPBOOK, SH4P_QUIT, SH4P_PHOTO, SH4P_INVENTORY, SH4P_COUNT };
const char *kSh4PauseLabels[SH4P_COUNT] = {"Resume", "Options", "Map", "Scrap Book", "Quit To Title", "Photo Mode", "Inventory"};
const int kSh4PauseOrder[SH4P_COUNT] = {SH4P_RESUME, SH4P_INVENTORY, SH4P_OPTIONS, SH4P_MAP, SH4P_SCRAPBOOK, SH4P_PHOTO, SH4P_QUIT};
bool p4_item_visible(int item) { return item != SH4P_INVENTORY || sh4_inventory_enabled(); }
int p4_pos(int item) {   // shown row (hidden items take no row)
    int pos = 0;
    for (int k = 0; k < SH4P_COUNT; k++) {
        if (kSh4PauseOrder[k] == item) return pos;
        if (p4_item_visible(kSh4PauseOrder[k])) pos++;
    }
    return 0;
}

struct Sh4PauseUi {
    bool initialized = false;
    int last_tick_frame = -1000;
    Uint64 open_ms = 0, last_render_ms = 0, sub_change_ms = 0;
    int selected = 0, active_idx = 0;
    bool in_quit_confirm = false;
    int quit_sel = 1, quit_active = 1;
    bool closing = false;          // resume: blur fades out, then the game resumes
    Uint64 close_ms = 0;
    float close_start_blur = 1.0f, close_start_ui = 1.0f;
    int pending_action = -1;       // map / scrap book / quit: UI fades, then the action runs
    Uint64 action_ms = 0;
    bool map_enabled = true;
    bool was_in_options = false;
    bool photo_after_close = false;   // Photo Mode: close like Resume, then photo mode starts
    bool inv_open = false;            // the inventory is showing (from this menu or the I key)
    bool inv_direct = false;          // opened with I: closing it resumes the game
    bool hide_list = false;           // closing after the inventory: only the blur fades out
    float item_glow[SH4P_COUNT] = {};
    float quit_glow[2] = {};
    NormRect item_rects[SH4P_COUNT] = {};
    NormRect quit_rects[2] = {};
    bool prev_up = true, prev_down = true, prev_left = true, prev_right = true;
    bool prev_confirm = true, prev_cancel = true, prev_lmb = true;
    float last_mx = -1.0f, last_my = -1.0f;
    Uint64 repeat_next_ms = 0;
};
Sh4PauseUi g_p4;

constexpr float kP4RevealBlur = 0.46f, kP4RevealUiStart = 0.30f, kP4RevealUiDur = 0.45f;
constexpr float kP4CloseUiDur = 0.30f, kP4CloseBlurStart = 0.30f, kP4CloseBlurDur = 0.40f, kP4CloseTotal = 0.70f;
constexpr float kP4ActionFade = 0.22f;

float p4_blur(Uint64 now) {
    if (!g_p4.initialized) return 0.0f;
    if (g_p4.closing) {
        float u = clamp_f((static_cast<float>(now - g_p4.close_ms) * 0.001f - kP4CloseBlurStart) / kP4CloseBlurDur, 0.0f, 1.0f);
        return g_p4.close_start_blur * (1.0f - ease_in_out_cubic(u));
    }
    return ease_out_cubic(clamp_f(static_cast<float>(now - g_p4.open_ms) * 0.001f / kP4RevealBlur, 0.0f, 1.0f));
}
float p4_ui(Uint64 now) {
    if (!g_p4.initialized) return 0.0f;
    if (g_p4.closing) {
        float u = clamp_f(static_cast<float>(now - g_p4.close_ms) * 0.001f / kP4CloseUiDur, 0.0f, 1.0f);
        return g_p4.close_start_ui * (1.0f - ease_out_cubic(u));
    }
    float t = (static_cast<float>(now - g_p4.open_ms) * 0.001f - kP4RevealUiStart) / kP4RevealUiDur;
    float f = ease_out_cubic(clamp_f(t, 0.0f, 1.0f));
    if (g_p4.pending_action >= 0)
        f *= 1.0f - ease_out_cubic(clamp_f(static_cast<float>(now - g_p4.action_ms) * 0.001f / kP4ActionFade, 0.0f, 1.0f));
    return f;
}
bool p4_item_enabled(int i) { return (i != SH4P_MAP || g_p4.map_enabled) && p4_item_visible(i); }
void p4_begin_close(Uint64 now) {
    g_p4.close_start_blur = p4_blur(now);
    g_p4.close_start_ui = p4_ui(now);
    g_p4.closing = true;
    g_p4.close_ms = now;
}
bool p4_hit(const NormRect &r, float x, float y) { return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1; }

}  // namespace

bool sh4_hd_pause_enabled(void) { return g_sh3_config.modern_mode; }

bool modern_pause_menu_active(void) {
    if (!g_p4.initialized) return false;
    return g_p4.closing || (rt_frame - g_p4.last_tick_frame) <= 3;
}

float modern_pause_blur_strength(void) {
    if (!modern_pause_menu_active()) return sh4_inventory_ui_blur();   // the inventory in the Room 302 box

    return p4_blur(SDL_GetTicks());
}

// Called every frame from the wrapped SH4 pause tick (game thread). Returns the SH4 pause
// item to execute natively (0 Resume, 1 Options = SH4's own options, 2 Map, 3 Scrap Book),
// 100 = quit to title confirmed, or -1. *out_sfx gets an SH4 sound id to play (0 = none).
int sh4_pause_tick(bool map_enabled, int *out_sfx) {
    *out_sfx = 0;
    Uint64 now = SDL_GetTicks();
    if ((!g_p4.initialized || rt_frame - g_p4.last_tick_frame > 4) && sh4_photo_frames_since_end() < 30) {
        // The key / button that closed photo mode reached SH4 as "pause": resume right away, no menu.
        g_p4.initialized = false;
        return SH4P_RESUME;
    }
    if (!g_p4.initialized || rt_frame - g_p4.last_tick_frame > 4) {
        g_p4 = Sh4PauseUi{};
        g_p4.initialized = true;
        g_p4.open_ms = g_p4.sub_change_ms = now;
        float mx0 = 0.0f, my0 = 0.0f;
        bool l0 = false, r0 = false;
        if (rt_get_ui_mouse_norm(&mx0, &my0, &l0, &r0)) { g_p4.last_mx = mx0; g_p4.last_my = my0; }  // no hover on open
    }
    if (rt_frame - g_p4.last_tick_frame > 4 && sh4_inv_take_direct_request()) {   // I key: straight to the inventory
        g_p4.inv_open = g_p4.inv_direct = true;
        sh4_inventory_ui_open(SH4INV_DIRECT);
    }
    g_p4.last_tick_frame = rt_frame;
    g_p4.map_enabled = map_enabled;
    if (g_p4.inv_open && !g_p4.closing) {
        int use = -1;
        int r = sh4_inventory_ui_tick(out_sfx, &use);
        if (r == SH4INV_RUNNING) return -1;
        g_p4.inv_open = false;
        if (r == SH4INV_USE || g_p4.inv_direct) {   // back to the game (Use / Equip runs once Henry has control)
            if (r == SH4INV_USE) sh4_inv_request_use(use);
            g_p4.hide_list = true;
            p4_begin_close(now);
            return -1;
        }
        g_p4.sub_change_ms = now;
        g_p4.prev_up = g_p4.prev_down = g_p4.prev_confirm = g_p4.prev_cancel = g_p4.prev_lmb = true;
        return -1;
    }

    if (sh4_options_open()) {            // HD options opened from this menu: wait for it
        g_p4.was_in_options = true;
        return -1;
    }
    if (g_p4.was_in_options) {           // back from the HD options menu
        g_p4.was_in_options = false;
        g_p4.sub_change_ms = now;
        g_p4.prev_up = g_p4.prev_down = g_p4.prev_confirm = g_p4.prev_cancel = g_p4.prev_lmb = true;
        if (sh4_options_take_game_options_request()) return SH4P_OPTIONS;   // "Original Game Options"
    }
    if (g_p4.closing) {
        if (now - g_p4.close_ms >= static_cast<Uint64>(kP4CloseTotal * 1000.0f)) {
            g_p4.initialized = false;
            if (g_p4.photo_after_close) sh4_photo_request();
            return SH4P_RESUME;
        }
        return -1;
    }
    if (g_p4.pending_action >= 0) {
        if (now - g_p4.action_ms >= static_cast<Uint64>(kP4ActionFade * 1000.0f)) {
            int a = g_p4.pending_action;
            g_p4.initialized = false;
            return a;
        }
        return -1;
    }

    uint32_t pad = dinput_pad_menu_mask();
    bool up = dinput_key_down(SDL_SCANCODE_UP) || dinput_key_down(SDL_SCANCODE_W) || (pad & 1u);
    bool down = dinput_key_down(SDL_SCANCODE_DOWN) || dinput_key_down(SDL_SCANCODE_S) || (pad & 2u);
    bool left = dinput_key_down(SDL_SCANCODE_LEFT) || dinput_key_down(SDL_SCANCODE_A) || (pad & 4u);
    bool right = dinput_key_down(SDL_SCANCODE_RIGHT) || dinput_key_down(SDL_SCANCODE_D) || (pad & 8u);
    bool confirm = dinput_key_down(SDL_SCANCODE_RETURN) || dinput_key_down(SDL_SCANCODE_KP_ENTER) ||
                   dinput_key_down(SDL_SCANCODE_SPACE) || (pad & 16u);
    bool cancel = dinput_key_down(SDL_SCANCODE_ESCAPE) || dinput_key_down(SDL_SCANCODE_BACKSPACE) || (pad & 32u) ||
                  dinput_pad_bind_down(PAD_START);
    bool up_t = up && !g_p4.prev_up, down_t = down && !g_p4.prev_down;
    if ((up || down) && !(up_t || down_t) && now >= g_p4.repeat_next_ms) {
        up_t = up; down_t = down; g_p4.repeat_next_ms = now + 115u;
    } else if (up_t || down_t) {
        g_p4.repeat_next_ms = now + 320u;
    }
    bool left_t = left && !g_p4.prev_left, right_t = right && !g_p4.prev_right;
    bool confirm_t = confirm && !g_p4.prev_confirm, cancel_t = cancel && !g_p4.prev_cancel;
    g_p4.prev_up = up; g_p4.prev_down = down; g_p4.prev_left = left; g_p4.prev_right = right;
    g_p4.prev_confirm = confirm; g_p4.prev_cancel = cancel;

    // Mouse: hover selects, click confirms.
    float mx = 0.0f, my = 0.0f;
    bool lmb = false, rmb = false;
    bool has_mouse = rt_get_ui_mouse_norm(&mx, &my, &lmb, &rmb);
    bool click = has_mouse && lmb && !g_p4.prev_lmb;
    g_p4.prev_lmb = has_mouse && lmb;
    bool moved = has_mouse && (fabsf(mx - g_p4.last_mx) > 0.002f || fabsf(my - g_p4.last_my) > 0.002f);
    if (has_mouse) { g_p4.last_mx = mx; g_p4.last_my = my; }
    if (has_mouse && (moved || click)) {
        if (g_p4.in_quit_confirm) {
            for (int i = 0; i < 2; i++) if (p4_hit(g_p4.quit_rects[i], mx, my)) { g_p4.quit_sel = i; if (click) confirm_t = true; }
        } else {
            for (int i = 0; i < SH4P_COUNT; i++)
                if (p4_item_enabled(i) && p4_hit(g_p4.item_rects[i], mx, my)) { g_p4.selected = i; if (click) confirm_t = true; }
        }
    }

    if (g_p4.in_quit_confirm) {
        if (left_t || right_t || up_t || down_t) { g_p4.quit_sel ^= 1; *out_sfx = 0x9C40; }
        g_p4.quit_active = g_p4.quit_sel;
        if (cancel_t || (confirm_t && g_p4.quit_sel == 1)) {
            g_p4.in_quit_confirm = false;
            g_p4.sub_change_ms = now;
            *out_sfx = 0x9C40;
        } else if (confirm_t) {
            *out_sfx = 0x9C48;
            g_p4.pending_action = 100;
            g_p4.action_ms = now;
        }
        return -1;
    }

    if (cancel_t) { *out_sfx = 0x9C40; p4_begin_close(now); return -1; }
    if (up_t || down_t) {
        int dir = up_t ? -1 : 1, pos = 0, s = g_p4.selected;
        for (int k = 0; k < SH4P_COUNT; k++) if (kSh4PauseOrder[k] == g_p4.selected) pos = k;
        for (int k = 0; k < SH4P_COUNT; k++) {
            pos = (pos + dir + SH4P_COUNT) % SH4P_COUNT;
            s = kSh4PauseOrder[pos];
            if (p4_item_enabled(s)) break;
        }
        if (s != g_p4.selected) { g_p4.selected = s; *out_sfx = 0x9C40; }
    }
    g_p4.active_idx = g_p4.selected;
    if (confirm_t) {
        switch (g_p4.selected) {
        case SH4P_RESUME: *out_sfx = 0x9C48; p4_begin_close(now); break;
        case SH4P_PHOTO: *out_sfx = 0x9C48; g_p4.photo_after_close = true; p4_begin_close(now); break;
        case SH4P_OPTIONS: *out_sfx = 0x9C48; sh4_options_open_from_pause(); break;
        case SH4P_INVENTORY:
            *out_sfx = 0x9C48;
            g_p4.inv_open = true;
            g_p4.inv_direct = false;
            sh4_inventory_ui_open(SH4INV_FROM_PAUSE);
            break;
        case SH4P_MAP:
        case SH4P_SCRAPBOOK:
            if (!p4_item_enabled(g_p4.selected)) { *out_sfx = 0x9C44; break; }
            *out_sfx = 0x9C48;
            g_p4.pending_action = g_p4.selected;
            g_p4.action_ms = now;
            break;
        case SH4P_QUIT:
            *out_sfx = 0x9C48;
            g_p4.in_quit_confirm = true;
            g_p4.quit_sel = g_p4.quit_active = 1;
            g_p4.sub_change_ms = now;
            break;
        }
    }
    return -1;
}

void modern_render_pause_menu(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (!modern_pause_menu_active() || sh4_options_open()) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (!dl || vp_w < 100.0f || vp_h < 100.0f) return;
    const ImGuiIO &io = ImGui::GetIO();
    const float disp_w = (io.DisplaySize.x > 1.0f) ? io.DisplaySize.x : vp_w;
    const float disp_h = (io.DisplaySize.y > 1.0f) ? io.DisplaySize.y : vp_h;
    ImFont *serif = d3d12_get_serif_font();
    ImFont *sans = d3d12_get_sans_font();
    if (!serif) serif = ImGui::GetFont();
    if (!sans) sans = ImGui::GetFont();

    Uint64 now = SDL_GetTicks();
    float dt = g_p4.last_render_ms ? clamp_f(static_cast<float>(now - g_p4.last_render_ms) * 0.001f, 0.001f, 0.1f) : 0.016f;
    g_p4.last_render_ms = now;
    float blur_t = p4_blur(now), ui_fade = p4_ui(now);
    if (g_p4.inv_open || g_p4.hide_list || sh4_inventory_ui_active()) ui_fade = 0.0f;   // the inventory draws instead
    float out_black = 0.0f;
    if (g_p4.pending_action >= 0)
        out_black = ease_in_out_cubic(clamp_f(static_cast<float>(now - g_p4.action_ms) * 0.001f / kP4ActionFade, 0.0f, 1.0f));
    float pulse = 0.94f + 0.06f * sinf(static_cast<float>(now - g_p4.open_ms) * 0.001f * 1.65f);
    float rate = 1.0f - expf(-8.0f * dt);
    for (int i = 0; i < SH4P_COUNT; i++) {
        float target = (i == g_p4.active_idx && p4_item_enabled(i)) ? 1.0f : 0.0f;
        g_p4.item_glow[i] += (target - g_p4.item_glow[i]) * rate;
    }
    for (int i = 0; i < 2; i++) g_p4.quit_glow[i] += ((i == g_p4.quit_active ? 1.0f : 0.0f) - g_p4.quit_glow[i]) * rate;

    const float scale = clamp_f(vp_h / 1080.0f, 0.55f, 2.2f);
    const float cx = vp_x + vp_w * 0.5f;

    if (blur_t > 0.005f) {
        dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(4, 2, 2, static_cast<int>(70.0f * blur_t)));
        draw_smooth_radial_glow(dl, cx, vp_y + vp_h * 0.48f, vp_w * 0.38f, vp_h * 0.46f, 8, 3, 2, static_cast<int>(108.0f * blur_t));
        ImU32 b0 = IM_COL32(5, 2, 2, 0), b1 = IM_COL32(4, 2, 2, static_cast<int>(125.0f * blur_t));
        dl->AddRectFilledMultiColor(ImVec2(vp_x, vp_y + vp_h * 0.86f), ImVec2(vp_x + vp_w, vp_y + vp_h), b0, b0, b1, b1);
    }

    if (ui_fade > 0.005f) {   // logo
        uint32_t lw = 0, lh = 0;
        uint64_t logo = d3d12_get_pause_logo_tex(&lw, &lh);
        float la = ui_fade * (g_p4.in_quit_confirm ? 0.80f : 1.0f);
        float lcy = vp_y + vp_h * 0.212f;
        if (logo && lw && lh) {
            float aspect = static_cast<float>(lw) / static_cast<float>(lh);
            float h = vp_h * 0.17f, w = h * aspect;
            if (w > vp_w * 0.46f) { w = vp_w * 0.46f; h = w / aspect; }
            ImVec2 p0(cx - w * 0.5f, lcy - h * 0.5f), p1(cx + w * 0.5f, lcy + h * 0.5f);
            ImTextureID tid = static_cast<ImTextureID>(logo);
            dl->AddImage(tid, ImVec2(p0.x + 2.5f * scale, p0.y + 6.5f * scale), ImVec2(p1.x + 2.5f * scale, p1.y + 6.5f * scale),
                         ImVec2(0, 0), ImVec2(1, 1), IM_COL32(0, 0, 0, static_cast<int>(115.0f * la)));
            dl->AddImage(tid, p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(252, 249, 244, static_cast<int>(255.0f * la)));
        } else {
            draw_tracked_text_centered(dl, serif, 44.0f * scale, cx, lcy - 24.0f * scale, 5.0f * scale,
                                       IM_COL32(248, 242, 232, static_cast<int>(255.0f * la)),
                                       IM_COL32(0, 0, 0, static_cast<int>(220.0f * la)), 2.5f * scale,
                                       "SILENT HILL 4: THE ROOM");
        }
    }

    float sub_t = ease_out_cubic(clamp_f(static_cast<float>(now - g_p4.sub_change_ms) * 0.001f / 0.28f, 0.0f, 1.0f));
    float body = ui_fade * sub_t;
    auto text_col = [&](float g, float a) {
        return IM_COL32(static_cast<int>(218.0f + 36.0f * g), static_cast<int>(211.0f + 37.0f * g),
                        static_cast<int>(200.0f + 39.0f * g), static_cast<int>((228.0f + 27.0f * g) * a));
    };

    if (g_p4.in_quit_confirm) {
        static const char *kYesNo[2] = {"Yes", "No"};
        float csz = 46.0f * scale, ctr = 2.4f * scale, ccy = vp_y + vp_h * 0.545f;
        float xs[2] = {cx - 98.0f * scale, cx + 98.0f * scale};
        for (int i = 0; i < 2; i++)
            g_p4.quit_rects[i] = {(xs[i] - 74.0f * scale) / disp_w, (ccy - 34.0f * scale) / disp_h,
                                  (xs[i] + 74.0f * scale) / disp_w, (ccy + 34.0f * scale) / disp_h};
        if (body > 0.005f) {
            draw_tracked_text_centered(dl, serif, 34.0f * scale, cx, vp_y + vp_h * 0.415f, 1.8f * scale,
                                       IM_COL32(230, 222, 210, static_cast<int>(242.0f * body)),
                                       IM_COL32(0, 0, 0, static_cast<int>(215.0f * body)), 1.8f * scale,
                                       "Return to the title screen?");
            for (int i = 0; i < 2; i++) {
                float g = g_p4.quit_glow[i];
                if (g > 0.005f) {
                    float tw = measure_tracked_text(serif, csz, ctr, kYesNo[i]);
                    draw_smooth_radial_glow(dl, xs[i], ccy, std::max(tw * 0.5f + 92.0f * scale, 138.0f * scale), 42.0f * scale,
                                            162, 34, 24, static_cast<int>(188.0f * body * g * pulse));
                }
                draw_tracked_text_centered(dl, serif, csz, xs[i], ccy - csz * 0.52f, ctr, text_col(g, body),
                                           IM_COL32(0, 0, 0, static_cast<int>((205.0f + 35.0f * g) * body)), 2.0f * scale, kYesNo[i]);
            }
        }
    } else {
        const float isz = 47.0f * scale, itr = 2.2f * scale;
        const float first = vp_y + vp_h * 0.395f, step = vp_h * 0.0665f;
        for (int i = 0; i < SH4P_COUNT; i++) {
            if (!p4_item_visible(i)) { g_p4.item_rects[i] = {0.0f, 0.0f, 0.0f, 0.0f}; continue; }
            float ry = first + static_cast<float>(p4_pos(i)) * step;
            float tw = measure_tracked_text(serif, isz, itr, kSh4PauseLabels[i]);
            float hw = std::max(tw * 0.5f + 42.0f * scale, 112.0f * scale);
            g_p4.item_rects[i] = {(cx - hw) / disp_w, (ry - step * 0.46f) / disp_h, (cx + hw) / disp_w, (ry + step * 0.46f) / disp_h};
            if (body <= 0.005f) continue;
            bool en = p4_item_enabled(i);
            float g = en ? g_p4.item_glow[i] : 0.0f;
            if (g > 0.005f)
                draw_smooth_radial_glow(dl, cx, ry, std::max(tw * 0.5f + 128.0f * scale, 198.0f * scale), 45.0f * scale,
                                        162, 34, 24, static_cast<int>(186.0f * body * g * pulse));
            ImU32 col = en ? text_col(g, body) : IM_COL32(126, 119, 112, static_cast<int>(115.0f * body));
            ImU32 shd = IM_COL32(0, 0, 0, static_cast<int>((en ? 208.0f + 34.0f * g : 110.0f) * body));
            if (g > 0.02f)
                draw_tracked_text_centered(dl, serif, isz, cx, ry - isz * 0.52f, itr,
                                           IM_COL32(190, 56, 42, static_cast<int>(52.0f * body * g * pulse)), 0, 0.0f, kSh4PauseLabels[i]);
            draw_tracked_text_centered(dl, serif, isz, cx, ry - isz * 0.52f, itr, col, shd, 2.0f * scale, kSh4PauseLabels[i]);
        }
    }

    if (ui_fade > 0.005f) {   // button prompts
        const char *esc_act = g_p4.in_quit_confirm ? "Back" : "Resume";
        const char *ent_act = g_p4.in_quit_confirm ? "Confirm" : "Select";
        float w1 = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CANCEL, esc_act);
        float w2 = measure_arrow_keycap_prompt(sans, serif, scale, "Navigate");
        float w3 = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CONFIRM, ent_act);
        float gap = 30.0f * scale;
        float x = cx - (w1 + gap + w2 + gap + w3) * 0.5f, by = vp_y + vp_h * 0.935f;
        draw_role_prompt(dl, sans, serif, x, by, scale, ui_fade, PROMPT_ROLE_CANCEL, esc_act, &x);
        draw_arrow_keycap_prompt(dl, sans, serif, x + gap, by, scale, ui_fade, g_p4.in_quit_confirm, "Navigate", &x);
        draw_role_prompt(dl, sans, serif, x + gap, by, scale, ui_fade, PROMPT_ROLE_CONFIRM, ent_act, nullptr);
    }
    if (out_black > 0.004f)
        dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(0, 0, 0, static_cast<int>(out_black * 255.0f)));
}


// ======================================================================================
// Silent Hill 2-style inventory (I in gameplay, Pause > Inventory, the Room 302 box).
// Carried items and the box share one screen: a carousel of the current list, the item's
// description from the game's own text, Henry's condition (ECG) and the equipped weapon.
// Moves use SH4's own deposit / withdraw code (sh4_inventory.cpp); Use / Equip hands the
// item to SH4's item bar after the menu closes.
// ======================================================================================
namespace {

constexpr int kInvMax = 140;
enum InvAct { INVA_USE = 0, INVA_STORE, INVA_TAKE, INVA_CANCEL };
const char *kInvActLabels[4] = {"Use / Equip", "Store", "Take", "Cancel"};

struct Sh4InvUi {
    bool open = false;
    int mode = SH4INV_FROM_PAUSE;
    int last_tick_frame = -1000;
    Uint64 open_ms = 0, last_render_ms = 0, msg_ms = 0, tab_ms = 0, sel_ms = 0, act_ms = 0;
    bool closing = false;
    Uint64 close_ms = 0;
    int close_result = SH4INV_BACK, use_slot = -1;
    int tab = 0;                       // 0 carried, 1 box
    int sel[2] = {0, 0};
    float pos[2] = {0.0f, 0.0f};       // animated carousel position
    float tab_glow[2] = {};
    bool in_action = false;
    int act_sel = 0, act_n = 0, act_ids[3] = {};
    float act_glow[3] = {};
    char msg[128] = {};
    bool msg_bad = false;
    Sh4InvItem items[2][kInvMax];
    int n[2] = {0, 0};
    int equipped = 0;
    float hp = 100.0f;
    NormRect card_rects[9] = {};
    int card_idx[9] = {}, card_n = 0;
    NormRect tab_rects[2] = {};
    NormRect act_rects[3] = {};
    bool prev_left = true, prev_right = true, prev_up = true, prev_down = true, prev_confirm = true, prev_cancel = true;
    bool prev_q = true, prev_e = true, prev_lmb = true, prev_i = true;
    Uint64 repeat_next_ms = 0;
    float last_mx = -1.0f, last_my = -1.0f;
};
Sh4InvUi g_inv;

constexpr float kInvOpenDur = 0.34f, kInvCloseDur = 0.24f;

float inv_fade(Uint64 now) {
    if (!g_inv.open) return 0.0f;
    if (g_inv.closing) return 1.0f - ease_out_cubic(clamp_f(static_cast<float>(now - g_inv.close_ms) * 0.001f / kInvCloseDur, 0.0f, 1.0f));
    return ease_out_cubic(clamp_f(static_cast<float>(now - g_inv.open_ms) * 0.001f / kInvOpenDur, 0.0f, 1.0f));
}

void inv_refresh(void) {
    Sh4InvItem tmp[10];
    int nc = sh4_inv_carried(tmp);
    for (int i = 0; i < nc; i++) g_inv.items[0][i] = tmp[i];
    g_inv.n[0] = nc;
    g_inv.n[1] = sh4_inv_storage(g_inv.items[1], kInvMax);
    for (int t = 0; t < 2; t++) {
        if (g_inv.sel[t] >= g_inv.n[t]) g_inv.sel[t] = std::max(0, g_inv.n[t] - 1);
        if (g_inv.sel[t] < 0) g_inv.sel[t] = 0;
    }
    g_inv.equipped = sh4_inv_equipped_id();
    g_inv.hp = sh4_inv_health();
}

void inv_msg(const char *m, bool bad) {
    snprintf(g_inv.msg, sizeof(g_inv.msg), "%s", m);
    g_inv.msg_ms = SDL_GetTicks();
    g_inv.msg_bad = bad;
}

void inv_build_actions(void) {
    g_inv.act_n = 0;
    if (g_inv.tab == 0) {
        if (g_inv.mode != SH4INV_BOX && g_inv.n[0] > 0) {
            int k = sh4_inv_use_kind(g_inv.items[0][g_inv.sel[0]].index);
            if (k == 1 || k == 3 || k == 4 || k == 5) g_inv.act_ids[g_inv.act_n++] = INVA_USE;
        }
        g_inv.act_ids[g_inv.act_n++] = INVA_STORE;
    } else {
        g_inv.act_ids[g_inv.act_n++] = INVA_TAKE;
    }
    g_inv.act_ids[g_inv.act_n++] = INVA_CANCEL;
    g_inv.act_sel = 0;
}

void inv_begin_close(int result, int use_slot) {
    if (g_inv.closing) return;
    g_inv.closing = true;
    g_inv.close_ms = SDL_GetTicks();
    g_inv.close_result = result;
    g_inv.use_slot = use_slot;
}

bool inv_wraps(int t) { return g_inv.n[t] >= 3; }
// Signed distance a -> b on the carousel (shortest way round when it wraps).
float inv_wrap_off(int t, float a, float b) {
    float d = b - a;
    if (inv_wraps(t)) {
        float n = static_cast<float>(g_inv.n[t]);
        while (d > n * 0.5f) d -= n;
        while (d < -n * 0.5f) d += n;
    }
    return d;
}

void inv_set_tab(int t, int *sfx) {
    if (t == g_inv.tab) return;
    g_inv.tab = t;
    g_inv.tab_ms = SDL_GetTicks();
    g_inv.pos[t] = static_cast<float>(g_inv.sel[t]);
    g_inv.in_action = false;
    *sfx = 0x9C40;
}

void inv_do_action(int a, int *sfx) {
    const int t = g_inv.tab;
    g_inv.in_action = false;
    if (a == INVA_CANCEL || g_inv.n[t] <= 0) { *sfx = 0x9C40; return; }
    const Sh4InvItem it = g_inv.items[t][g_inv.sel[t]];
    if (a == INVA_USE) {
        if (!sh4_inv_can_use_here(it.index)) {   // weapons can't be readied in Room 302 (as in the original)
            *sfx = 0x9C44;
            inv_msg("You can't use that here.", true);
            return;
        }
        *sfx = 0x9C48;
        inv_begin_close(SH4INV_USE, it.index);
        return;
    }
    int r = (a == INVA_STORE) ? sh4_inv_store(it.index) : sh4_inv_take(it.index);
    if (r == 0) {
        *sfx = 0x9C48;
        inv_msg(a == INVA_STORE ? "Put in the box." : "Taken from the box.", false);
    } else {
        *sfx = 0x9C44;
        if (r == 2) inv_msg("You can't put away the weapon you're holding.", true);
        else if (a == INVA_STORE) inv_msg("The box is full.", true);
        else inv_msg("You can't carry any more.", true);
    }
    inv_refresh();
}

}  // namespace

void sh4_inventory_ui_open(int mode) {
    Uint64 now = SDL_GetTicks();
    g_inv = Sh4InvUi{};
    g_inv.open = true;
    g_inv.mode = mode;
    g_inv.open_ms = g_inv.tab_ms = g_inv.sel_ms = now;
    g_inv.last_tick_frame = rt_frame;
    inv_refresh();
    g_inv.tab = (mode == SH4INV_BOX && g_inv.n[1] > 0) ? 1 : 0;
    float mx = 0.0f, my = 0.0f;
    bool l = false, r = false;
    if (rt_get_ui_mouse_norm(&mx, &my, &l, &r)) { g_inv.last_mx = mx; g_inv.last_my = my; }
    rt_log("SH4INV open mode=%d carried=%d box=%d", mode, g_inv.n[0], g_inv.n[1]);
}

bool sh4_inventory_ui_active(void) {
    return g_inv.open && (g_inv.closing || rt_frame - g_inv.last_tick_frame <= 3);
}

float sh4_inventory_ui_blur(void) {
    if (!sh4_inventory_ui_active() || g_inv.mode != SH4INV_BOX) return 0.0f;
    return inv_fade(SDL_GetTicks());
}

int sh4_inventory_ui_tick(int *out_sfx, int *out_use_slot) {
    *out_sfx = 0;
    *out_use_slot = -1;
    if (!g_inv.open) return SH4INV_BACK;
    Uint64 now = SDL_GetTicks();
    g_inv.last_tick_frame = rt_frame;
    inv_refresh();
    if (g_inv.closing) {
        if (now - g_inv.close_ms >= static_cast<Uint64>(kInvCloseDur * 1000.0f)) {
            g_inv.open = false;
            *out_use_slot = g_inv.use_slot;
            rt_log("SH4INV close result=%d use=%d", g_inv.close_result, g_inv.use_slot);
            return g_inv.close_result;
        }
        return SH4INV_RUNNING;
    }

    uint32_t pad = dinput_pad_menu_mask();
    bool up = dinput_key_down(SDL_SCANCODE_UP) || dinput_key_down(SDL_SCANCODE_W) || (pad & 1u);
    bool down = dinput_key_down(SDL_SCANCODE_DOWN) || dinput_key_down(SDL_SCANCODE_S) || (pad & 2u);
    bool left = dinput_key_down(SDL_SCANCODE_LEFT) || dinput_key_down(SDL_SCANCODE_A) || (pad & 4u);
    bool right = dinput_key_down(SDL_SCANCODE_RIGHT) || dinput_key_down(SDL_SCANCODE_D) || (pad & 8u);
    bool confirm = dinput_key_down(SDL_SCANCODE_RETURN) || dinput_key_down(SDL_SCANCODE_KP_ENTER) ||
                   dinput_key_down(SDL_SCANCODE_SPACE) || (pad & 16u);
    bool cancel = dinput_key_down(SDL_SCANCODE_ESCAPE) || dinput_key_down(SDL_SCANCODE_BACKSPACE) || (pad & 32u);
    bool q = dinput_key_down(SDL_SCANCODE_Q) || dinput_key_down(SDL_SCANCODE_PAGEUP) || (pad & 64u);
    bool e = dinput_key_down(SDL_SCANCODE_E) || dinput_key_down(SDL_SCANCODE_PAGEDOWN) || dinput_key_down(SDL_SCANCODE_TAB) || (pad & 128u);
    bool ikey = dinput_key_down(SDL_SCANCODE_I);
    bool left_t = left && !g_inv.prev_left, right_t = right && !g_inv.prev_right;
    bool up_t = up && !g_inv.prev_up, down_t = down && !g_inv.prev_down;
    if ((left || right || up || down) && !(left_t || right_t || up_t || down_t) && now >= g_inv.repeat_next_ms) {
        left_t = left; right_t = right; up_t = up; down_t = down;
        g_inv.repeat_next_ms = now + 120u;
    } else if (left_t || right_t || up_t || down_t) {
        g_inv.repeat_next_ms = now + 330u;
    }
    bool confirm_t = confirm && !g_inv.prev_confirm, cancel_t = cancel && !g_inv.prev_cancel;
    bool q_t = q && !g_inv.prev_q, e_t = e && !g_inv.prev_e, i_t = ikey && !g_inv.prev_i;
    g_inv.prev_left = left; g_inv.prev_right = right; g_inv.prev_up = up; g_inv.prev_down = down;
    g_inv.prev_confirm = confirm; g_inv.prev_cancel = cancel; g_inv.prev_q = q; g_inv.prev_e = e; g_inv.prev_i = ikey;

    float mx = 0.0f, my = 0.0f;
    bool lmb = false, rmb = false;
    bool has_mouse = rt_get_ui_mouse_norm(&mx, &my, &lmb, &rmb);
    bool click = has_mouse && lmb && !g_inv.prev_lmb;
    g_inv.prev_lmb = has_mouse && lmb;
    bool moved = has_mouse && (fabsf(mx - g_inv.last_mx) > 0.002f || fabsf(my - g_inv.last_my) > 0.002f);
    if (has_mouse) { g_inv.last_mx = mx; g_inv.last_my = my; }

    int &sel = g_inv.sel[g_inv.tab];
    const int n = g_inv.n[g_inv.tab];

    if (g_inv.in_action) {
        if (has_mouse && (moved || click)) {
            bool hit = false;
            for (int i = 0; i < g_inv.act_n; i++)
                if (p4_hit(g_inv.act_rects[i], mx, my)) { hit = true; if (g_inv.act_sel != i) { g_inv.act_sel = i; *out_sfx = 0x9C40; } }
            if (click && hit) confirm_t = true;
            else if (click) cancel_t = true;
        }
        if (up_t && g_inv.act_sel > 0) { g_inv.act_sel--; *out_sfx = 0x9C40; }
        if (down_t && g_inv.act_sel < g_inv.act_n - 1) { g_inv.act_sel++; *out_sfx = 0x9C40; }
        if (cancel_t || i_t) { g_inv.in_action = false; *out_sfx = 0x9C40; }
        else if (confirm_t) inv_do_action(g_inv.act_ids[g_inv.act_sel], out_sfx);
        return SH4INV_RUNNING;
    }

    if (has_mouse && click) {
        for (int t = 0; t < 2; t++) if (p4_hit(g_inv.tab_rects[t], mx, my)) inv_set_tab(t, out_sfx);
        for (int i = 0; i < g_inv.card_n; i++) {
            if (!p4_hit(g_inv.card_rects[i], mx, my)) continue;
            if (g_inv.card_idx[i] == sel) confirm_t = true;
            else { sel = g_inv.card_idx[i]; g_inv.sel_ms = now; *out_sfx = 0x9C40; }
            break;
        }
    }
    if (cancel_t || i_t) { *out_sfx = 0x9C40; inv_begin_close(SH4INV_BACK, -1); return SH4INV_RUNNING; }
    if (q_t) inv_set_tab(0, out_sfx);
    if (e_t) inv_set_tab(g_inv.tab == 0 ? 1 : 0, out_sfx);
    if (up_t) inv_set_tab(0, out_sfx);
    if (down_t) inv_set_tab(1, out_sfx);
    if (n > 0 && (left_t || right_t)) {
        int s = sel + (right_t ? 1 : -1);
        s = inv_wraps(g_inv.tab) ? (s + n) % n : std::clamp(s, 0, n - 1);
        if (s != sel) { sel = s; g_inv.sel_ms = now; *out_sfx = 0x9C40; }
    }
    if (confirm_t) {
        if (g_inv.n[g_inv.tab] > 0) {
            inv_build_actions();
            g_inv.in_action = true;
            g_inv.act_ms = now;
            for (float &gl : g_inv.act_glow) gl = 0.0f;
            *out_sfx = 0x9C48;
        } else {
            *out_sfx = 0x9C44;
        }
    }
    return SH4INV_RUNNING;
}

namespace {

// Height of a word-wrapped block (same wrapping as inv_draw_wrapped).
float font_text_block_h(ImFont *font, float size, float w, const char *text, int max_lines) {
    if (!font || !text || !*text) return 0.0f;
    const char *p = text, *end = text + strlen(text);
    int lines = 0;
    while (p < end && lines < max_lines) {
        const char *brk = font->CalcWordWrapPosition(size, p, end, w);
        if (brk == p) brk = utf8_next(p);
        lines++;
        p = brk;
        while (p < end && (*p == ' ' || *p == '\n')) p++;
    }
    return static_cast<float>(lines) * size * 1.28f - size * 0.28f;
}

// Left-aligned word wrap inside [x, x + w]; returns the height used.
float inv_draw_wrapped(ImDrawList *dl, ImFont *font, float size, float x, float y, float w, ImU32 col, ImU32 shd,
                       float shd_off, const char *text, bool centered, int max_lines) {
    if (!font || !text || !*text) return 0.0f;
    const char *p = text, *end = text + strlen(text);
    float line_h = size * 1.28f, yy = y;
    int lines = 0;
    while (p < end && lines < max_lines) {
        const char *brk = font->CalcWordWrapPosition(size, p, end, w);
        if (brk == p) brk = utf8_next(p);
        float lw = font->CalcTextSizeA(size, FLT_MAX, 0.0f, p, brk).x;
        float lx = centered ? floorf(x + (w - lw) * 0.5f) : x;
        if ((shd >> 24) != 0u) dl->AddText(font, size, ImVec2(lx + shd_off, yy + shd_off), shd, p, brk);
        dl->AddText(font, size, ImVec2(lx, yy), col, p, brk);
        yy += line_h;
        lines++;
        p = brk;
        while (p < end && (*p == ' ' || *p == '\n')) p++;
    }
    return yy - y;
}

// Henry's condition as Silent Hill 2's ECG: a scrolling heart trace, faster and redder when hurt.
void inv_draw_ecg(ImDrawList *dl, float x, float y, float w, float h, float hp, Uint64 now, float a, ImU32 col) {
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32(6, 8, 6, static_cast<int>(150.0f * a)), 3.0f);
    for (int g = 1; g < 4; g++) {
        float gx = x + w * static_cast<float>(g) / 4.0f;
        dl->AddLine(ImVec2(gx, y + 2.0f), ImVec2(gx, y + h - 2.0f), IM_COL32(60, 70, 60, static_cast<int>(50.0f * a)), 1.0f);
    }
    dl->AddLine(ImVec2(x + 2.0f, y + h * 0.5f), ImVec2(x + w - 2.0f, y + h * 0.5f), IM_COL32(60, 70, 60, static_cast<int>(60.0f * a)), 1.0f);
    const float bpm = hp >= 67.0f ? 66.0f : (hp >= 34.0f ? 92.0f : 124.0f);
    const float period = 60.0f / bpm;
    const float t_now = static_cast<float>(now % 600000u) * 0.001f;
    const int N = 96;
    ImVec2 pts[N];
    for (int i = 0; i < N; i++) {
        float u = static_cast<float>(i) / static_cast<float>(N - 1);
        float t = t_now - (1.0f - u) * 2.2f;
        float ph = fmodf(t, period) / period;
        if (ph < 0.0f) ph += 1.0f;
        float v = 0.0f;
        if (ph > 0.10f && ph < 0.16f) v = 0.12f * sinf((ph - 0.10f) / 0.06f * 3.14159f);         // P
        else if (ph > 0.20f && ph < 0.22f) v = -0.18f * (ph - 0.20f) / 0.02f;                       // Q
        else if (ph >= 0.22f && ph < 0.25f) v = -0.18f + 1.18f * (ph - 0.22f) / 0.03f;              // R up
        else if (ph >= 0.25f && ph < 0.28f) v = 1.0f - 1.35f * (ph - 0.25f) / 0.03f;                // R down
        else if (ph >= 0.28f && ph < 0.31f) v = -0.35f + 0.35f * (ph - 0.28f) / 0.03f;              // S
        else if (ph > 0.40f && ph < 0.52f) v = 0.22f * sinf((ph - 0.40f) / 0.12f * 3.14159f);       // T
        pts[i] = ImVec2(x + 4.0f + u * (w - 8.0f), y + h * 0.56f - v * h * 0.40f);
    }
    ImU32 glow = (col & 0x00FFFFFFu) | (static_cast<uint32_t>(60.0f * a) << 24);
    dl->AddPolyline(pts, N, glow, 0, 4.0f);
    dl->AddPolyline(pts, N, (col & 0x00FFFFFFu) | (static_cast<uint32_t>(235.0f * a) << 24), 0, 1.8f);
}

}  // namespace

void modern_render_inventory_screen(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (!sh4_inventory_ui_active() || sh4_options_open()) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (!dl || vp_w < 100.0f || vp_h < 100.0f) return;
    const ImGuiIO &io = ImGui::GetIO();
    const float disp_w = (io.DisplaySize.x > 1.0f) ? io.DisplaySize.x : vp_w;
    const float disp_h = (io.DisplaySize.y > 1.0f) ? io.DisplaySize.y : vp_h;
    ImFont *serif = d3d12_get_serif_font();
    ImFont *sans = d3d12_get_sans_font();
    if (!serif) serif = ImGui::GetFont();
    if (!sans) sans = ImGui::GetFont();

    Uint64 now = SDL_GetTicks();
    float dt = g_inv.last_render_ms ? clamp_f(static_cast<float>(now - g_inv.last_render_ms) * 0.001f, 0.001f, 0.1f) : 0.016f;
    g_inv.last_render_ms = now;
    const float fade = inv_fade(now);
    if (fade <= 0.004f) return;
    const float rate = 1.0f - expf(-10.0f * dt);
    const float scale = clamp_f(vp_h / 1080.0f, 0.55f, 2.2f);
    const float cx = vp_x + vp_w * 0.5f;
    const float pulse = 0.94f + 0.06f * sinf(static_cast<float>(now - g_inv.open_ms) * 0.001f * 1.65f);
    const int tab = g_inv.tab;
    const int n = g_inv.n[tab];
    for (int t = 0; t < 2; t++) {
        g_inv.pos[t] += inv_wrap_off(t, g_inv.pos[t], static_cast<float>(g_inv.sel[t])) * rate;
        if (inv_wraps(t)) {   // keep the position inside [0, n)
            float nn = static_cast<float>(g_inv.n[t]);
            if (g_inv.pos[t] < 0.0f) g_inv.pos[t] += nn;
            if (g_inv.pos[t] >= nn) g_inv.pos[t] -= nn;
        }
        g_inv.tab_glow[t] += ((t == tab ? 1.0f : 0.0f) - g_inv.tab_glow[t]) * rate;
    }
    for (int i = 0; i < 3; i++) g_inv.act_glow[i] += ((g_inv.in_action && i == g_inv.act_sel ? 1.0f : 0.0f) - g_inv.act_glow[i]) * rate;
    auto A = [&](float v) { return static_cast<int>(clamp_f(v, 0.0f, 1.0f) * 255.0f); };

    // Backdrop: darker than the pause menu so the cards read clearly; a dim red glow behind the carousel.
    dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h),
                      IM_COL32(3, 2, 2, A((g_inv.mode == SH4INV_BOX ? 0.95f : 0.62f) * fade)));   // box: hide SH4's own box screen
    draw_smooth_radial_glow(dl, cx, vp_y + vp_h * 0.44f, vp_w * 0.42f, vp_h * 0.30f, 70, 14, 10, A(0.42f * fade));
    ImU32 bar0 = IM_COL32(0, 0, 0, 0), bar1 = IM_COL32(0, 0, 0, A(0.55f * fade));
    dl->AddRectFilledMultiColor(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h * 0.16f), bar1, bar1, bar0, bar0);
    dl->AddRectFilledMultiColor(ImVec2(vp_x, vp_y + vp_h * 0.84f), ImVec2(vp_x + vp_w, vp_y + vp_h), bar0, bar0, bar1, bar1);

    const ImU32 txt = IM_COL32(232, 224, 212, A(fade));
    const ImU32 dim = IM_COL32(150, 140, 128, A(0.85f * fade));
    const ImU32 shd = IM_COL32(0, 0, 0, A(0.85f * fade));

    // Title
    draw_tracked_text_centered(dl, serif, 40.0f * scale, cx, vp_y + vp_h * 0.055f, 6.0f * scale, txt, shd, 2.0f * scale, "INVENTORY");

    // Tabs: Carried n/10 | Box n
    {
        char lbl[2][64];
        snprintf(lbl[0], sizeof(lbl[0]), "%s  %d/10", ui_text("Carried"), g_inv.n[0]);
        snprintf(lbl[1], sizeof(lbl[1]), "%s  %d", ui_text("Item Box"), g_inv.n[1]);
        const float tsz = 27.0f * scale, ty = vp_y + vp_h * 0.135f;
        const float tx[2] = {cx - vp_w * 0.11f, cx + vp_w * 0.11f};
        for (int t = 0; t < 2; t++) {
            float tw = measure_tracked_text(serif, tsz, 2.0f * scale, lbl[t]);
            g_inv.tab_rects[t] = {(tx[t] - tw * 0.5f - 20.0f * scale) / disp_w, (ty - 8.0f * scale) / disp_h,
                                  (tx[t] + tw * 0.5f + 20.0f * scale) / disp_w, (ty + tsz + 14.0f * scale) / disp_h};
            float g = g_inv.tab_glow[t];
            if (g > 0.01f) {
                draw_smooth_radial_glow(dl, tx[t], ty + tsz * 0.55f, tw * 0.5f + 70.0f * scale, 30.0f * scale, 162, 34, 24, A(0.55f * g * fade * pulse));
                dl->AddLine(ImVec2(tx[t] - tw * 0.5f * g, ty + tsz + 8.0f * scale), ImVec2(tx[t] + tw * 0.5f * g, ty + tsz + 8.0f * scale),
                            IM_COL32(190, 60, 44, A(0.9f * g * fade)), 2.0f * scale);
            }
            ImU32 c = IM_COL32(static_cast<int>(150.0f + 98.0f * g), static_cast<int>(140.0f + 100.0f * g), static_cast<int>(128.0f + 104.0f * g), A(fade));
            draw_tracked_text_centered(dl, serif, tsz, tx[t], ty, 2.0f * scale, c, shd, 1.6f * scale, lbl[t]);
        }
    }

    // Status panel (left): condition ECG + equipped weapon.
    {
        const float px = vp_x + vp_w * 0.045f, py = vp_y + vp_h * 0.21f;
        const float hp = g_inv.hp;
        const char *cond = hp >= 67.0f ? "Fine" : (hp >= 34.0f ? "Caution" : "Danger");
        ImU32 ccol = hp >= 67.0f ? IM_COL32(96, 206, 110, 255) : (hp >= 34.0f ? IM_COL32(232, 168, 48, 255) : IM_COL32(222, 56, 44, 255));
        dl->AddText(sans, 17.0f * scale, ImVec2(px, py), dim, ui_text("CONDITION"));
        inv_draw_ecg(dl, px, py + 26.0f * scale, 250.0f * scale, 74.0f * scale, hp, now, fade, ccol);
        dl->AddText(serif, 30.0f * scale, ImVec2(px + 1.5f * scale, py + 108.0f * scale), shd, ui_text(cond));
        dl->AddText(serif, 30.0f * scale, ImVec2(px, py + 106.0f * scale), (ccol & 0x00FFFFFFu) | (static_cast<uint32_t>(A(fade)) << 24), ui_text(cond));
        dl->AddText(sans, 17.0f * scale, ImVec2(px, py + 162.0f * scale), dim, ui_text("EQUIPPED"));
        const char *wn = g_inv.equipped ? sh4_inv_item_name(g_inv.equipped) : ui_text("Nothing");
        if (!(g_inv.equipped && sh4_artext_draw_item(dl, g_inv.equipped, 0, px, py + 182.0f * scale, 25.0f * scale, 270.0f * scale, 0, txt, shd,
                                                     1.5f * scale, 2) > 0.0f))
            inv_draw_wrapped(dl, serif, 25.0f * scale, px, py + 186.0f * scale, 270.0f * scale, txt, shd, 1.5f * scale, wn, false, 2);
    }
    if (g_inv.mode == SH4INV_BOX) {
        const char *where = ui_text("Room 302");
        float w = sans->CalcTextSizeA(17.0f * scale, FLT_MAX, 0.0f, where).x;
        dl->AddText(sans, 17.0f * scale, ImVec2(vp_x + vp_w * 0.955f - w, vp_y + vp_h * 0.21f), dim, where);
    }

    // Carousel
    const float tab_t = ease_out_cubic(clamp_f(static_cast<float>(now - g_inv.tab_ms) * 0.001f / 0.28f, 0.0f, 1.0f));
    const float body = fade * tab_t;
    const float cy = vp_y + vp_h * 0.44f;
    const float card_w = 230.0f * scale, card_h = 230.0f * scale, spacing = 262.0f * scale;
    g_inv.card_n = 0;
    if (n <= 0) {
        draw_tracked_text_centered(dl, serif, 30.0f * scale, cx, cy - 18.0f * scale, 2.0f * scale, dim, shd, 1.5f * scale,
                                   tab == 0 ? "You aren't carrying anything." : "The box is empty.");
    } else {
        const float pos = g_inv.pos[tab];
        const bool wraps = inv_wraps(tab);
        int order[9], on = 0;
        bool used[kInvMax] = {};
        for (int d = 4; d >= 0; d--) {   // far cards first, the selected one last (on top)
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                if (d == 0 && sgn > 0) continue;
                int i = static_cast<int>(floorf(pos + 0.5f)) + d * sgn;
                if (wraps) i = ((i % n) + n) % n;
                if (i >= 0 && i < n && on < 9 && !used[i]) { used[i] = true; order[on++] = i; }
            }
        }
        for (int k = 0; k < on; k++) {
            const int i = order[k];
            const float off = inv_wrap_off(tab, pos, static_cast<float>(i));
            const float ad = fabsf(off);
            if (ad > 3.6f) continue;
            const float s = 1.0f - 0.16f * std::min(ad, 3.0f);
            const float a = body * clamp_f(1.0f - 0.27f * ad, 0.0f, 1.0f) * ((g_inv.in_action && i != g_inv.sel[tab]) ? 0.35f : 1.0f);
            const float x = cx + off * spacing * (1.0f - 0.06f * std::min(ad, 3.0f));
            const float y = cy + ad * ad * 6.0f * scale;
            const float w = card_w * s, h = card_h * s;
            const bool is_sel = (i == g_inv.sel[tab]);
            const float g = is_sel ? clamp_f(1.0f - ad * 2.0f, 0.0f, 1.0f) : 0.0f;
            const Sh4InvItem &it = g_inv.items[tab][i];
            ImVec2 p0(x - w * 0.5f, y - h * 0.5f), p1(x + w * 0.5f, y + h * 0.5f);
            if (g > 0.01f) draw_smooth_radial_glow(dl, x, y, w * 0.85f, h * 0.85f, 162, 34, 24, A(0.55f * g * a * pulse));
            dl->AddRectFilledMultiColor(p0, p1, IM_COL32(28, 22, 20, A(0.92f * a)), IM_COL32(28, 22, 20, A(0.92f * a)),
                                        IM_COL32(12, 9, 9, A(0.95f * a)), IM_COL32(12, 9, 9, A(0.95f * a)));
            dl->AddRect(p0, p1, g > 0.01f ? IM_COL32(196, 72, 52, A((0.45f + 0.5f * g) * a)) : IM_COL32(120, 104, 92, A(0.38f * a)),
                        0.0f, 0, std::max(1.0f, (1.0f + g) * scale));
            dl->AddRect(ImVec2(p0.x + 5.0f * s * scale, p0.y + 5.0f * s * scale), ImVec2(p1.x - 5.0f * s * scale, p1.y - 5.0f * s * scale),
                        IM_COL32(90, 78, 70, A(0.22f * a)), 0.0f, 0, 1.0f);
            // the item's own picture (data\\item_l.bin); the name is shown only if the game has no picture for it
            uint64_t ptex = 0;
            float puv[4] = {};
            if (sh4_inv_item_picture(it.id, &ptex, puv)) {
                const float ps = std::min(w, h) * (0.86f + 0.10f * g);
                const float py = y + 2.0f * s * scale;
                ImVec2 q0(x - ps * 0.5f, py - ps * 0.5f), q1(x + ps * 0.5f, py + ps * 0.5f);
                dl->AddImage(static_cast<ImTextureID>(ptex), ImVec2(q0.x + 3.0f * scale, q0.y + 4.0f * scale), ImVec2(q1.x + 3.0f * scale, q1.y + 4.0f * scale),
                             ImVec2(puv[0], puv[1]), ImVec2(puv[2], puv[3]), IM_COL32(0, 0, 0, A(0.55f * a)));   // soft shadow
                const int lum = static_cast<int>(190.0f + 65.0f * g);
                dl->AddImage(static_cast<ImTextureID>(ptex), q0, q1, ImVec2(puv[0], puv[1]), ImVec2(puv[2], puv[3]), IM_COL32(lum, lum, lum, A(a)));
            } else {
                const float nsz = 26.0f * s * scale;
                ImU32 ncol = IM_COL32(static_cast<int>(214.0f + 40.0f * g), static_cast<int>(206.0f + 42.0f * g), static_cast<int>(194.0f + 45.0f * g), A(a));
                const int arl = std::min(3, sh4_artext_item_lines(it.id, 0));
                if (arl > 0) {
                    sh4_artext_draw_item(dl, it.id, 0, x, y - nsz * 1.32f * arl * 0.5f, nsz, w - 28.0f * s * scale, 1, ncol,
                                         IM_COL32(0, 0, 0, A(0.9f * a)), 1.4f * scale, 3);
                } else {
                    float th = font_text_block_h(serif, nsz, w - 28.0f * s * scale, sh4_inv_item_name(it.id), 3);
                    inv_draw_wrapped(dl, serif, nsz, p0.x + 14.0f * s * scale, y - th * 0.5f - 4.0f * s * scale, w - 28.0f * s * scale, ncol,
                                     IM_COL32(0, 0, 0, A(0.9f * a)), 1.4f * scale, sh4_inv_item_name(it.id), true, 3);
                }
            }

            // count / durability
            if (it.count > 1 || (it.id >= 1 && it.id <= 3) || it.id == 0x10 || it.id == 0x11) {
                char cnt[24];
                snprintf(cnt, sizeof(cnt), "%d", it.count);
                float csz = 22.0f * s * scale;
                float cw = sans->CalcTextSizeA(csz, FLT_MAX, 0.0f, cnt).x;
                dl->AddText(sans, csz, ImVec2(p1.x - cw - 12.0f * s * scale, p1.y - csz - 9.0f * s * scale), IM_COL32(236, 228, 214, A(a)), cnt);
            }
            if (sh4_inv_item_breakable(it.id) && it.dur > 0.0f && it.dur < 0.999f) {
                float bx0 = p0.x + 16.0f * s * scale, bx1 = p1.x - 16.0f * s * scale, by = p1.y - 14.0f * s * scale;
                dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + 4.0f * s * scale), IM_COL32(60, 50, 46, A(0.8f * a)));
                ImU32 dc = it.dur > 0.5f ? IM_COL32(200, 190, 170, A(a)) : (it.dur > 0.25f ? IM_COL32(220, 160, 60, A(a)) : IM_COL32(210, 60, 44, A(a)));
                dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx0 + (bx1 - bx0) * it.dur, by + 4.0f * s * scale), dc);
            }
            if (tab == 0 && it.id == g_inv.equipped && g_inv.equipped != 0) {
                const char *eq = ui_text("Equipped");
                float esz = 13.0f * s * scale;
                dl->AddText(sans, esz, ImVec2(p0.x + 12.0f * s * scale, p1.y - esz - 10.0f * s * scale), IM_COL32(120, 200, 130, A(0.95f * a)), eq);
            }
            if (g_inv.card_n < 9) {
                g_inv.card_rects[g_inv.card_n] = {p0.x / disp_w, p0.y / disp_h, p1.x / disp_w, p1.y / disp_h};
                g_inv.card_idx[g_inv.card_n++] = i;
            }
        }
        // position dots
        if (n > 1 && n <= 40) {
            float dw = std::min(10.0f * scale, vp_w * 0.5f / static_cast<float>(n));
            float dx0 = cx - dw * static_cast<float>(n - 1) * 0.5f, dy = cy + card_h * 0.5f + 26.0f * scale;
            for (int i = 0; i < n; i++)
                dl->AddCircleFilled(ImVec2(dx0 + dw * static_cast<float>(i), dy), i == g_inv.sel[tab] ? 3.0f * scale : 1.8f * scale,
                                    i == g_inv.sel[tab] ? IM_COL32(210, 80, 60, A(body)) : IM_COL32(140, 128, 118, A(0.6f * body)));
        }

        // Selected item: name + description (the game's own text)
        const Sh4InvItem &it = g_inv.items[tab][g_inv.sel[tab]];
        const float sel_t = ease_out_cubic(clamp_f(static_cast<float>(now - g_inv.sel_ms) * 0.001f / 0.22f, 0.0f, 1.0f));
        const float da = body * sel_t;
        const float ny = vp_y + vp_h * 0.615f;
        if (sh4_artext_draw_item(dl, it.id, 0, cx, ny - 6.0f * scale, 36.0f * scale, vp_w * 0.6f, 1, IM_COL32(244, 238, 228, A(da)),
                                 IM_COL32(0, 0, 0, A(0.9f * da)), 2.0f * scale, 1) <= 0.0f)
            draw_tracked_text_centered(dl, serif, 36.0f * scale, cx, ny, 1.6f * scale, IM_COL32(244, 238, 228, A(da)),
                                       IM_COL32(0, 0, 0, A(0.9f * da)), 2.0f * scale, sh4_inv_item_name(it.id));
        const float dwid = std::min(vp_w * 0.50f, 900.0f * scale);
        dl->AddLine(ImVec2(cx - dwid * 0.35f, ny + 50.0f * scale), ImVec2(cx + dwid * 0.35f, ny + 50.0f * scale),
                    IM_COL32(160, 60, 46, A(0.55f * da)), 1.0f * scale);
        if (sh4_artext_draw_item(dl, it.id, 1, cx, ny + 60.0f * scale, 27.0f * scale, dwid, 1, IM_COL32(214, 206, 194, A(da)),
                                 IM_COL32(0, 0, 0, A(0.85f * da)), 1.2f * scale, 5) <= 0.0f)
            inv_draw_wrapped(dl, sans, 23.0f * scale, cx - dwid * 0.5f, ny + 64.0f * scale, dwid, IM_COL32(214, 206, 194, A(da)),
                             IM_COL32(0, 0, 0, A(0.85f * da)), 1.2f * scale, sh4_inv_item_desc(it.id), true, 5);

        // Action list (Use / Equip, Store / Take, Cancel) beside the selected card.
        if (g_inv.in_action) {
            const float at = ease_out_cubic(clamp_f(static_cast<float>(now - g_inv.act_ms) * 0.001f / 0.18f, 0.0f, 1.0f));
            const float aa = fade * at;
            const float ax = cx + card_w * 0.5f + 34.0f * scale, ay0 = cy - card_h * 0.42f, astep = 46.0f * scale;
            const float aw = 230.0f * scale;
            dl->AddRectFilled(ImVec2(ax - 14.0f * scale, ay0 - 12.0f * scale),
                              ImVec2(ax + aw, ay0 + astep * static_cast<float>(g_inv.act_n) + 4.0f * scale), IM_COL32(10, 7, 7, A(0.98f * aa)));
            dl->AddRect(ImVec2(ax - 14.0f * scale, ay0 - 12.0f * scale),
                        ImVec2(ax + aw, ay0 + astep * static_cast<float>(g_inv.act_n) + 4.0f * scale), IM_COL32(150, 70, 56, A(0.6f * aa)), 0.0f, 0, 1.0f);
            for (int k = 0; k < g_inv.act_n; k++) {
                const float ry = ay0 + astep * static_cast<float>(k);
                g_inv.act_rects[k] = {(ax - 14.0f * scale) / disp_w, ry / disp_h, (ax + aw) / disp_w, (ry + astep) / disp_h};
                float g = g_inv.act_glow[k];
                if (g > 0.01f)
                    dl->AddRectFilledMultiColor(ImVec2(ax - 14.0f * scale, ry), ImVec2(ax + aw, ry + astep - 4.0f * scale),
                                                IM_COL32(150, 36, 26, A(0.55f * g * aa)), IM_COL32(150, 36, 26, 0),
                                                IM_COL32(150, 36, 26, 0), IM_COL32(150, 36, 26, A(0.55f * g * aa)));
                ImU32 c = IM_COL32(static_cast<int>(205.0f + 50.0f * g), static_cast<int>(198.0f + 50.0f * g), static_cast<int>(188.0f + 52.0f * g), A(aa));
                const char *lab = ui_text(kInvActLabels[g_inv.act_ids[k]]);
                dl->AddText(serif, 27.0f * scale, ImVec2(ax + 1.4f * scale, ry + 7.4f * scale), IM_COL32(0, 0, 0, A(0.9f * aa)), lab);
                dl->AddText(serif, 27.0f * scale, ImVec2(ax, ry + 6.0f * scale), c, lab);
            }
        }
    }

    // Message (stored / taken / full)
    if (g_inv.msg[0]) {
        float mt = static_cast<float>(now - g_inv.msg_ms) * 0.001f;
        float ma = fade * clamp_f(mt / 0.12f, 0.0f, 1.0f) * clamp_f((2.2f - mt) / 0.4f, 0.0f, 1.0f);
        if (ma > 0.01f)
            draw_tracked_text_centered(dl, serif, 27.0f * scale, cx, vp_y + vp_h * 0.835f, 1.4f * scale,
                                       g_inv.msg_bad ? IM_COL32(236, 120, 100, A(ma)) : IM_COL32(236, 228, 214, A(ma)),
                                       IM_COL32(0, 0, 0, A(0.9f * ma)), 1.6f * scale, g_inv.msg);
    }

    // Button prompts
    {
        const char *back = g_inv.in_action ? "Back" : "Close";
        const char *ok = g_inv.in_action ? "Confirm" : "Select";
        float w1 = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CANCEL, back);
        float w2 = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_TABS, "Carried / Box");
        float w3 = measure_arrow_keycap_prompt(sans, serif, scale, "Browse");
        float w4 = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CONFIRM, ok);
        float gap = 30.0f * scale;
        float x = cx - (w1 + w2 + w3 + w4 + gap * 3.0f) * 0.5f, by = vp_y + vp_h * 0.935f;
        draw_role_prompt(dl, sans, serif, x, by, scale, fade, PROMPT_ROLE_CANCEL, back, &x);
        draw_role_prompt(dl, sans, serif, x + gap, by, scale, fade, PROMPT_ROLE_TABS, "Carried / Box", &x);
        draw_arrow_keycap_prompt(dl, sans, serif, x + gap, by, scale, fade, true, "Browse", &x);
        draw_role_prompt(dl, sans, serif, x + gap, by, scale, fade, PROMPT_ROLE_CONFIRM, ok, nullptr);
    }
}


// ======================================================================================
// SH4 HD title screen. Visual port of SH3: Definitive Edition's title (modern_render_title_menu):
// full-screen background (assets/title_bg.png), logo, "press any key", glowing menu, prompts.
// sh4_game.cpp wraps SH4's title state 0x0052A760 and its menu tick 0x00528A50; the menu
// itself (cursor, New Game difficulty list, Continue/Load/Options/Exit) stays SH4's own.
// ======================================================================================
namespace {

struct Sh4TitleUi {
    bool initialized = false;
    int last_state_frame = -1000;
    uint32_t state_sub = 0;           // SH4 title state sub-state (2 fade-in, 3 menu, 100 fade-out)
    float native_black = 1.0f;        // SH4's own title fade (0x0109289C / 128)
    Uint64 open_ms = 0, sub_change_ms = 0, last_render_ms = 0, reveal_ms = 0;
    bool press_any = false, reveal = false;
    bool prev_any = true;
    int last_menu_frame = -1000;
    // Snapshot of SH4's menu, refreshed by the menu tick.
    int mode = 1;                     // 1 main, 2 difficulty
    int count = 0, selected = 0;
    char labels[8][32] = {};
    bool enabled[8] = {};
    float glow[8] = {};
    NormRect rects[8] = {};
    bool prev_up = true, prev_down = true, prev_confirm = true, prev_cancel = true, prev_lmb = true;
    float last_mx = -1.0f, last_my = -1.0f;
    Uint64 repeat_next_ms = 0;
    bool was_in_options = false;
};
Sh4TitleUi g_t4;
bool g_t4_press_any_next = true;      // first title of the session, and after the attract movie

}  // namespace

bool modern_title_active(void) {
    if (!g_sh3_config.modern_mode || !g_t4.initialized) return false;
    if (rt_frame - g_t4.last_state_frame > 3) return false;
    // Sub-states 0/1 (title being built) are covered too: SH4 already draws its own title menu there,
    // which flashed for a frame or three whenever the title came back (attract movie, Load, Options).
    // Sub 4 = the frame a choice is confirmed (then 100/101): SH4's own menu showed for that frame.
    return g_t4.state_sub <= 4u || g_t4.state_sub == 100u || g_t4.state_sub == 101u;
}

void modern_title_mark_bg_frame(void) {}

void sh4_title_state_frame(uint32_t sub, float native_black, bool attract) {
    Uint64 now = SDL_GetTicks();
    if (!g_t4.initialized || rt_frame - g_t4.last_state_frame > 4) {
        g_t4 = Sh4TitleUi{};
        g_t4.initialized = true;
        g_t4.open_ms = g_t4.sub_change_ms = now;
        g_t4.press_any = g_t4_press_any_next;
        g_t4_press_any_next = false;
    }
    if (attract) g_t4_press_any_next = true;   // idle: the attract movie starts
    g_t4.last_state_frame = rt_frame;
    if (sub != g_t4.state_sub) rt_log("SH4TITLE f=%d sub %u -> %u fade %.2f", rt_frame, g_t4.state_sub, sub, native_black);
    g_t4.state_sub = sub;
    g_t4.native_black = clamp_f(native_black, 0.0f, 1.0f);
}

// Called from the wrapped menu tick (sub-state 1 = main list, 2 = New Game difficulty list).
// Returns 0 nothing, 1 move cursor to *out_idx, 2 confirm, 3 cancel. *out_input = any input seen.
int sh4_title_menu_input(int mode, int count, const char *const *labels, const bool *enabled, int selected,
                         int *out_idx, bool *out_input) {
    *out_idx = selected;
    *out_input = false;
    Uint64 now = SDL_GetTicks();
    if (mode != g_t4.mode) { g_t4.mode = mode; g_t4.sub_change_ms = now; }
    g_t4.last_menu_frame = rt_frame;
    g_t4.count = std::min(count, 8);
    g_t4.selected = selected;
    for (int i = 0; i < g_t4.count; i++) {
        snprintf(g_t4.labels[i], sizeof(g_t4.labels[i]), "%s", labels[i]);
        g_t4.enabled[i] = enabled[i];
    }

    uint32_t pad = dinput_pad_menu_mask();
    bool up = dinput_key_down(SDL_SCANCODE_UP) || dinput_key_down(SDL_SCANCODE_W) || (pad & 1u);
    bool down = dinput_key_down(SDL_SCANCODE_DOWN) || dinput_key_down(SDL_SCANCODE_S) || (pad & 2u);
    bool confirm = dinput_key_down(SDL_SCANCODE_RETURN) || dinput_key_down(SDL_SCANCODE_KP_ENTER) ||
                   dinput_key_down(SDL_SCANCODE_SPACE) || (pad & 16u);
    bool cancel = dinput_key_down(SDL_SCANCODE_ESCAPE) || dinput_key_down(SDL_SCANCODE_BACKSPACE) || (pad & 32u);
    float mx = 0.0f, my = 0.0f;
    bool lmb = false, rmb = false;
    bool has_mouse = rt_get_ui_mouse_norm(&mx, &my, &lmb, &rmb);
    if (g_t4.was_in_options) {   // just back from the HD options: swallow held keys
        g_t4.was_in_options = false;
        g_t4.prev_up = g_t4.prev_down = g_t4.prev_confirm = g_t4.prev_cancel = g_t4.prev_lmb = true;
        g_t4.sub_change_ms = now;
    }
    bool any = up || down || confirm || cancel || (has_mouse && lmb) || dinput_key_down(SDL_SCANCODE_LEFT) ||
               dinput_key_down(SDL_SCANCODE_RIGHT) || pad != 0u;

    if (g_t4.press_any) {
        if (any && !g_t4.prev_any && g_t4.state_sub == 3u) {
            g_t4.press_any = false;
            g_t4.reveal = true;
            g_t4.reveal_ms = now;
            *out_input = true;
            g_t4.prev_up = up; g_t4.prev_down = down; g_t4.prev_confirm = confirm;
            g_t4.prev_cancel = cancel; g_t4.prev_lmb = has_mouse && lmb;
            g_t4.prev_any = any;
            return 4;   // play the "enter" sound
        }
        g_t4.prev_any = any;
        return 0;
    }
    g_t4.prev_any = any;
    if (g_t4.state_sub != 3u) return 0;
    if (g_t4.reveal && now - g_t4.reveal_ms < 450u) {   // let the menu fade in first
        g_t4.prev_up = up; g_t4.prev_down = down; g_t4.prev_confirm = confirm; g_t4.prev_cancel = cancel;
        g_t4.prev_lmb = has_mouse && lmb;
        return 0;
    }

    bool up_t = up && !g_t4.prev_up, down_t = down && !g_t4.prev_down;
    if ((up || down) && !(up_t || down_t) && now >= g_t4.repeat_next_ms) {
        up_t = up; down_t = down; g_t4.repeat_next_ms = now + 115u;
    } else if (up_t || down_t) {
        g_t4.repeat_next_ms = now + 320u;
    }
    bool confirm_t = confirm && !g_t4.prev_confirm, cancel_t = cancel && !g_t4.prev_cancel;
    bool click = has_mouse && lmb && !g_t4.prev_lmb;
    g_t4.prev_up = up; g_t4.prev_down = down; g_t4.prev_confirm = confirm; g_t4.prev_cancel = cancel;
    g_t4.prev_lmb = has_mouse && lmb;
    bool moved = has_mouse && (fabsf(mx - g_t4.last_mx) > 0.002f || fabsf(my - g_t4.last_my) > 0.002f);
    if (has_mouse) { g_t4.last_mx = mx; g_t4.last_my = my; }
    if (up_t || down_t || confirm_t || cancel_t || click || moved) *out_input = true;

    if (cancel_t) return mode == 2 ? 3 : 0;
    int target = selected;
    bool hit_click = false;
    if (has_mouse && (moved || click)) {
        for (int i = 0; i < g_t4.count; i++) {
            const NormRect &r = g_t4.rects[i];
            if (g_t4.enabled[i] && mx >= r.x0 && mx <= r.x1 && my >= r.y0 && my <= r.y1) { target = i; hit_click = click; }
        }
    }
    if ((up_t || down_t) && g_t4.count > 0) {   // wrap, skipping greyed items (Continue without a save)
        int dir = up_t ? -1 : 1, t = selected;
        for (int k = 0; k < g_t4.count; k++) {
            t = (t + dir + g_t4.count) % g_t4.count;
            if (g_t4.enabled[t]) break;
        }
        target = t;
    }
    if (target != selected) { *out_idx = target; return 1; }
    if (confirm_t || hit_click) return 2;
    return 0;
}

void sh4_title_note_options_open(void) { g_t4.was_in_options = true; }

void modern_render_title_menu(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (!modern_title_active() || sh4_options_open()) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (!dl || vp_w < 100.0f || vp_h < 100.0f) return;
    ImFont *serif = d3d12_get_serif_font();
    ImFont *sans = d3d12_get_sans_font();
    if (!serif) serif = ImGui::GetFont();
    if (!sans) sans = ImGui::GetFont();
    const ImGuiIO &io = ImGui::GetIO();
    const float disp_w = std::max(io.DisplaySize.x, 1.0f), disp_h = std::max(io.DisplaySize.y, 1.0f);

    Uint64 now = SDL_GetTicks();
    float dt = g_t4.last_render_ms ? clamp_f(static_cast<float>(now - g_t4.last_render_ms) * 0.001f, 0.0005f, 0.05f) : 1.0f / 60.0f;
    g_t4.last_render_ms = now;
    const float scale = clamp_f(vp_h / 1080.0f, 0.55f, 2.5f);
    const float t_sec = static_cast<float>(now) * 0.001f;
    const float pulse = 0.94f + 0.06f * sinf(t_sec * 2.4f);
    const float glow_in = 1.0f - expf(-12.5f * dt), glow_out = 1.0f - expf(-8.5f * dt);
    const bool menu_live = (rt_frame - g_t4.last_menu_frame) <= 3 && g_t4.count > 0;
    const bool in_press_any = g_t4.press_any;
    const float ui_fade = ease_out_cubic(clamp_f(static_cast<float>(now - g_t4.open_ms) * 0.001f / 0.50f, 0.0f, 1.0f));
    const float sub_fade = ease_out_cubic(clamp_f(static_cast<float>(now - g_t4.sub_change_ms) * 0.001f / 0.24f, 0.0f, 1.0f));
    const float rev_sec = g_t4.reveal ? clamp_f(static_cast<float>(now - g_t4.reveal_ms) * 0.001f, 0.0f, 2.0f)
                                      : (in_press_any ? 0.0f : 2.0f);
    const float logo_settle = in_press_any ? 0.0f : ease_out_cubic(clamp_f(rev_sec / 0.72f, 0.0f, 1.0f));
    const float menu_alpha = (in_press_any || !menu_live) ? 0.0f : ui_fade * (0.15f + 0.85f * sub_fade);
    const float cx = vp_x + vp_w * 0.50f;

    {   // background (cover-fit) + bottom shade + centre veil
        uint32_t bw = 0, bh = 0;
        uint64_t bg = d3d12_get_title_bg_tex(&bw, &bh);
        if (bg && bw && bh) {
            float src = static_cast<float>(bw) / static_cast<float>(bh), dst = vp_w / vp_h;
            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
            if (dst > src) { float k = src / dst; v0 = (1.0f - k) * 0.5f; v1 = 1.0f - v0; }
            else if (dst < src) { float k = dst / src; u0 = (1.0f - k) * 0.5f; u1 = 1.0f - u0; }
            dl->AddImage(static_cast<ImTextureID>(bg), ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h),
                         ImVec2(u0, v0), ImVec2(u1, v1), IM_COL32(255, 255, 255, 255));
        } else {
            dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(12, 6, 4, 255));
        }
        ImU32 b0 = IM_COL32(4, 2, 2, 0), b1 = IM_COL32(4, 2, 2, 212);
        dl->AddRectFilledMultiColor(ImVec2(vp_x, vp_y + vp_h * 0.83f), ImVec2(vp_x + vp_w, vp_y + vp_h), b0, b0, b1, b1);
        float veil = in_press_any ? 76.0f * ui_fade : 112.0f * menu_alpha;
        if (veil > 1.0f)
            draw_smooth_radial_glow(dl, cx, vp_y + vp_h * 0.57f, vp_w * 0.26f, vp_h * 0.28f, 10, 4, 3, static_cast<int>(veil));
    }

    {   // logo
        uint32_t lw = 0, lh = 0;
        uint64_t lt = d3d12_get_pause_logo_tex(&lw, &lh);
        float float_y = (1.0f - logo_settle) * sinf(t_sec * 1.15f) * (3.2f * scale);
        float lcy = vp_y + vp_h * (0.305f + (0.212f - 0.305f) * logo_settle) + float_y;
        if (lt && lw && lh) {
            float aspect = static_cast<float>(lw) / static_cast<float>(lh);
            float zoom = 1.08f - 0.08f * logo_settle;
            float w = vp_w * 0.365f * zoom, h = w / aspect, maxh = vp_h * 0.172f * zoom;
            if (h > maxh) { h = maxh; w = h * aspect; }
            float x0 = floorf(cx - w * 0.5f + 0.5f), y0 = floorf(lcy - h * 0.5f + 0.5f);
            draw_smooth_radial_glow(dl, cx, lcy, w * 0.72f, h * 1.05f, 178, 52, 28,
                                    static_cast<int>(ui_fade * (36.0f + 26.0f * (1.0f - logo_settle)) * pulse));
            float sox = 3.0f * scale, soy = 4.0f * scale;
            ImTextureID tid = static_cast<ImTextureID>(lt);
            dl->AddImage(tid, ImVec2(x0 + sox, y0 + soy), ImVec2(x0 + w + sox, y0 + h + soy), ImVec2(0, 0), ImVec2(1, 1),
                         IM_COL32(0, 0, 0, static_cast<int>(188.0f * ui_fade)));
            dl->AddImage(tid, ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), ImVec2(0, 0), ImVec2(1, 1),
                         IM_COL32(255, 255, 255, static_cast<int>(255.0f * ui_fade)));
        } else {
            draw_tracked_text_centered(dl, serif, 52.0f * scale, cx, lcy - 28.0f * scale, 6.0f * scale,
                                       IM_COL32(248, 242, 232, static_cast<int>(255.0f * ui_fade)),
                                       IM_COL32(0, 0, 0, static_cast<int>(220.0f * ui_fade)), 2.5f * scale,
                                       "SILENT HILL 4: THE ROOM");
        }
    }

    if (in_press_any || (g_t4.reveal && rev_sec < 0.78f)) {   // PRESS ANY KEY
        const float pcy = vp_y + vp_h * 0.612f;
        const bool is_pad = (rt_get_active_prompt_style() != PROMPT_KEYBOARD);
        const char *txt = is_pad ? "PRESS ANY BUTTON TO ENTER" : "PRESS ANY KEY TO ENTER";
        if (in_press_any) {
            float pa = ui_fade * (0.54f + 0.46f * (0.5f + 0.5f * sinf(t_sec * 2.25f)));
            float fsz = 25.0f * scale, tr = 4.4f * scale, tw = measure_tracked_text(serif, fsz, tr, txt);
            draw_smooth_radial_glow(dl, cx, pcy, tw * 0.72f + 110.0f * scale, 38.0f * scale, 198, 52, 32, static_cast<int>(126.0f * pa));
            draw_smooth_radial_glow(dl, cx, pcy, tw * 0.46f + 46.0f * scale, 16.0f * scale, 250, 146, 86, static_cast<int>(58.0f * pa));
            draw_tracked_text_centered(dl, serif, fsz, cx, pcy - fsz * 0.52f, tr, IM_COL32(246, 238, 226, static_cast<int>(248.0f * pa)),
                                       IM_COL32(0, 0, 0, static_cast<int>(224.0f * ui_fade)), 2.0f * scale, txt);
        } else {
            float et = clamp_f(rev_sec / 0.46f, 0.0f, 1.0f), ee = ease_out_cubic(et);
            float ta = (1.0f - et) * (1.0f - et) * ui_fade;
            float ft = clamp_f(rev_sec / 0.72f, 0.0f, 1.0f);
            float fe = ft < 0.22f ? ft / 0.22f : (1.0f - (ft - 0.22f) / 0.78f) * (1.0f - (ft - 0.22f) / 0.78f);
            float fw = (190.0f + 520.0f * ease_out_cubic(ft)) * scale, fh = (22.0f + 38.0f * (1.0f - ft * 0.55f)) * scale;
            draw_smooth_radial_glow(dl, cx, pcy, fw, fh * 1.45f, 214, 56, 34, static_cast<int>(215.0f * fe));
            draw_smooth_radial_glow(dl, cx, pcy, fw * 0.68f, fh * 0.52f, 255, 224, 188, static_cast<int>(165.0f * fe));
            if (ta > 0.008f) {
                float fsz = (25.0f + 3.2f * ee) * scale;
                draw_tracked_text_centered(dl, serif, fsz, cx, pcy - fsz * 0.52f - 8.0f * ee * scale, (4.4f + 13.5f * ee) * scale,
                                           IM_COL32(255, 246, 232, static_cast<int>(255.0f * ta)),
                                           IM_COL32(0, 0, 0, static_cast<int>(210.0f * ta)), 2.0f * scale, txt);
            }
        }
    }

    if (menu_alpha > 0.005f) {   // menu stack
        const bool is_sub = g_t4.mode == 2;
        const float sub_dy = is_sub ? (1.0f - sub_fade) * 10.0f * scale : 0.0f;
        if (is_sub) {
            draw_tracked_text_centered(dl, serif, 23.0f * scale, cx, vp_y + vp_h * 0.365f + sub_dy, 4.2f * scale,
                                       IM_COL32(236, 194, 158, static_cast<int>(232.0f * menu_alpha)),
                                       IM_COL32(0, 0, 0, static_cast<int>(215.0f * menu_alpha)), 1.6f * scale, "NEW GAME");
            draw_tracked_text_centered(dl, serif, 20.0f * scale, cx, vp_y + vp_h * 0.405f + sub_dy, 0.6f * scale,
                                       IM_COL32(196, 184, 172, static_cast<int>(195.0f * menu_alpha)),
                                       IM_COL32(0, 0, 0, static_cast<int>(200.0f * menu_alpha)), 1.3f * scale,
                                       "Choose the difficulty level.");
        }
        const float isz = 38.0f * scale, itr = 1.0f * scale;
        const float step = vp_h * 0.068f;
        const float first = is_sub ? vp_y + vp_h * 0.495f + sub_dy : vp_y + vp_h * 0.438f;
        for (int i = 0; i < g_t4.count; i++) {
            float reveal = 1.0f, idy = 0.0f;
            if (!is_sub && g_t4.reveal) {
                float u = clamp_f((rev_sec - (0.22f + static_cast<float>(i) * 0.065f)) / 0.34f, 0.0f, 1.0f);
                reveal = ease_out_cubic(u);
                idy = (1.0f - reveal) * 14.0f * scale;
            }
            float ia = menu_alpha * reveal;
            float target = (i == g_t4.selected) ? 1.0f : 0.0f;
            g_t4.glow[i] += (target - g_t4.glow[i]) * (target > g_t4.glow[i] ? glow_in : glow_out);
            float g = clamp_f(g_t4.glow[i], 0.0f, 1.0f);
            const char *lbl = g_t4.labels[i];
            float tw = measure_tracked_text(serif, isz, itr, lbl);
            float cy = first + static_cast<float>(i) * step + idy;
            float hw = std::max(tw * 0.5f + 46.0f * scale, 128.0f * scale);
            g_t4.rects[i] = {(cx - hw) / disp_w, (cy - step * 0.46f) / disp_h, (cx + hw) / disp_w, (cy + step * 0.46f) / disp_h};
            if (ia <= 0.005f) continue;
            bool en = g_t4.enabled[i];
            if (g > 0.005f) {
                float gw = std::max(tw * 0.64f + 92.0f * scale, 165.0f * scale), gh = 38.0f * scale;
                float gm = en ? 1.0f : 0.45f;
                draw_smooth_radial_glow(dl, cx, cy, gw, gh, 206, 52, 32, static_cast<int>(184.0f * ia * g * pulse * gm));
                draw_smooth_radial_glow(dl, cx, cy, gw * 0.64f, gh * 0.56f, 250, 128, 72, static_cast<int>(94.0f * ia * g * pulse * gm));
            }
            ImU32 col = en ? IM_COL32(static_cast<int>(186.0f + 69.0f * g), static_cast<int>(177.0f + 73.0f * g),
                                      static_cast<int>(166.0f + 78.0f * g), static_cast<int>((196.0f + 59.0f * g) * ia))
                           : IM_COL32(120, 112, 106, static_cast<int>((120.0f + 40.0f * g) * ia));
            draw_tracked_text_centered(dl, serif, isz, cx, cy - isz * 0.52f, itr, col,
                                       IM_COL32(0, 0, 0, static_cast<int>((208.0f + 38.0f * g) * ia)), 2.0f * scale, lbl);
        }
    }

    float bar_a = (in_press_any || !menu_live) ? 0.0f
                : (g_t4.reveal ? ui_fade * ease_out_cubic(clamp_f((rev_sec - 0.38f) / 0.38f, 0.0f, 1.0f)) : ui_fade);
    if (bar_a > 0.01f) {   // prompts
        const bool is_sub = g_t4.mode == 2;
        float by = vp_y + vp_h * 0.944f, gap = 30.0f * scale;
        float w_nav = measure_arrow_keycap_prompt(sans, serif, scale, "Navigate");
        float w_sel = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CONFIRM, "Select");
        float w_bak = is_sub ? measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CANCEL, "Back") + gap : 0.0f;
        float nx = vp_x + (vp_w - (w_bak + w_nav + gap + w_sel)) * 0.5f;
        if (is_sub) { draw_role_prompt(dl, sans, serif, nx, by, scale, bar_a, PROMPT_ROLE_CANCEL, "Back", &nx); nx += gap; }
        draw_arrow_keycap_prompt(dl, sans, serif, nx, by, scale, bar_a, false, "Navigate", &nx);
        nx += gap;
        draw_role_prompt(dl, sans, serif, nx, by, scale, bar_a, PROMPT_ROLE_CONFIRM, "Select", nullptr);
    }

    if (ui_fade > 0.01f) {   // credits, bottom right
        const char *kBuild = ui_text("Silent Hill 4: The Room Remaster  |  Work in progress  (DX12)");
        const char *kCredit = ui_text("Port by Draco  -  based on Silent Hill 3: Definitive Edition by heather.masonn");
        static const char *kCopy = "\xC2\xA9 1999-2004 Konami Computer Entertainment Tokyo";
        const float rx = vp_x + vp_w * 0.968f;
        const float sv = 14.0f * scale, sc = 16.0f * scale, sk = 13.5f * scale;
        ImVec2 vsz = sans->CalcTextSizeA(sv, FLT_MAX, 0.0f, kBuild);
        ImVec2 csz = serif->CalcTextSizeA(sc, FLT_MAX, 0.0f, kCredit);
        ImVec2 ksz = serif->CalcTextSizeA(sk, FLT_MAX, 0.0f, kCopy);
        float yk = vp_y + vp_h * 0.962f - ksz.y, yc = yk - csz.y - 3.5f * scale, yv = yc - vsz.y - 3.0f * scale;
        ImU32 sh = IM_COL32(0, 0, 0, static_cast<int>(210.0f * ui_fade));
        dl->AddText(sans, sv, ImVec2(rx - vsz.x + 1.2f * scale, yv + 1.4f * scale), sh, kBuild);
        dl->AddText(sans, sv, ImVec2(rx - vsz.x, yv), IM_COL32(224, 212, 196, static_cast<int>(196.0f * ui_fade)), kBuild);
        dl->AddText(serif, sc, ImVec2(rx - csz.x + 1.2f * scale, yc + 1.4f * scale), sh, kCredit);
        dl->AddText(serif, sc, ImVec2(rx - csz.x, yc), IM_COL32(232, 202, 178, static_cast<int>(190.0f * ui_fade)), kCredit);
        dl->AddText(serif, sk, ImVec2(rx - ksz.x + 1.1f * scale, yk + 1.3f * scale), sh, kCopy);
        dl->AddText(serif, sk, ImVec2(rx - ksz.x, yk), IM_COL32(198, 186, 174, static_cast<int>(164.0f * ui_fade)), kCopy);
    }

    {   // fades: our open fade and SH4's own title fade-in / fade-out
        float in_black = 1.0f - ease_out_cubic(clamp_f(static_cast<float>(now - g_t4.open_ms) * 0.001f / 0.30f, 0.0f, 1.0f));
        float black = std::max(in_black, g_t4.native_black);
        if (g_t4.state_sub <= 1u) black = 1.0f;   // title still being built: stay black until SH4's fade-in starts
        if (black > 0.004f)
            dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(0, 0, 0, static_cast<int>(black * 255.0f + 0.5f)));
    }
}


// ======================================================================================
// SH4 HD boot warning ("Some parts of this game may be considered violent or cruel.").
// SH4's boot splash 0x00518E30 shows slide 0x0108FA90 (0 Konami, 1 KCET, 2 warning) with
// the fade level 0x0108F990 (0..128). For the warning slide the HD version draws
// assets/warning_bg.png and the text in the Definitive style (SH3:DE boot disclaimer look).
// ======================================================================================
namespace {
struct Sh4WarnUi {
    int last_frame = -1000;
    float fade = 1.0f;        // 1 = black
    Uint64 open_ms = 0;
};
Sh4WarnUi g_w4;
}  // namespace

void sh4_boot_warning_frame(float native_black) {
    if (rt_frame - g_w4.last_frame > 4) g_w4.open_ms = SDL_GetTicks();
    g_w4.last_frame = rt_frame;
    g_w4.fade = clamp_f(native_black, 0.0f, 1.0f);
}

bool modern_boot_splash_active(void) {
    return g_sh3_config.modern_mode && (rt_frame - g_w4.last_frame) <= 3;
}

void modern_render_boot_splash(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (!modern_boot_splash_active()) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (!dl || vp_w < 64.0f || vp_h < 64.0f) return;
    ImFont *serif = d3d12_get_serif_font();
    if (!serif) serif = ImGui::GetFont();
    const ImGuiIO &io = ImGui::GetIO();
    dl->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(io.DisplaySize.x, io.DisplaySize.y), IM_COL32(0, 0, 0, 255));
    const float scale = clamp_f(vp_h / 1080.0f, 0.55f, 2.2f);
    const float cx = vp_x + vp_w * 0.5f;

    uint32_t ww = 0, wh = 0;
    uint64_t wtex = d3d12_get_warning_bg_tex(&ww, &wh);
    if (wtex && ww && wh) {
        float src = static_cast<float>(ww) / static_cast<float>(wh), dst = vp_w / vp_h;
        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
        if (dst > src) { float k = src / dst; v0 = (1.0f - k) * 0.5f; v1 = 1.0f - v0; }
        else if (dst < src) { float k = dst / src; u0 = (1.0f - k) * 0.5f; u1 = 1.0f - u0; }
        dl->AddImage(static_cast<ImTextureID>(wtex), ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h),
                     ImVec2(u0, v0), ImVec2(u1, v1), IM_COL32(255, 255, 255, 255));
    }
    static const char *kLines[2] = {"Some parts of this game may be", "considered violent or cruel."};
    float sz = 39.0f * scale, tr = 1.45f * scale, step = sz * 1.34f;
    float top = vp_y + vp_h * 0.50f - step;
    float maxw = std::max(measure_tracked_text(serif, sz, tr, kLines[0]), measure_tracked_text(serif, sz, tr, kLines[1]));
    draw_smooth_radial_glow(dl, cx, top + step, std::max(maxw * 0.64f + 120.0f * scale, vp_w * 0.30f),
                            step * 1.45f + 78.0f * scale, 8, 4, 4, 195);
    for (int i = 0; i < 2; i++)
        draw_tracked_text_centered(dl, serif, sz, cx, top + static_cast<float>(i) * step, tr,
                                   IM_COL32(236, 228, 216, 250), IM_COL32(0, 0, 0, 230), 2.0f * scale, kLines[i]);
    if (g_w4.fade > 0.004f)
        dl->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(io.DisplaySize.x, io.DisplaySize.y),
                          IM_COL32(0, 0, 0, static_cast<int>(g_w4.fade * 255.0f + 0.5f)));
}


// =====================================================================================================
// HD save / load screen (SH3:DE style) over SH4's own save/load logic.
//
// SH4 keeps running the screen: its list input 0x00570F30 (30 slots, 10 visible; cursor
// *(0x013D1AB0 + mode*4), first visible row *(0x013D1A5C + mode*4)), the save task's Yes/No prompt
// 0x00570590 (cursor 0x013D1A00: 0 Yes, 1 No) and the load messages (title state 4: sub-state 301
// loading, 998 done). We draw the screen from the same data - slot records at
// 0x0107C1A0 + mode*0x5E4 + 0x10 + slot*0x30 (+0x10 status 7 = used, +0x12 location, +0x14 play time
// in 1/30 s, +0x24 difficulty, +0x2C number of saves) - and route the mouse into SH4's cursor/confirm.
// Anything we do not recognise is left to SH4's own screen.
// =====================================================================================================
namespace {
struct Sh4SaveUi {
    bool save_mode = false;
    uint32_t mode = 0;
    int top = 0, cur = 0;
    int list_frame = -100, yn_frame = -100, status_frame = -100, hold_frame = -100;
    Uint64 close_ms = 0;       // SH4 is closing the screen: fade to black from here
    int yn = 1;
    int yn_kind = 0;
    int status = 0;            // 1 loading, 2 loaded, 3 saving, 4 saved, 5 deleting, 6 deleted
    NormRect rows[10] = {};
    NormRect yn_rects[2] = {};
    float glow[10] = {};
    float yn_glow[2] = {};
    float last_mx = -1.0f, last_my = -1.0f;
    bool prev_lmb = true, prev_rmb = true;
    Uint64 open_ms = 0, last_render_ms = 0;
    int last_active_frame = -100;
} g_sl4;

using SlotInfo = Sh4SlotInfo;
SlotInfo sl_slot(uint32_t mode, int i) { return sh4_save_slot_info(mode, i); }

const char *sl_location_name(int id) {
    switch (id) {
    case 1: case 10: return "Room 302";
    case 2: return "Subway World";
    case 3: return "Forest World";
    case 4: return "Water Prison World";
    case 5: return "Building World";
    case 6: return "Apartment World";
    case 7: return "Hospital World";
    default: return "Room 302";
    }
}

const char *sl_difficulty_name(int d) {
    switch (d) { case 1: return "Easy"; case 2: return "Normal"; case 3: return "Hard"; default: return "-"; }
}

bool sl_mouse(float *mx, float *my, bool *lmb, bool *rmb) { return rt_get_ui_mouse_norm(mx, my, lmb, rmb); }
}  // namespace

bool sh4_saveload_active(void) {
    int f = rt_frame;
    return (f - g_sl4.list_frame) <= 2 || (f - g_sl4.yn_frame) <= 2 || (f - g_sl4.status_frame) <= 2 ||
           (f - g_sl4.hold_frame) <= 2;
}

// SH4 is still inside its save/load screen (between the list, the question and the progress message,
// or closing it): keep the HD screen up so the original never shows through. closing = fade to black.
void sh4_saveload_hold_frame(bool closing) {
    if (!sh4_saveload_active()) return;   // only continue a screen we were already showing
    g_sl4.hold_frame = rt_frame;
    if (closing && g_sl4.close_ms == 0) g_sl4.close_ms = SDL_GetTicks();
}

// From the wrapped list input. Returns the row (0..9) the mouse moved onto (-1 none); *click = row
// clicked (confirm), *back = right click (cancel).
int sh4_saveload_list_frame(bool save_mode, uint32_t mode, int top, int cur, bool *click, bool *back) {
    *click = false; *back = false;
    if (!sh4_saveload_active()) { g_sl4.open_ms = SDL_GetTicks(); g_sl4.prev_lmb = g_sl4.prev_rmb = true; }
    g_sl4.close_ms = 0;
    g_sl4.save_mode = save_mode; g_sl4.mode = mode; g_sl4.top = top; g_sl4.cur = cur;
    g_sl4.list_frame = rt_frame;
    float mx = 0, my = 0; bool lmb = false, rmb = false;
    if (!sl_mouse(&mx, &my, &lmb, &rmb)) return -1;
    bool moved = fabsf(mx - g_sl4.last_mx) > 0.002f || fabsf(my - g_sl4.last_my) > 0.002f;
    bool lclick = lmb && !g_sl4.prev_lmb, rclick = rmb && !g_sl4.prev_rmb;
    g_sl4.last_mx = mx; g_sl4.last_my = my; g_sl4.prev_lmb = lmb; g_sl4.prev_rmb = rmb;
    int hit = -1;
    for (int r = 0; r < 10; r++) {
        const NormRect &q = g_sl4.rows[r];
        if (mx >= q.x0 && mx <= q.x1 && my >= q.y0 && my <= q.y1) hit = r;
    }
    if (rclick) *back = true;
    if (hit >= 0 && lclick) *click = (top + hit == cur);   // first click selects, click on the selected row confirms
    if (hit >= 0 && (moved || lclick)) return hit;
    return -1;
}

// From the wrapped Yes/No prompt input. Returns the option under the mouse (-1 none); *click confirms it.
int sh4_saveload_yn_frame(int yn, int kind, bool *click) {
    *click = false;
    if ((rt_frame - g_sl4.yn_frame) > 2) { g_sl4.prev_lmb = true; g_sl4.yn_glow[0] = g_sl4.yn_glow[1] = 0.0f; }
    g_sl4.yn_frame = rt_frame;
    g_sl4.yn = yn;
    g_sl4.yn_kind = kind;
    float mx = 0, my = 0; bool lmb = false, rmb = false;
    if (!sl_mouse(&mx, &my, &lmb, &rmb)) return -1;
    bool moved = fabsf(mx - g_sl4.last_mx) > 0.002f || fabsf(my - g_sl4.last_my) > 0.002f;
    bool lclick = lmb && !g_sl4.prev_lmb;
    g_sl4.last_mx = mx; g_sl4.last_my = my; g_sl4.prev_lmb = lmb; g_sl4.prev_rmb = rmb;
    for (int i = 0; i < 2; i++) {
        const NormRect &q = g_sl4.yn_rects[i];
        if (mx >= q.x0 && mx <= q.x1 && my >= q.y0 && my <= q.y1) {
            if (lclick) *click = true;
            if (moved || lclick) return i;
        }
    }
    return -1;
}

// Load progress (title state 4): 1 = loading, 2 = loaded.
void sh4_saveload_status_frame(int status) {
    if (!sh4_saveload_active()) return;   // only continue a screen we were already showing
    g_sl4.status = status;
    g_sl4.status_frame = rt_frame;
}

void modern_render_saveload_menu(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (!sh4_saveload_active() || sh4_options_open()) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (!dl || vp_w < 100.0f || vp_h < 100.0f) return;
    ImFont *serif = d3d12_get_serif_font();
    ImFont *sans = d3d12_get_sans_font();
    if (!serif) serif = ImGui::GetFont();
    if (!sans) sans = ImGui::GetFont();
    const ImGuiIO &io = ImGui::GetIO();
    const float disp_w = std::max(io.DisplaySize.x, 1.0f), disp_h = std::max(io.DisplaySize.y, 1.0f);
    Uint64 now = SDL_GetTicks();
    float dt = g_sl4.last_render_ms ? clamp_f(static_cast<float>(now - g_sl4.last_render_ms) * 0.001f, 0.0005f, 0.05f) : 1.0f / 60.0f;
    g_sl4.last_render_ms = now;
    const float scale = clamp_f(vp_h / 1080.0f, 0.55f, 2.5f);
    const float t_sec = static_cast<float>(now) * 0.001f;
    const float pulse = 0.94f + 0.06f * sinf(t_sec * 2.4f);
    const float fade = ease_out_cubic(clamp_f(static_cast<float>(now - g_sl4.open_ms) * 0.001f / 0.35f, 0.0f, 1.0f));
    const float glow_in = 1.0f - expf(-12.5f * dt), glow_out = 1.0f - expf(-8.5f * dt);
    const bool in_list = (rt_frame - g_sl4.list_frame) <= 2;
    const bool in_yn = (rt_frame - g_sl4.yn_frame) <= 2;
    const bool in_status = !in_list && !in_yn && (rt_frame - g_sl4.status_frame) <= 2;

    {   // background: Draco's save artwork (cover-fit), darkened toward the list side
        dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(6, 3, 3, 255));
        uint32_t bw = 0, bh = 0;
        uint64_t bg = d3d12_get_save_bg_tex(&bw, &bh);
        if (bg && bw && bh) {
            float src = static_cast<float>(bw) / static_cast<float>(bh), dst = vp_w / vp_h;
            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
            if (dst > src) { float k = src / dst; v0 = (1.0f - k) * 0.5f; v1 = 1.0f - v0; }
            else if (dst < src) { float k = dst / src; u0 = (1.0f - k) * 0.5f; u1 = 1.0f - u0; }
            dl->AddImage(static_cast<ImTextureID>(bg), ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h),
                         ImVec2(u0, v0), ImVec2(u1, v1), IM_COL32(255, 255, 255, static_cast<int>(255.0f * fade)));
        }
        ImU32 l0 = IM_COL32(4, 2, 2, 222), l1 = IM_COL32(4, 2, 2, 120);
        dl->AddRectFilledMultiColor(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w * 0.62f, vp_y + vp_h), l0, l1, l1, l0);
        dl->AddRectFilled(ImVec2(vp_x + vp_w * 0.62f, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(4, 2, 2, 120));
        ImU32 b0 = IM_COL32(3, 1, 1, 0), b1 = IM_COL32(3, 1, 1, 220);
        dl->AddRectFilledMultiColor(ImVec2(vp_x, vp_y + vp_h * 0.84f), ImVec2(vp_x + vp_w, vp_y + vp_h), b0, b0, b1, b1);
        dl->AddRectFilledMultiColor(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h * 0.14f), b1, b1, b0, b0);
    }

    const float a = fade;
    const float lx = vp_x + vp_w * 0.075f;
    {   // header
        const char *title = g_sl4.save_mode ? "SAVE GAME" : "LOAD GAME";
        const char *sub = g_sl4.save_mode ? "Choose a slot to record your progress." : "Choose the game to continue.";
        float tsz = 34.0f * scale;
        float tw = measure_tracked_text(serif, tsz, 7.0f * scale, title);
        draw_tracked_text_centered(dl, serif, tsz, lx + tw * 0.5f, vp_y + vp_h * 0.085f, 7.0f * scale,
                                   IM_COL32(240, 226, 210, static_cast<int>(250.0f * a)), IM_COL32(0, 0, 0, static_cast<int>(220.0f * a)),
                                   2.0f * scale, title);
        dl->AddRectFilledMultiColor(ImVec2(lx, vp_y + vp_h * 0.085f + tsz * 1.22f), ImVec2(lx + vp_w * 0.42f, vp_y + vp_h * 0.085f + tsz * 1.22f + 1.5f * scale),
                                    IM_COL32(196, 70, 44, static_cast<int>(210.0f * a)), IM_COL32(196, 70, 44, 0),
                                    IM_COL32(196, 70, 44, 0), IM_COL32(196, 70, 44, static_cast<int>(210.0f * a)));
        dl->AddText(serif, 20.0f * scale, ImVec2(lx, vp_y + vp_h * 0.085f + tsz * 1.45f),
                    IM_COL32(200, 186, 172, static_cast<int>(215.0f * a)), ui_text(sub));
    }

    // slot rows
    const float row_h = vp_h * 0.056f;
    const float list_y = vp_y + vp_h * 0.225f;
    const float list_w = vp_w * 0.50f;
    const float rsz = 26.0f * scale;
    for (int r = 0; r < 10; r++) {
        int slot = g_sl4.top + r;
        if (slot < 0 || slot >= 30) continue;
        SlotInfo si = sl_slot(g_sl4.mode, slot);
        float y0 = list_y + static_cast<float>(r) * row_h, cy = y0 + row_h * 0.5f;
        g_sl4.rows[r] = {lx / disp_w, y0 / disp_h, (lx + list_w) / disp_w, (y0 + row_h) / disp_h};
        float target = (slot == g_sl4.cur) ? 1.0f : 0.0f;
        g_sl4.glow[r] += (target - g_sl4.glow[r]) * (target > g_sl4.glow[r] ? glow_in : glow_out);
        float g = clamp_f(g_sl4.glow[r], 0.0f, 1.0f);
        float dim = in_list ? 1.0f : 0.55f;
        if (g > 0.01f) {
            draw_smooth_radial_glow(dl, lx + list_w * 0.36f, cy, list_w * 0.52f, row_h * 0.9f, 196, 48, 30,
                                    static_cast<int>(150.0f * g * a * pulse * dim));
            dl->AddRectFilled(ImVec2(lx - 14.0f * scale, y0 + row_h * 0.22f), ImVec2(lx - 10.0f * scale, y0 + row_h * 0.78f),
                              IM_COL32(222, 92, 60, static_cast<int>(235.0f * g * a)));
        }
        dl->AddRectFilledMultiColor(ImVec2(lx, y0 + row_h - 1.0f * scale), ImVec2(lx + list_w, y0 + row_h),
                                    IM_COL32(150, 120, 100, static_cast<int>(70.0f * a)), IM_COL32(150, 120, 100, 0),
                                    IM_COL32(150, 120, 100, 0), IM_COL32(150, 120, 100, static_cast<int>(70.0f * a)));
        char num[8];
        snprintf(num, sizeof(num), "%02d", slot + 1);
        int ta = static_cast<int>((170.0f + 85.0f * g) * a * dim);
        ImU32 numc = IM_COL32(180, 150, 130, ta);
        ImU32 txtc = si.used ? IM_COL32(static_cast<int>(200 + 55 * g), static_cast<int>(190 + 60 * g), static_cast<int>(178 + 70 * g), ta)
                             : IM_COL32(130, 120, 112, static_cast<int>(ta * 0.85f));
        float ty = cy - rsz * 0.55f;
        dl->AddText(serif, rsz, ImVec2(lx + 1.5f * scale, ty + 1.8f * scale), IM_COL32(0, 0, 0, static_cast<int>(200.0f * a)), num);
        dl->AddText(serif, rsz, ImVec2(lx, ty), numc, num);
        const char *name = ui_text(si.used ? sl_location_name(si.location) : (g_sl4.save_mode ? "Empty slot" : "No data"));
        float nx = lx + 62.0f * scale;
        dl->AddText(serif, rsz, ImVec2(nx + 1.5f * scale, ty + 1.8f * scale), IM_COL32(0, 0, 0, static_cast<int>(200.0f * a)), name);
        dl->AddText(serif, rsz, ImVec2(nx, ty), txtc, name);
        if (si.used) {
            uint32_t secs = si.time / 30u;
            char right[48];
            snprintf(right, sizeof(right), "%s     %02u:%02u", ui_text_raw(sl_difficulty_name(si.difficulty)), secs / 3600u, (secs / 60u) % 60u);
            const char *right_d = ui_display(right);
            ImVec2 rs = serif->CalcTextSizeA(rsz * 0.86f, FLT_MAX, 0.0f, right_d);
            float rx = lx + list_w - rs.x - 6.0f * scale;
            dl->AddText(serif, rsz * 0.86f, ImVec2(rx + 1.5f * scale, ty + 3.0f * scale), IM_COL32(0, 0, 0, static_cast<int>(200.0f * a)), right_d);
            dl->AddText(serif, rsz * 0.86f, ImVec2(rx, ty + 1.5f * scale), txtc, right_d);
        }
    }
    {   // scroll position
        char rng[32];
        snprintf(rng, sizeof(rng), "%d - %d  /  30", g_sl4.top + 1, g_sl4.top + 10);
        float ry = list_y + 10.0f * row_h + 10.0f * scale;
        dl->AddText(sans, 15.0f * scale, ImVec2(lx, ry), IM_COL32(170, 156, 142, static_cast<int>(170.0f * a)), rng);
        if (g_sl4.top > 0)
            dl->AddTriangleFilled(ImVec2(lx + list_w * 0.5f - 9.0f * scale, list_y - 8.0f * scale), ImVec2(lx + list_w * 0.5f + 9.0f * scale, list_y - 8.0f * scale),
                                  ImVec2(lx + list_w * 0.5f, list_y - 18.0f * scale), IM_COL32(220, 190, 170, static_cast<int>(180.0f * a)));
        if (g_sl4.top < 20)
            dl->AddTriangleFilled(ImVec2(lx + list_w * 0.5f - 9.0f * scale, ry + 4.0f * scale), ImVec2(lx + list_w * 0.5f + 9.0f * scale, ry + 4.0f * scale),
                                  ImVec2(lx + list_w * 0.5f, ry + 14.0f * scale), IM_COL32(220, 190, 170, static_cast<int>(180.0f * a)));
    }

    {   // details for the selected slot
        SlotInfo si = sl_slot(g_sl4.mode, g_sl4.cur);
        float dx = vp_x + vp_w * 0.645f, dy = vp_y + vp_h * 0.30f;
        char buf[64];
        snprintf(buf, sizeof(buf), ui_text_raw("SLOT %02d"), g_sl4.cur + 1);
        dl->AddText(serif, 22.0f * scale, ImVec2(dx, dy), IM_COL32(214, 118, 88, static_cast<int>(230.0f * a)), ui_display(buf));
        const char *big = ui_text(si.used ? sl_location_name(si.location) : (g_sl4.save_mode ? "Empty slot" : "No data"));
        dl->AddText(serif, 44.0f * scale, ImVec2(dx + 2.0f * scale, dy + 34.0f * scale), IM_COL32(0, 0, 0, static_cast<int>(210.0f * a)), big);
        dl->AddText(serif, 44.0f * scale, ImVec2(dx, dy + 32.0f * scale), IM_COL32(242, 232, 220, static_cast<int>(250.0f * a)), big);
        if (si.used) {
            uint32_t secs = si.time / 30u;
            const char *labels[3] = {"Difficulty", "Play Time", "Number of Saves"};
            char vals[3][32];
            snprintf(vals[0], sizeof(vals[0]), "%s", ui_text(sl_difficulty_name(si.difficulty)));
            snprintf(vals[1], sizeof(vals[1]), "%02u:%02u:%02u", secs / 3600u, (secs / 60u) % 60u, secs % 60u);
            snprintf(vals[2], sizeof(vals[2]), "%d", si.saves);
            for (int k = 0; k < 3; k++) {
                float ly = dy + (110.0f + 44.0f * static_cast<float>(k)) * scale;
                dl->AddText(serif, 22.0f * scale, ImVec2(dx, ly), IM_COL32(176, 160, 146, static_cast<int>(210.0f * a)), ui_text(labels[k]));
                dl->AddText(serif, 24.0f * scale, ImVec2(dx + vp_w * 0.14f, ly - 1.0f * scale), IM_COL32(236, 226, 214, static_cast<int>(240.0f * a)), vals[k]);
            }
        } else {
            dl->AddText(serif, 22.0f * scale, ImVec2(dx, dy + 110.0f * scale), IM_COL32(176, 160, 146, static_cast<int>(200.0f * a)),
                        ui_text(g_sl4.save_mode ? "Your progress can be recorded here." : "Nothing has been saved here."));
        }
    }

    if (in_yn || in_status) {   // modal: Yes / No question or load progress
        dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(0, 0, 0, 120));
        float cx = vp_x + vp_w * 0.5f, cy = vp_y + vp_h * 0.5f;
        draw_smooth_radial_glow(dl, cx, cy, vp_w * 0.30f, vp_h * 0.16f, 12, 4, 4, 230);
        if (in_yn) {
            const char *q = g_sl4.yn_kind == 0 ? "Overwrite this save?" : g_sl4.yn_kind == 1 ? "Delete this save?" : "Are you sure?";
            draw_tracked_text_centered(dl, serif, 32.0f * scale, cx, cy - 64.0f * scale, 1.5f * scale,
                                       IM_COL32(244, 234, 222, 250), IM_COL32(0, 0, 0, 220), 2.0f * scale, q);
            const char *opt[2] = {"Yes", "No"};
            for (int i = 0; i < 2; i++) {
                float ox = cx + (i == 0 ? -110.0f : 110.0f) * scale, oy = cy + 22.0f * scale;
                float target = (g_sl4.yn == i) ? 1.0f : 0.0f;
                g_sl4.yn_glow[i] += (target - g_sl4.yn_glow[i]) * (target > g_sl4.yn_glow[i] ? glow_in : glow_out);
                float g = clamp_f(g_sl4.yn_glow[i], 0.0f, 1.0f);
                if (g > 0.01f) {
                    draw_smooth_radial_glow(dl, ox, oy, 120.0f * scale, 34.0f * scale, 206, 52, 32, static_cast<int>(190.0f * g * pulse));
                    draw_smooth_radial_glow(dl, ox, oy, 70.0f * scale, 18.0f * scale, 250, 128, 72, static_cast<int>(90.0f * g * pulse));
                }
                float osz = 34.0f * scale;
                draw_tracked_text_centered(dl, serif, osz, ox, oy - osz * 0.52f, 1.0f * scale,
                                           IM_COL32(static_cast<int>(186 + 69 * g), static_cast<int>(177 + 73 * g), static_cast<int>(166 + 78 * g), 250),
                                           IM_COL32(0, 0, 0, 230), 2.0f * scale, opt[i]);
                g_sl4.yn_rects[i] = {(ox - 90.0f * scale) / disp_w, (oy - 30.0f * scale) / disp_h, (ox + 90.0f * scale) / disp_w, (oy + 30.0f * scale) / disp_h};
            }
        } else {
            static const char *const kMsg[7] = {"", "Loading game data...", "Loading complete.", "Saving game data...",
                                                "Save complete.", "Deleting save...", "Save deleted."};
            const char *msg = kMsg[(g_sl4.status >= 1 && g_sl4.status <= 6) ? g_sl4.status : 1];
            draw_tracked_text_centered(dl, serif, 32.0f * scale, cx, cy - 18.0f * scale, 1.5f * scale,
                                       IM_COL32(244, 234, 222, 250), IM_COL32(0, 0, 0, 220), 2.0f * scale, msg);
        }
    }

    if (in_list || in_yn) {   // prompts
        float by = vp_y + vp_h * 0.944f, gap = 30.0f * scale;
        bool kb = rt_get_active_prompt_style() == PROMPT_KEYBOARD;
        float w_nav = measure_arrow_keycap_prompt(sans, serif, scale, "Navigate");
        float w_sel = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CONFIRM, "Select");
        float w_bak = measure_role_prompt(sans, serif, scale, PROMPT_ROLE_CANCEL, "Back");
        float w_del = (in_list && kb) ? measure_keycap_prompt(sans, serif, scale, "DEL", "Delete") + gap : 0.0f;
        float nx = vp_x + (vp_w - (w_nav + gap + w_sel + gap + w_bak + w_del)) * 0.5f;
        draw_arrow_keycap_prompt(dl, sans, serif, nx, by, scale, a, in_yn, "Navigate", &nx);
        nx += gap;
        draw_role_prompt(dl, sans, serif, nx, by, scale, a, PROMPT_ROLE_CONFIRM, "Select", &nx);
        nx += gap;
        draw_role_prompt(dl, sans, serif, nx, by, scale, a, PROMPT_ROLE_CANCEL, "Back", &nx);
        if (w_del > 0.0f) { nx += gap; draw_keycap_prompt(dl, sans, serif, nx, by, scale, a, "DEL", "Delete", nullptr); }
    }
    if (g_sl4.close_ms) {   // SH4 closing its screen: fade the HD screen to black
        float ct = clamp_f(static_cast<float>(SDL_GetTicks() - g_sl4.close_ms) * 0.001f / 0.30f, 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(vp_x, vp_y), ImVec2(vp_x + vp_w, vp_y + vp_h), IM_COL32(0, 0, 0, static_cast<int>(255.0f * ct)));
    }
}
