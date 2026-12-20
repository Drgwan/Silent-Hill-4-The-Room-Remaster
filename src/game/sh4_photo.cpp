// Photo mode (HD pause menu -> Photo Mode).
//
// The game stands still while a free camera flies around the scene; the HUD and subtitles are hidden and
// screenshots are saved as PNG to <game folder>\screenshots. Nothing of it runs unless the player opens it.
//
// How the game is frozen: SH4 runs every gameplay frame through 0x004EF980, which calls its menu dispatcher
// and then the step table 0x0062BD00[frame mode] (mode 0 = play: camera, player, objects, events ...). When
// a message waits for a button (mode 2) SH4 itself runs only 0x004EF640 + 0x004EF660 and the scene keeps
// being drawn with everything standing still. Photo mode does the same, with our camera applied through
// SH4's own view setters (0x0055BE90 view matrix, 0x0055BE50 FOV, 0x0055BDF0) first. Leaving photo mode
// simply lets the normal step table run again: the room / shoulder camera takes over from where it was.
#include "sh4_photo.h"
#include "game_config.h"
#include "definitive_ui.h"
#include "sh4_controls.h"
#include "ui_lang.h"
#include "../runtime/rt.h"

#define NOMINMAX
#include <windows.h>
#include <SDL3/SDL.h>
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

extern "C" void sub_0055BE90(void);   // render view := matrix (cdecl, 1 arg: matrix va)
extern "C" void sub_0055BE50(void);   // projection FOV (cdecl, 1 arg: float bits)
extern "C" void sub_0055BDF0(void);

void dinput_get_left_stick(float *out_x, float *out_y);
void dinput_get_right_stick(float *out_x, float *out_y);
void dx_request_screenshot(const char *path);
ImFont *d3d12_get_sans_font(void);

