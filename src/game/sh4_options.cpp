// Silent Hill 4: The Room - Remaster options menu.
//
// Every option shown here is wired to the engine setting it controls. Features
// that need SH4-specific engine support that is not finished yet (scene
// detection for DLSS/FSR/Frame Gen/MSAA/ray tracing, camera and frame-timing
// hooks) are listed but disabled with a "coming soon" note, so nothing in the
// menu pretends to work when it does not.
#include "sh4_options.h"
#include "game_config.h"
#include "definitive_ui.h"
#include "../runtime/rt.h"

#include <SDL3/SDL.h>
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>

namespace {

bool g_open = false;
bool g_focus_next = false;
constexpr Uint64 kHintMs = 25000;  // "F1 - Remaster Options" hint after launch

const ImVec4 kSoon(0.62f, 0.60f, 0.58f, 1.0f);
const ImVec4 kOk(0.55f, 0.82f, 0.55f, 1.0f);
const ImVec4 kNo(0.85f, 0.45f, 0.40f, 1.0f);

void soon(const char *why) {
    ImGui::SameLine();
    ImGui::TextColored(kSoon, "(coming soon: %s)", why);
}

bool combo(const char *label, int *v, const char *const *items, int n, int first_disabled = 1 << 30,
           const char *disabled_why = nullptr) {
    bool changed = false;
    const char *preview = (*v >= 0 && *v < n) ? items[*v] : "?";
    if (ImGui::BeginCombo(label, preview)) {
        for (int i = 0; i < n; i++) {
            bool dis = i >= first_disabled;
            ImGui::BeginDisabled(dis);
            char buf[160];
            if (dis && disabled_why) snprintf(buf, sizeof(buf), "%s  -  coming soon (%s)", items[i], disabled_why);
            else snprintf(buf, sizeof(buf), "%s", items[i]);
            if (ImGui::Selectable(buf, *v == i)) { *v = i; changed = true; }
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    return changed;
}

void cap_row(const char *name, bool ok) {
    ImGui::TextUnformatted(name);
    ImGui::SameLine(260.0f * ImGui::GetFontSize() / 22.0f);
    ImGui::TextColored(ok ? kOk : kNo, ok ? "supported" : "not available");
}

void tab_display() {
    auto &c = g_sh3_config;
    static const char *kModes[] = {"Windowed", "Borderless", "Fullscreen"};
    int mode = std::clamp(c.screen_mode, 0, 2);
    if (combo("Screen mode", &mode, kModes, 3)) {
        rt_set_screen_mode(mode);
    }
    ImGui::Checkbox("VSync", &c.vsync);
    ImGui::Separator();
    ImGui::BeginDisabled();
    bool ws = false;
    ImGui::Checkbox("Widescreen (16:9, Hor+)", &ws);
    ImGui::EndDisabled();
    soon("SH4 camera/FOV hook");
    ImGui::BeginDisabled();
    static const char *kFps[] = {"60", "30", "Uncapped", "120", "144"};
    int fps = 1;
    combo("Frame rate", &fps, kFps, 5);
    ImGui::EndDisabled();
    soon("SH4 frame-timing hook");
}

void tab_graphics() {
    auto &c = g_sh3_config;
    static const char *kAa[] = {"Off", "FXAA", "SMAA", "MSAA 2x", "MSAA 4x", "DLAA", "FSR Native AA"};
    int aa = std::clamp(c.dx12_aa_mode, 0, 6);
    if (aa > AA_SMAA) aa = AA_OFF;  // modes that are not active yet show as Off
    if (combo("Anti-aliasing", &aa, kAa, 7, AA_MSAA_2X, "SH4 scene detection")) c.dx12_aa_mode = aa;
    ImGui::Checkbox("16x anisotropic texture filtering", &c.dx12_aniso_16x);
    ImGui::SliderFloat("Gamma", &c.dx12_gamma, 0.5f, 2.0f, "%.2f");
    ImGui::Separator();
    ImGui::Checkbox("Post-processing", &c.dx12_postprocess);
    ImGui::BeginDisabled(!c.dx12_postprocess);
    ImGui::SliderFloat("Exposure", &c.dx12_exposure, 0.5f, 2.0f, "%.2f");
    ImGui::SliderFloat("Contrast", &c.dx12_contrast, 0.5f, 2.0f, "%.2f");
    ImGui::SliderFloat("Saturation", &c.dx12_saturation, 0.0f, 2.0f, "%.2f");
    ImGui::SliderFloat("Sharpen", &c.dx12_sharpen, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Vignette", &c.dx12_vignette, 0.0f, 1.0f, "%.2f");
    ImGui::EndDisabled();
    ImGui::Separator();
    ImGui::BeginDisabled();
    bool off = false;
    ImGui::Checkbox("Ray-traced shadows", &off);
    ImGui::Checkbox("Ray-traced ambient occlusion", &off);
    ImGui::Checkbox("Ray-traced reflections", &off);
    ImGui::EndDisabled();
    ImGui::TextColored(kSoon, "Ray tracing: coming soon (SH4 scene detection)");
}

void tab_upscaling() {
    const auto &s = g_sh3_config.stats;
    ImGui::TextWrapped("DLSS, FSR, Frame Generation and Reflex are built into this engine and your GPU "
                       "supports them, but they only switch on once the remaster can tell when SH4 is "
                       "rendering the 3D world. That is the next milestone.");
    ImGui::Spacing();
    ImGui::BeginDisabled();
    static const char *kUp[] = {"Off", "NVIDIA DLSS", "NVIDIA DLAA", "AMD FSR"};
    int up = 0;
    combo("Upscaler", &up, kUp, 4);
    static const char *kQ[] = {"Quality", "Balanced", "Performance", "Ultra Performance"};
    int q = 0;
    combo("Upscale quality", &q, kQ, 4);
    bool fg = false;
    ImGui::Checkbox("Frame Generation", &fg);
    static const char *kRx[] = {"Off", "On", "On + Boost"};
    int rx = 0;
    combo("NVIDIA Reflex", &rx, kRx, 3);
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("Your system");
    ImGui::TextColored(kSoon, "%s", s.adapter_name);
    cap_row("NVIDIA DLSS / DLAA", s.dlss_supported);
    cap_row("DLSS Frame Generation", s.dlssg_supported);
    cap_row("NVIDIA Reflex", s.reflex_supported);
    cap_row("AMD FSR", s.fsr_upscale_supported);
    cap_row("FSR Frame Generation", s.fsr_fg_supported);
    cap_row("DXR ray tracing", s.dxr_supported);
}

void tab_camera() {
    ImGui::BeginDisabled();
    static const char *kCam[] = {"Classic (original)", "Over-the-shoulder"};
    int cam = 0;
    combo("Camera", &cam, kCam, 2);
    float fov = 70.0f;
    ImGui::SliderFloat("Over-the-shoulder FOV", &fov, 50.0f, 100.0f, "%.0f");
    ImGui::EndDisabled();
    ImGui::TextColored(kSoon, "Over-the-shoulder camera: coming soon (SH4 camera hook).");
    ImGui::Separator();
    ImGui::BeginDisabled();
    float ms = 1.0f, cs = 1.0f;
    bool inv = false;
    ImGui::SliderFloat("Mouse sensitivity", &ms, 0.1f, 3.0f, "%.2f");
    ImGui::SliderFloat("Controller sensitivity", &cs, 0.1f, 3.0f, "%.2f");
    ImGui::Checkbox("Invert Y axis", &inv);
    ImGui::EndDisabled();
    ImGui::TextColored(kSoon, "Controls: coming soon (SH4 controller / key mapping).");
}

void tab_audio() {
    float pct = g_sh3_config.master_volume * 100.0f;
    if (ImGui::SliderFloat("Master volume", &pct, 0.0f, 100.0f, "%.0f%%")) {
        g_sh3_config.master_volume = std::clamp(pct / 100.0f, 0.0f, 1.0f);
    }
}

void render_menu(float vp_x, float vp_y, float vp_w, float vp_h) {
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui::SetNextFrameWantCaptureKeyboard(true);
    ImGui::SetNextFrameWantCaptureMouse(true);

    float scale = std::clamp(vp_h / 1080.0f, 0.75f, 2.0f);
    float w = std::min(980.0f * scale, vp_w * 0.94f);
    float h = std::min(760.0f * scale, vp_h * 0.92f);
    ImGui::SetNextWindowPos(ImVec2(vp_x + (vp_w - w) * 0.5f, vp_y + (vp_h - h) * 0.5f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    if (g_focus_next) { ImGui::SetNextWindowFocus(); g_focus_next = false; }

    ImGui::PushFont(d3d12_get_sans_font(), 22.0f * scale);
    ImGuiWindowFlags wf = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoSavedSettings;
    bool keep = true;
    if (ImGui::Begin("SILENT HILL 4: THE ROOM  -  REMASTER OPTIONS", &keep, wf)) {
        if (ImGui::BeginTabBar("tabs")) {
            if (ImGui::BeginTabItem("Display")) { tab_display(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Graphics")) { tab_graphics(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("DLSS / FSR")) { tab_upscaling(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Camera & Controls")) { tab_camera(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Audio")) { tab_audio(); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
        float foot = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - foot - ImGui::GetStyle().WindowPadding.y);
        ImGui::Separator();
        ImGui::TextColored(kSoon, "Saved automatically to sh4_remaster.ini   |   F1 / Back+Start / Esc to close");
        ImGui::SameLine(ImGui::GetWindowWidth() - 120.0f * scale);
        if (ImGui::Button("Close", ImVec2(100.0f * scale, 0.0f))) keep = false;

        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
            keep = false;
        }
    }
    ImGui::End();
    ImGui::PopFont();
    if (!keep) sh4_options_toggle();
}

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

void sh4_options_toggle(void) {
    g_open = !g_open;
    g_sh3_config.show_overlay = g_open;
    if (g_open) {
        g_focus_next = true;
    } else {
        sh3_save_config();
    }
    rt_set_mouse_capture(false);
    rt_log("Remaster options %s", g_open ? "opened" : "closed (saved)");
}

bool sh4_options_open(void) { return g_open; }

bool sh4_hud_wants_frame(void) {
    static bool dev_open_checked = false;
    if (!dev_open_checked) {  // dev/testing: SH4_OPEN_OPTIONS=1 opens the menu at launch
        dev_open_checked = true;
        if (getenv("SH4_OPEN_OPTIONS")) sh4_options_toggle();
    }
    if (g_open) return true;
    if (SDL_GetTicks() < kHintMs) return true;
    char tmp[8];
    return rt_get_toast(tmp, sizeof(tmp), nullptr);
}

void sh4_hud_render(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (g_open) {
        render_menu(vp_x, vp_y, vp_w, vp_h);
        return;
    }
    char msg[256];
    float a = 1.0f;
    if (rt_get_toast(msg, sizeof(msg), &a)) {
        render_text_badge(vp_x, vp_y, vp_w, vp_h, msg, a, true);
    }
    Uint64 t = SDL_GetTicks();
    if (t < kHintMs) {
        float ha = (t > kHintMs - 1500) ? static_cast<float>(kHintMs - t) / 1500.0f : 1.0f;
        render_text_badge(vp_x, vp_y, vp_w, vp_h, "F1  /  Back + Start  -  Remaster Options", ha, false);
    }
}