namespace {

constexpr uint32_t kStateTop  = 0x01236D4Cu;
constexpr uint32_t kFrameMode = 0x00FD5C20u;
constexpr uint32_t kViewMat   = 0x00FD5AC0u;   // camera world matrix used for the render view (rows right/down/fwd/eye)
constexpr uint32_t kFov       = 0x00FD5B80u;   // vertical FOV (radians)
constexpr uint32_t kHenry     = 0x00FD5AF0u;   // Henry's position (x, y, z)
constexpr float kMaxRange = 2600.0f;            // how far the camera may fly from Henry (~26 m)

float g_last_fov = 0.5236f;   // FOV of the last view SH4 applied (the shoulder camera's when it is on)

struct PhotoState {
    bool pending = false, active = false, exiting = false;
    int pending_frame = 0;
    float eye[3] = {}, yaw = 0.0f, pitch = 0.0f, fov = 0.5236f, fov0 = 0.5236f, roll = 0.0f;
    float anchor[3] = {};
    bool hide_help = false;
    bool prev_shot = true, prev_exit = true, prev_help = true, prev_reset = true;
    Uint64 last_ms = 0, toast_ms = 0, start_ms = 0;
    char toast[300] = {};
    float start_eye[3] = {}, start_yaw = 0.0f, start_pitch = 0.0f;
    int shot_hide_frames = 0;
    float mdx = 0.0f, mdy = 0.0f, wheel = 0.0f;
    uint32_t audio_was = 0;
} g_ph;

void build_matrix(float m[16]) {
    const float cp = cosf(g_ph.pitch), sp = sinf(g_ph.pitch);
    const float f[3] = {cp * sinf(g_ph.yaw), sp, cp * cosf(g_ph.yaw)};
    // right = (0,1,0) x fwd ; down = fwd x right  (SH4: Y points down, matrix rows right/down/fwd/eye)
    float r[3] = {f[2], 0.0f, -f[0]};
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl < 1e-5f) { r[0] = 1.0f; r[2] = 0.0f; rl = 1.0f; }
    r[0] /= rl; r[2] /= rl;
    float d[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    if (fabsf(g_ph.roll) > 1e-4f) {   // roll around the view direction
        const float c = cosf(g_ph.roll), s = sinf(g_ph.roll);
        float r2[3], d2[3];
        for (int k = 0; k < 3; k++) { r2[k] = r[k] * c + d[k] * s; d2[k] = d[k] * c - r[k] * s; }
        memcpy(r, r2, sizeof(r)); memcpy(d, d2, sizeof(d));
    }
    const float rows[4][3] = {{r[0], r[1], r[2]}, {d[0], d[1], d[2]}, {f[0], f[1], f[2]}, {g_ph.eye[0], g_ph.eye[1], g_ph.eye[2]}};
    for (int i = 0; i < 4; i++) {
        m[i * 4 + 0] = rows[i][0]; m[i * 4 + 1] = rows[i][1]; m[i * 4 + 2] = rows[i][2];
        m[i * 4 + 3] = i == 3 ? 1.0f : 0.0f;
    }
}

void begin(void) {
    g_ph.active = true;
    g_ph.pending = false;
    g_ph.exiting = false;
    for (int k = 0; k < 3; k++) {
        g_ph.eye[k] = MEMF(kViewMat + 48u + 4u * k);
        g_ph.anchor[k] = MEMF(kHenry + 4u * k);
    }
    const float fx = MEMF(kViewMat + 32u), fy = MEMF(kViewMat + 36u), fz = MEMF(kViewMat + 40u);
    g_ph.yaw = atan2f(fx, fz);
    g_ph.pitch = asinf(std::clamp(fy, -1.0f, 1.0f));
    g_ph.roll = 0.0f;
    g_ph.fov = g_ph.fov0 = std::clamp(g_last_fov, 0.15f, 2.4f);
    if (const char *e = getenv("SH4_PHOTO_EYE")) {   // dev: start the camera at x,y,z,yaw,pitch
        float v[5] = {g_ph.eye[0], g_ph.eye[1], g_ph.eye[2], g_ph.yaw, g_ph.pitch};
        sscanf(e, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
        g_ph.eye[0] = v[0]; g_ph.eye[1] = v[1]; g_ph.eye[2] = v[2]; g_ph.yaw = v[3]; g_ph.pitch = v[4];
    }
    memcpy(g_ph.start_eye, g_ph.eye, sizeof(g_ph.eye));
    g_ph.start_yaw = g_ph.yaw; g_ph.start_pitch = g_ph.pitch;
    g_ph.prev_shot = g_ph.prev_exit = g_ph.prev_help = g_ph.prev_reset = true;   // keys still held from the menu
    g_ph.last_ms = g_ph.start_ms = SDL_GetTicks();
    g_ph.toast[0] = '\0';
    g_ph.mdx = g_ph.mdy = g_ph.wheel = 0.0f;
    dsound_set_world_audio_paused(true);
    rt_log("SH4PHOTO on: eye (%.0f %.0f %.0f) yaw %.2f pitch %.2f fov %.3f", g_ph.eye[0], g_ph.eye[1], g_ph.eye[2], g_ph.yaw,
           g_ph.pitch, g_ph.fov);
}

int g_end_frame = -100000;
void end(void) {
    g_ph.active = false;
    g_end_frame = rt_frame;
    dsound_set_world_audio_paused(false);
    rt_log("SH4PHOTO off");
}

bool down(int sc) { return dinput_key_down(sc); }

void take_shot(void) {
    CreateDirectoryA("screenshots", nullptr);
    char path[260];
    time_t t = time(nullptr);
    struct tm lt;
    localtime_s(&lt, &t);
    static int s_n = 0;
    snprintf(path, sizeof(path), "screenshots\\SH4_%04d%02d%02d_%02d%02d%02d_%d.png", lt.tm_year + 1900, lt.tm_mon + 1,
             lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec, ++s_n % 100);
    dx_request_screenshot(path);
    snprintf(g_ph.toast, sizeof(g_ph.toast), "%s  %s", ui_text_raw("Photo saved:"), path);
    g_ph.toast_ms = SDL_GetTicks();
    rt_log("SH4PHOTO shot -> %s", path);
}

void update_input(void) {
    const Uint64 now = SDL_GetTicks();
    const float dt = std::clamp(static_cast<float>(now - g_ph.last_ms) * 0.001f, 0.0f, 0.1f);
    g_ph.last_ms = now;
    const uint32_t pad = dinput_pad_menu_mask();
    const bool exit_k = down(SDL_SCANCODE_ESCAPE) || down(SDL_SCANCODE_BACKSPACE) || (pad & 32u) || dinput_pad_bind_down(PAD_START);
    const bool shot_k = down(SDL_SCANCODE_F) || down(SDL_SCANCODE_RETURN) || down(SDL_SCANCODE_KP_ENTER) ||
                        rt_mouse_button_down(1) || (pad & 16u);
    const bool help_k = down(SDL_SCANCODE_H) || (pad & 256u);
    const bool reset_k = down(SDL_SCANCODE_R) || dinput_pad_bind_down(PAD_NORTH);
    const bool exit_t = exit_k && !g_ph.prev_exit, shot_t = shot_k && !g_ph.prev_shot;
    const bool help_t = help_k && !g_ph.prev_help, reset_t = reset_k && !g_ph.prev_reset;
    g_ph.prev_exit = exit_k; g_ph.prev_shot = shot_k; g_ph.prev_help = help_k; g_ph.prev_reset = reset_k;
    if (g_ph.exiting) {   // leave once the exit key / button is released, or SH4 would see it and open its pause
        if (!exit_k) end();
        return;
    }
    if (exit_t) { g_ph.exiting = true; return; }
    if (help_t) g_ph.hide_help = !g_ph.hide_help;
    if (reset_t) {
        memcpy(g_ph.eye, g_ph.start_eye, sizeof(g_ph.eye));
        g_ph.yaw = g_ph.start_yaw; g_ph.pitch = g_ph.start_pitch; g_ph.fov = g_ph.fov0; g_ph.roll = 0.0f;
    }
    if (shot_t) { take_shot(); g_ph.shot_hide_frames = 2; }

    // look: mouse + right stick
    float rx = 0.0f, ry = 0.0f;
    dinput_get_right_stick(&rx, &ry);
    const float zoom = g_ph.fov / std::max(g_ph.fov0, 0.1f);   // slower look when zoomed in
    const float sens = 0.0022f * std::clamp(g_sh3_config.mouse_sensitivity, 0.1f, 5.0f) * zoom;
    g_ph.yaw += g_ph.mdx * sens + rx * 2.2f * dt * zoom;
    float py = g_ph.mdy * sens + ry * 1.8f * dt * zoom;
    g_ph.pitch = std::clamp(g_ph.pitch + (g_sh3_config.invert_y ? -py : py), -1.45f, 1.45f);
    g_ph.mdx = g_ph.mdy = 0.0f;
    // zoom: wheel or LT/RT ; roll: Z / C or LB / RB held with the D-pad
    g_ph.fov *= expf(-rt_consume_mouse_wheel() * 0.08f);
    if (dinput_pad_bind_down(PAD_RT)) g_ph.fov *= expf(-1.2f * dt);
    if (dinput_pad_bind_down(PAD_LT)) g_ph.fov *= expf(1.2f * dt);
    g_ph.fov = std::clamp(g_ph.fov, 0.12f, std::max(2.0f, g_ph.fov0));
    if (down(SDL_SCANCODE_Z)) g_ph.roll -= 0.8f * dt;
    if (down(SDL_SCANCODE_C)) g_ph.roll += 0.8f * dt;
    if (down(SDL_SCANCODE_X)) g_ph.roll = 0.0f;
    g_ph.roll = std::clamp(g_ph.roll, -0.8f, 0.8f);

    // move: WASD + Q/E (down/up) + left stick, LB/RB down/up; Shift fast, Ctrl slow
    float lx = 0.0f, ly = 0.0f;
    dinput_get_left_stick(&lx, &ly);
    float mf = -ly, ms = lx, mu = 0.0f;
    if (down(SDL_SCANCODE_W)) mf += 1.0f;
    if (down(SDL_SCANCODE_S)) mf -= 1.0f;
    if (down(SDL_SCANCODE_D)) ms += 1.0f;
    if (down(SDL_SCANCODE_A)) ms -= 1.0f;
    if (down(SDL_SCANCODE_E) || down(SDL_SCANCODE_SPACE) || (pad & 128u)) mu += 1.0f;
    if (down(SDL_SCANCODE_Q) || (pad & 64u)) mu -= 1.0f;
    float speed = 380.0f;
    if (down(SDL_SCANCODE_LSHIFT) || down(SDL_SCANCODE_RSHIFT) || dinput_pad_bind_down(PAD_L3)) speed *= 3.0f;
    if (down(SDL_SCANCODE_LCTRL) || down(SDL_SCANCODE_RCTRL)) speed *= 0.3f;
    const float cp = cosf(g_ph.pitch), sp = sinf(g_ph.pitch);
    const float f[3] = {cp * sinf(g_ph.yaw), sp, cp * cosf(g_ph.yaw)};
    const float r[3] = {cosf(g_ph.yaw), 0.0f, -sinf(g_ph.yaw)};
    for (int k = 0; k < 3; k++) g_ph.eye[k] += (f[k] * mf + r[k] * ms) * speed * dt;
    g_ph.eye[1] -= mu * speed * dt;   // Y points down
    // stay near Henry (the rest of the world isn't loaded)
    float d[3] = {g_ph.eye[0] - g_ph.anchor[0], g_ph.eye[1] - g_ph.anchor[1], g_ph.eye[2] - g_ph.anchor[2]};
    float dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (dl > kMaxRange && !getenv("SH4_PHOTO_EYE")) for (int k = 0; k < 3; k++) g_ph.eye[k] = g_ph.anchor[k] + d[k] * (kMaxRange / dl);
}

// dev: SH4_PHOTO_TEST="secs[,dx,dz,dyaw]" opens photo mode N s after the player first has control, moves
// the camera by (dx, dz) along its right / forward axes and turns it, takes a photo 1 s later and leaves 2 s after.
void dev_test(void) {
    static int stage = -1;
    static float a[4] = {};
    static Uint64 t_ctrl = 0, t_on = 0;
    if (stage == -1) {
        stage = -2;
        if (const char *e = getenv("SH4_PHOTO_TEST")) {
            a[0] = 6.0f;
            sscanf(e, "%f,%f,%f,%f", &a[0], &a[1], &a[2], &a[3]);
            stage = 0;
        }
    }
    if (stage < 0) return;
    const Uint64 now = SDL_GetTicks();
    if (stage == 0) {
        if (sh4_player_control_active()) { if (!t_ctrl) t_ctrl = now; }
        if (t_ctrl && now - t_ctrl > static_cast<Uint64>(a[0] * 1000.0f)) { sh4_photo_request(); stage = 1; }
    } else if (stage == 1 && g_ph.active) {
        t_on = now;
        const float cy = cosf(g_ph.yaw), sy = sinf(g_ph.yaw);
        g_ph.eye[0] += cy * a[1] + sy * a[2];
        g_ph.eye[2] += -sy * a[1] + cy * a[2];
        g_ph.yaw += a[3];
        stage = 2;
    } else if (stage == 2 && now - t_on > 1500u) {
        take_shot();
        stage = 3;
    } else if (stage == 3 && now - t_on > 4000u) {
        if (g_ph.active) end();
        stage = 4;
    }
}

// dev: SH4_PHOTO_STEPSETS="a,b,c;d,e" = step functions (hex) to run per photo session (finding draw vs logic)
uint32_t g_steps[32] = {};
int g_nsteps = 0;
char g_sets[1024] = {};
int g_set_idx = -1;
void load_set(int k) {
    g_nsteps = 0;
    const char *p = g_sets;
    for (int i = 0; i < k && p; i++) { p = strchr(p, ';'); if (p) p++; }
    if (!p) return;
    while (*p && *p != ';' && g_nsteps < 32) {
        g_steps[g_nsteps++] = static_cast<uint32_t>(strtoul(p, nullptr, 16));
        while (*p && *p != ',' && *p != ';') p++;
        if (*p == ',') p++;
    }
    rt_log("SH4PHOTO dev step set %d: %d steps", k, g_nsteps);
}
void run_steps(void) {
    if (g_set_idx >= 0) {
        for (int i = 0; i < g_nsteps; i++) {
            recomp_func_t fn = recomp_lookup(g_steps[i]);
            if (!fn) continue;
            g_esp -= 4u; MEM32(g_esp) = 0u;
            fn();
        }
        return;
    }
    // SH4's normal-play steps (table 0x0062BC78) that only draw, in their order. Left out: the room camera
    // 0x004EF7C0 (ours instead), the player / input steps 0x004EF870 / 0x004EF880 and 0x004F81B0. Measured in
    // hidden runs: with this set the room, Henry and the monsters are drawn and two frames 1 s apart are
    // identical (film grain off).
    static const uint32_t kDrawSteps[] = {0x004F0990u, 0x004EF640u, 0x004EF660u, 0x004EF670u, 0x004EF900u, 0x004EF6D0u,
                                          0x004EF6F0u, 0x0052AF60u, 0x004EF760u, 0x004F09E0u, 0x004EF940u};
    for (uint32_t va : kDrawSteps) {
        recomp_func_t fn = recomp_lookup(va);
        if (!fn) continue;
        g_esp -= 4u; MEM32(g_esp) = 0u;
        fn();
    }
}

void dev_sets(void) {
    static int stage = -1;
    static Uint64 t0 = 0, t_ctrl = 0;
    static int k = 0;
    if (stage == -1) {
        stage = -2;
        if (const char *e = getenv("SH4_PHOTO_STEPSETS")) { snprintf(g_sets, sizeof(g_sets), "%s", e); stage = 0; }
    }
    if (stage < 0) return;
    const Uint64 now = SDL_GetTicks();
    if (stage == 0) {
        if (sh4_player_control_active() && !t_ctrl) t_ctrl = now;
        if (t_ctrl && now - t_ctrl > 5000u) { g_set_idx = k; load_set(k); sh4_photo_request(); stage = 1; t0 = now; }
    } else if (stage == 1 && g_ph.active && now - t0 > 1500u) {
        char p[64]; CreateDirectoryA("screenshots", nullptr);
        snprintf(p, sizeof(p), "screenshots\\set%d_a.png", k); dx_request_screenshot(p); stage = 2; t0 = now;
    } else if (stage == 2 && now - t0 > 1000u) {
        char p[64]; snprintf(p, sizeof(p), "screenshots\\set%d_b.png", k); dx_request_screenshot(p); stage = 3; t0 = now;
    } else if (stage == 3 && now - t0 > 500u) {
        if (g_ph.active) end();
        stage = 4; t0 = now;
    } else if (stage == 4 && now - t0 > 2500u) {
        k++;
        const char *p = g_sets; for (int i = 0; i < k && p; i++) { p = strchr(p, ';'); if (p) p++; }
        if (!p || !*p) { stage = 5; g_set_idx = -1; return; }
        g_set_idx = k; load_set(k); sh4_photo_request(); stage = 1; t0 = now;
    }
}

}  // namespace

void sh4_photo_request(void) {
    g_ph.pending = true;
    g_ph.pending_frame = rt_frame;
}

bool sh4_photo_active(void) { return g_ph.active; }
void sh4_photo_note_fov(float fov) { if (!g_ph.active && sh4_player_control_active()) g_last_fov = fov; }

void sh4_photo_mouse(float dx, float dy) { g_ph.mdx += dx; g_ph.mdy += dy; }

bool sh4_photo_frame_step(void) {
    dev_test();
    dev_sets();
    if (g_ph.pending) {
        if (rt_frame - g_ph.pending_frame > 600) g_ph.pending = false;   // never got back to normal play: give up
        else if (MEM32(kStateTop) == 6u && MEM32(kFrameMode) == 0u && sh4_player_control_active()) begin();
    }
    if (!g_ph.active) return false;
    if (MEM32(kStateTop) != 6u) { end(); return false; }   // game over / title: never stay in photo mode
    update_input();
    if (!g_ph.active) return false;
    if (getenv("SH4_LOG_PHOTO") && rt_frame % 15 == 0)
        rt_log("SH4PHOTO f=%d eye (%.0f %.0f %.0f) yaw %.3f pitch %.3f fov %.3f roll %.2f", rt_frame, g_ph.eye[0], g_ph.eye[1], g_ph.eye[2],
               g_ph.yaw, g_ph.pitch, g_ph.fov, g_ph.roll);
    float m[16];
    build_matrix(m);
    for (int i = 0; i < 16; i++) MEMF(kViewMat + 4u * i) = m[i];
    // SH4's own render-view setters, like the room camera step 0x004EF7C0 does
    g_esp -= 4u; MEM32(g_esp) = kViewMat; g_esp -= 4u; MEM32(g_esp) = 0u; sub_0055BE90(); g_esp += 4u;
    uint32_t fb; memcpy(&fb, &g_ph.fov, 4);
    g_esp -= 4u; MEM32(g_esp) = fb; g_esp -= 4u; MEM32(g_esp) = 0u; sub_0055BE50(); g_esp += 4u;
    g_esp -= 4u; MEM32(g_esp) = 0u; sub_0055BDF0();
    run_steps();
    return true;
}

bool sh4_photo_hides_hud(void) { return g_ph.active; }
int sh4_photo_frames_since_end(void) { return rt_frame - g_end_frame; }

void sh4_photo_render_ui(float vp_x, float vp_y, float vp_w, float vp_h) {
    if (!g_ph.active || g_ph.exiting) return;
    if (g_ph.shot_hide_frames > 0) { g_ph.shot_hide_frames--; return; }   // (the photo is taken before the UI anyway)
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    ImFont *font = d3d12_get_sans_font();
    if (!font) font = ImGui::GetFont();
    const float s = std::clamp(vp_h / 1080.0f, 0.6f, 2.4f);
    const Uint64 now = SDL_GetTicks();
    const float fade_in = std::clamp(static_cast<float>(now - g_ph.start_ms) / 300.0f, 0.0f, 1.0f);
    const float fs = 22.0f * s;
    auto text = [&](float x, float y, ImU32 col, const char *t) {
        dl->AddText(font, fs, ImVec2(x + 1.5f * s, y + 1.5f * s), IM_COL32(0, 0, 0, static_cast<int>(200 * fade_in)), t);
        dl->AddText(font, fs, ImVec2(x, y), col, t);
    };
    const int a = static_cast<int>(235.0f * fade_in);
    if (!g_ph.hide_help) {
        static const char *kLines[] = {
            "PHOTO MODE",
            "Look: mouse / right stick",
            "Move: W A S D / left stick",
            "Down / up: Q E / LB RB",
            "Faster: Shift   Slower: Ctrl",
            "Zoom: mouse wheel / LT RT",
            "Tilt: Z C   Level: X",
            "Reset camera: R / Y button",
            "Take photo: F or left click / A button",
            "Hide help: H / X button",
            "Back to the game: Esc / B button",
        };
        const int n = static_cast<int>(sizeof(kLines) / sizeof(kLines[0]));
        float w = 0.0f;
        for (const char *l : kLines) w = std::max(w, font->CalcTextSizeA(fs, 1e9f, 0.0f, ui_text(l)).x);
        const float lh = fs * 1.32f, pad = 16.0f * s;
        const float x0 = vp_x + 36.0f * s, y0 = vp_y + vp_h - 36.0f * s - n * lh - 2 * pad;
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w + 2 * pad, y0 + n * lh + 2 * pad), IM_COL32(6, 4, 4, static_cast<int>(150 * fade_in)), 6.0f * s);
        for (int i = 0; i < n; i++)
            text(x0 + pad, y0 + pad + i * lh, i == 0 ? IM_COL32(214, 70, 52, a) : IM_COL32(226, 219, 208, a), ui_text(kLines[i]));
    }
    if (g_ph.toast[0] && now - g_ph.toast_ms < 3000u) {
        const float t = static_cast<float>(now - g_ph.toast_ms) / 3000.0f;
        const int ta = static_cast<int>(235.0f * std::clamp((1.0f - t) * 4.0f, 0.0f, 1.0f));
        const char *msg = ui_display(g_ph.toast);
        const float tw = font->CalcTextSizeA(fs, 1e9f, 0.0f, msg).x;
        const float x = vp_x + vp_w - tw - 40.0f * s, y = vp_y + 36.0f * s;
        dl->AddRectFilled(ImVec2(x - 14 * s, y - 10 * s), ImVec2(x + tw + 14 * s, y + fs + 10 * s), IM_COL32(6, 4, 4, ta * 150 / 235), 6.0f * s);
        dl->AddText(font, fs, ImVec2(x, y), IM_COL32(236, 230, 220, ta), msg);
    }
}
