// Silent Hill 4: The Room - modern mouse & keyboard controls.
//
// Mouse turning is applied inside SH4's own turn steps (0x00534590 / 0x00534620 / 0x0052D710, wrapped
// in sh4_game.cpp), right before SH4 adds the keyboard/pad turn to the player yaw [player+0x84]. That
// gives zero-latency turning and means the mouse only turns Henry while SH4 itself accepts turning
// (never in cutscenes, menus or scripted moves).
//
// First person (Room 302, world 1): SH4 builds the view (0x005007B0) from the player rotation, pitch
// [player+0x80] / yaw [player+0x84]; the mouse adds to both (view pitch clamped to +-1.0 rad).
//
// Modern key layout (gameplay only): A/D strafe (SH4 Q/E), Q/E turn (SH4 A/D), LMB = Action/attack
// (Space), RMB = ready weapon (B). Classic keeps SH4's layout.
#include "sh4_controls.h"
#include "sh4_inventory.h"
#include "game_config.h"
#include "definitive_ui.h"
#include "sh4_options.h"
#include "sh4_photo.h"
#include "../runtime/rt.h"

void dinput_get_right_stick(float *out_x, float *out_y);

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint32_t kWorld        = 0x00FD5A90u;   // 1 = Room 302 (first person)
constexpr uint32_t kStateTop     = 0x01236D4Cu;   // 6 = in game
constexpr uint32_t kPlayerPtr    = 0x00FD5BA0u;
constexpr uint32_t kAbsTurnFlag  = 0x00FD5BA4u;   // nonzero: turn input is an absolute heading
constexpr uint32_t kViewPitch    = 0x01083510u;   // first-person view pitch (+ = look up)
constexpr float kPitchMin = -1.0f, kPitchMax = 1.0f;
constexpr float kRadPerCount = 0.0022f;          // at sensitivity 1.0

float s_yaw = 0.0f, s_pitch = 0.0f;             // pending mouse turn (radians)
float s_fp_pitch = 0.0f;                       // pending first-person look pitch
float s_ots_dyaw = 0.0f, s_ots_dpitch = 0.0f;   // pending OTS camera rotation
int s_tp_ctrl_frame = -100;                      // last frame a third-person turn step ran
int s_any_ctrl_frame = -100;                     // last frame any player control step ran (1P or 3P)
bool s_fp_pitch_by_mouse = false;                // the first-person pitch was moved by our mouse look
bool s_captured = false;
bool s_kb_move = false;          // OTS: a WASD key is held
bool s_pose_held = false;        // weapon readied (RMB / Pose key)
float s_kb_move_angle = 0.0f;    // OTS: input angle relative to the camera (0 = forward, +pi/2 = right)

struct TestMouse { float t0, dur, dxps, dyps; };
TestMouse s_test[8];
int s_test_n = -1;

void load_test_mouse(void) {
    s_test_n = 0;
    const char *e = getenv("SH4_TEST_MOUSE");   // dev: "t0:dur:dx_per_s:dy_per_s;..." (SDL seconds)
    if (!e) return;
    while (*e && s_test_n < 8) {
        TestMouse t{};
        if (sscanf(e, "%f:%f:%f:%f", &t.t0, &t.dur, &t.dxps, &t.dyps) == 4) s_test[s_test_n++] = t;
        const char *n = strchr(e, ';');
        if (!n) break;
        e = n + 1;
    }
}

}  // namespace
void sh4_test_mouse_add_now(float dur, float dxps, float dyps) {   // dev: SH4_KEYFILE "mouse" lines
    if (s_test_n < 0) load_test_mouse();
    TestMouse t{static_cast<float>(SDL_GetTicks()) * 0.001f, dur, dxps, dyps};
    if (s_test_n < 8) s_test[s_test_n++] = t;
    else {
        static int ring = 0;
        s_test[ring] = t;
        ring = (ring + 1) % 8;
    }
}
namespace {
bool menus_open(void) {
    return sh4_options_open() || modern_pause_menu_active() || modern_title_active() ||
           modern_boot_splash_active();
}

}  // namespace

bool sh4_modern_mkb(void) { return g_sh3_config.sh4_modern_mkb; }

bool sh4_first_person(void) { return MEM32(kWorld) == 1u; }

bool sh4_player_control_active(void) {
    if (MEM32(kStateTop) != 6u || menus_open()) return false;
    // First person: only while SH4's player control step actually runs (not in the hole crawl,
    // scripted turns or events, where mouse look would fight the game's own camera).
    if (sh4_first_person()) return MEM32(kWorld) == 1u && MEM32(0x00FD5AA0u) == 0u && rt_frame - s_any_ctrl_frame <= 3;
    return rt_frame - s_tp_ctrl_frame <= 3;
}

void sh4_controls_note_ctrl(void) { s_any_ctrl_frame = rt_frame; }

// Frame generation only in real gameplay: the player control step ran within the last few frames, in game,
// no menu. Cutscenes, FMVs, text boxes, memo/item/map screens stop the control step, and generated frames
// smear text there. Toggling DLSS-G rapidly can hang the GPU (a PC froze while it flipped every few
// frames as the control step dropped out briefly during interactions), so switches need steady states:
// on after 1.5 s of continuous gameplay, off after 0.25 s without control, at most one switch per 3 s.
bool sh4_fg_gameplay_now(void) {
    static bool s_ok = false;
    static Uint64 s_since = 0, s_last_switch = 0;
    static bool s_prev_now = false;
    const Uint64 t = SDL_GetTicks();
    const bool focused = rt_window_focused() || getenv("SH4_RUN_UNFOCUSED") != nullptr;
    const bool now = focused && MEM32(kStateTop) == 6u && !menus_open() && rt_frame - s_any_ctrl_frame <= 3;
    if (now != s_prev_now) { s_prev_now = now; s_since = t; }
    const Uint64 steady = t - s_since;
    const bool may_switch = t - s_last_switch >= 3000u || s_last_switch == 0u;
    bool want = s_ok;
    if (!s_ok && now && steady >= 1500u && may_switch) want = true;
    if (s_ok && !now && steady >= 250u && may_switch) want = false;
    if (s_ok && !focused) want = false;   // alt-tab: off right away, never wait out the 3 s rule
    if (want != s_ok) {
        s_ok = want;
        s_last_switch = t;
        rt_log("SH4FG f=%d gameplay=%d (state %u)", rt_frame, s_ok ? 1 : 0, MEM32(kStateTop));
    }
    return s_ok;
}

void sh4_controls_note_tp_turn(void) {
    // Called right before SH4 adds this frame's key/stick turn to the player yaw [player+0x84].
    // First person builds its camera from the same rotation: pitch [player+0x80], yaw [player+0x84].
    if (!sh4_first_person()) { s_tp_ctrl_frame = rt_frame; s_yaw = 0.0f; }
    uint32_t p = MEM32(kPlayerPtr);
    if (!p || !sh4_modern_mkb() || MEM32(kAbsTurnFlag) != 0u) { s_yaw = s_fp_pitch = 0.0f; return; }
    MEMF(p + 0x84u) += s_yaw;
    s_yaw = 0.0f;
    if (sh4_first_person() && s_fp_pitch != 0.0f) {
        // The view pitch (0x01083510) accumulates this; clamp against it so the look stops at
        // a comfortable up/down limit instead of flipping over.
        // +0x80 is a per-frame step SH4 adds to the camera; a step still waiting from an earlier call
        // counts too, or fast flicks stacked past straight down and flipped the camera (W/S reversed).
        float cur = MEMF(kViewPitch) + MEMF(p + 0x80u);
        float want = std::clamp(cur + s_fp_pitch, kPitchMin, kPitchMax);
        MEMF(p + 0x80u) += want - cur;
        if (want != cur) s_fp_pitch_by_mouse = true;
    }
    s_fp_pitch = 0.0f;
}

static float fp_wrap(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

// First person: SH4 builds the view from Henry's rotation (pitch +0x80, yaw +0x84, roll +0x88) but walks
// along the yaw alone. A pitch past straight up/down shows the same picture as (yaw + 180, pitch mirrored,
// roll + 180) - so W/S walked backwards while the view looked normal, until a scripted look (which steers
// from the camera's angles, 0x01083510/14) happened to flip it back. Keep the rotation in the canonical
// range; the picture does not change.
static int s_rear_key_frame = -1000;   // last frame Look Behind (SH4's rear camera) was held

static void fp_rotation_guard(void) {
    if (MEM32(kWorld) != 1u) return;
    const uint32_t p = MEM32(kPlayerPtr);
    if (!p) return;
    static int s_test = -1;          // dev: SH4_TEST_BODY_PITCH=<rad> tips the camera once, 3 s into control
    static float s_test_val = 0.0f;
    static Uint64 s_test_at = 0;
    if (s_test < 0) {
        const char *e = getenv("SH4_TEST_BODY_PITCH");
        s_test = e ? 1 : 0;
        if (e) s_test_val = static_cast<float>(atof(e));
    }
    if (s_test == 1 && sh4_player_control_active()) {
        if (!s_test_at) s_test_at = SDL_GetTicks() + 3000u;
        else if (SDL_GetTicks() >= s_test_at) {
            MEMF(p + 0x80u) = s_test_val;
            rt_log("SH4FP test camera pitch step %.3f (view yaw %.3f body yaw %.3f)", s_test_val, MEMF(0x01083514u), MEMF(p + 0x84u));
            s_test = 0;
        }
    }
    // Only while the player walks around: no scripted look (0x010834C0), no Look Behind, no event.
    static int s_bad = 0;
    if (getenv("SH4_NO_FPGUARD") || !sh4_player_control_active() || MEM32(0x010834C0u) != 0u ||
        rt_frame - s_rear_key_frame < 30) { s_bad = 0; return; }
    constexpr float kPi = 3.14159265f;
    const float by = MEMF(p + 0x84u), vy = MEMF(0x01083514u);
    const float d = fp_wrap(vy - by);
    if (fabsf(d) < 0.5f * kPi + 0.35f) { s_bad = 0; return; }
    if (++s_bad < 6) return;          // a few frames, so a one-frame camera hiccup never triggers it
    s_bad = 0;
    // Face the body where the camera looks. The camera follows the change of yaw (+0x84 minus the
    // previous-frame copy +0x94), so shift both: the picture stays exactly as it is.
    MEMF(p + 0x84u) = fp_wrap(by + d);
    MEMF(p + 0x94u) = fp_wrap(MEMF(p + 0x94u) + d);
    rt_log("SH4FP body faced back to the camera: yaw %.3f -> %.3f (W/S were walking backwards)", by, fp_wrap(by + d));
}

void sh4_controls_frame(void) {
    fp_rotation_guard();
    sh4_ots_frame_end();
    // Alt-tab in gameplay: open the pause menu (the game no longer stops itself when unfocused).
    {
        static bool s_was_focused = true;
        static const bool run_unfocused = getenv("SH4_RUN_UNFOCUSED") != nullptr;   // dev/testing
        const bool focused = rt_window_focused();
        if (s_was_focused && !focused && !run_unfocused && MEM32(kStateTop) == 6u && !menus_open() &&
            rt_frame - s_any_ctrl_frame <= 3) {
            rt_log("SH4 focus lost in gameplay: opening the pause menu");
            sh4_ui_tap_key(0x01u);   // Escape
        }
        s_was_focused = focused;
    }
    if (s_test_n < 0) load_test_mouse();
    if (sh4_photo_active()) {   // photo mode: the mouse flies its camera
        rt_set_mouse_capture(true);
        float pdx = 0.0f, pdy = 0.0f;
        rt_consume_mouse_delta(&pdx, &pdy);
        if (!getenv("SH3_KEYS")) sh4_photo_mouse(pdx, pdy);
        return;
    }
    // The shoulder camera stays on through attacks (the control step pauses during a swing): keep the
    // mouse captured and turning there too - releasing it showed the cursor and dropped clicks mid-combo.
    bool active = sh4_modern_mkb() && (sh4_player_control_active() || sh4_ots_active());

    bool want_capture = active && s_test_n == 0;
    // Every frame (cheap when nothing changed): re-captures after a menu, alt-tab or click-in.
    rt_set_mouse_capture(want_capture);
    s_captured = want_capture && rt_is_mouse_captured();
    float dx = 0.0f, dy = 0.0f;
    rt_consume_mouse_delta(&dx, &dy);
    static const bool scripted = getenv("SH3_KEYS") != nullptr;   // scripted runs ignore the real mouse
    if (scripted) dx = dy = 0.0f;
    if (s_test_n > 0) {   // synthetic mouse for scripted tests
        float t = static_cast<float>(SDL_GetTicks()) * 0.001f;
        float frame_dt = 1.0f / static_cast<float>(std::max<uint32_t>(static_cast<uint32_t>(MEM32(0x005D5248u)), 1u));
        for (int i = 0; i < s_test_n; i++) {
            if (t >= s_test[i].t0 && t < s_test[i].t0 + s_test[i].dur) {
                dx += s_test[i].dxps * frame_dt;
                dy += s_test[i].dyps * frame_dt;
            }
        }
    }
    if ((dx != 0.0f || dy != 0.0f) && getenv("SH4_LOG_CTRL")) {
        static int n = 0;
        if (n++ % 15 == 0) rt_log("SH4MOUSE f=%d dx=%.2f dy=%.2f active=%d fp=%d", rt_frame, dx, dy, active ? 1 : 0, sh4_first_person() ? 1 : 0);
    }
    // Mouse look leaves the Room 302 view pitched; the original's look button always re-centres. When
    // control ends in first person (hole crawl, events) or Henry leaves the room, level the view so
    // scripted cameras start straight (the hole tunnel was tilted down: "feels tall").
    {
        static bool s_fp_was_active = false;
        static uint32_t s_last_world = 0;
        const bool fp_active = active && sh4_first_person();
        const uint32_t world = MEM32(kWorld);
        // (not when a menu opens: the pause/options screens shouldn't change where you were looking)
        // Control drops out for a few frames during interactions: only level after 0.4 s without it.
        static Uint64 s_lost_at = 0;
        const Uint64 tnow = SDL_GetTicks();
        if (fp_active || !s_fp_was_active) s_lost_at = 0;
        else if (s_lost_at == 0) s_lost_at = tnow;
        const bool lost_to_game = s_fp_was_active && !fp_active && MEM32(kStateTop) == 6u && !menus_open() &&
                                  s_lost_at != 0 && tnow - s_lost_at >= 400u;
        if (s_fp_pitch_by_mouse && (lost_to_game || (s_last_world == 1u && world != 1u))) {
            s_fp_pitch_by_mouse = false;   // only undo our own mouse pitch, never a scripted one
            if (fabsf(MEMF(kViewPitch)) > 1e-4f) rt_log("SH4 view pitch %.3f -> 0 (control ended)", MEMF(kViewPitch));
            // (0x01083510 is SH4's own reading of the camera; its scripted looks steer from it - never write it.)
            if (uint32_t p = MEM32(kPlayerPtr)) MEMF(p + 0x80u) = 0.0f;
        }
        if (fp_active || lost_to_game || world != 1u) { s_fp_was_active = fp_active; if (!fp_active) s_lost_at = 0; }
        s_last_world = world;
    }
    if (!active) { s_yaw = s_pitch = s_fp_pitch = s_ots_dyaw = s_ots_dpitch = 0.0f; return; }

    float k = kRadPerCount * std::clamp(g_sh3_config.mouse_sensitivity, 0.1f, 5.0f);
    float yaw = dx * k;
    float pitch = dy * k * (g_sh3_config.invert_y ? -1.0f : 1.0f);
    if (sh4_first_person()) {   // controller: right stick turns / looks in first person
        float rsx = 0.0f, rsy = 0.0f;
        dinput_get_right_stick(&rsx, &rsy);
        float frame_dt = 1.0f / static_cast<float>(std::max<uint32_t>(static_cast<uint32_t>(MEM32(0x005D5248u)), 1u));
        float c_sens = std::clamp(g_sh3_config.controller_sensitivity, 0.1f, 5.0f);
        yaw += rsx * 2.6f * c_sens * frame_dt;
        pitch += rsy * 1.8f * c_sens * frame_dt * (g_sh3_config.invert_y ? -1.0f : 1.0f);
    }
    if (sh4_first_person()) {
        s_yaw = std::clamp(s_yaw + yaw, -1.5f, 1.5f);  // applied in the next turn step
        s_fp_pitch = std::clamp(s_fp_pitch - pitch, -1.0f, 1.0f);   // mouse up = look up (+pitch)
    } else {
        s_ots_dyaw += yaw;                              // third person: the OTS camera
        s_ots_dpitch -= pitch;
    }
}

float sh4_controls_take_cam_pitch(void) {
    float p = s_pitch;
    s_pitch = 0.0f;
    return p;
}

// One-shot key presses requested by the HD menus (mouse click -> Return/Escape). Held for two
// frames so SH4's edge detection sees exactly one press.
static uint8_t s_tap_dik = 0;
static int s_tap_frame = -100;
void sh4_ui_tap_key(uint8_t dik) { s_tap_dik = dik; s_tap_frame = rt_frame; }

// SH4's own keyboard actions (input.ini KB_*; defaults = the shipped input.ini). The remaster's
// bindings (Options > Controls > Edit Keybindings) are translated to these keys during gameplay.
struct Sh4Targets {
    uint8_t fwd = 0x11, back = 0x1F, sl = 0x10, sr = 0x12, tl = 0x1E, tr = 0x20, action = 0x39, pose = 0x30,
            run = 0x2A, evade = 0x3A, item = 0x9D, map = 0x32, rear = 0x0F, scrap = 0x16, enter = 0x1C;
};
static Sh4Targets s_tg;
static void load_sh4_targets(void) {
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    FILE *f = fopen("input.ini", "r");
    if (!f) return;
    char line[128];
    struct { const char *name; uint8_t *dst; } map[] = {
        {"KB_MoveForward", &s_tg.fwd}, {"KB_MoveBackward", &s_tg.back}, {"KB_MoveLeft", &s_tg.sl},
        {"KB_MoveRight", &s_tg.sr}, {"KB_TurnLeft", &s_tg.tl}, {"KB_TurnRight", &s_tg.tr}, {"KB_Action", &s_tg.action},
        {"KB_Pose", &s_tg.pose}, {"KB_Run", &s_tg.run}, {"KB_Evade", &s_tg.evade}, {"KB_Item", &s_tg.item},
        {"KB_Map", &s_tg.map}, {"KB_RearCamera", &s_tg.rear}, {"KB_ScrapBook", &s_tg.scrap}, {"KB_Enter", &s_tg.enter},
    };
    while (fgets(line, sizeof(line), f)) {
        for (auto &m : map) {
            size_t n = strlen(m.name);
            unsigned v = 0;
            if (strncmp(line, m.name, n) == 0 && line[n] == '=' && sscanf(line + n + 1, "%x", &v) == 1 && v > 0u && v < 0xF0u)
                *m.dst = static_cast<uint8_t>(v);
        }
    }
    fclose(f);
}

// SH4's item bar (bottom-left) is on screen: its task state 0x0108EC8C is 3 and 0x0108ECA8 non-zero
// while it is hidden (it hides itself ~5 s after the last press).
bool sh4_item_bar_visible(void) { return MEM32(0x0108EC8Cu) != 3u && MEM8(0x0108ECA8u) == 0u && MEM32(kStateTop) == 6u; }

// SH4's native choice boxes (Yes / No, take the coin?, ...) read the menu arrow keys through 0x0050B6E0.
// Hooked so the player's movement keys also move those cursors in every camera mode.
static int s_choice_frame = -1000;
static bool s_choice_e_armed = false;
extern "C" void sub_0050B6E0_gen(void);
extern "C" void sub_0050B6E0(void) { s_choice_frame = rt_frame; sub_0050B6E0_gen(); }
bool sh4_choice_box_active(void) { return rt_frame - s_choice_frame <= 4; }

void sh4_controls_remap_keyboard(uint8_t *k, uint32_t size) {
    uint8_t raw[256];
    memset(raw, 0, sizeof(raw));
    memcpy(raw, k, std::min<uint32_t>(size, 256u));
    struct ChoiceArrows {   // applied on every return path below
        uint8_t *k; uint32_t size; const uint8_t *raw;
        ~ChoiceArrows() {
            if (!sh4_choice_box_active() || size <= 0xD0u) return;
            const auto &c = g_sh3_config;
            auto dn = [&](uint8_t code) { return code < 256u && (raw[code] & 0x80u) != 0u; };
            if (dn(c.key_left)) k[0xCB] = 0x80u;
            if (dn(c.key_right)) k[0xCD] = 0x80u;
            if (dn(c.key_forward)) k[0xC8] = 0x80u;
            if (dn(c.key_backward)) k[0xD0] = 0x80u;
            // Interact (E) answers like SH4's Enter - armed only after E was released inside the box, so the
            // press that opened it (e.g. "Enter the hole?") can't answer it.
            if (s_choice_e_armed && dn(c.key_interact)) k[0x1C] = 0x80u;
        }
    } choice_arrows{k, size, raw};
    {
        const bool e_down = g_sh3_config.key_interact < 256u && (raw[g_sh3_config.key_interact] & 0x80u) != 0u;
        if (!sh4_choice_box_active()) s_choice_e_armed = false;
        else if (!e_down) s_choice_e_armed = true;
    }
    if (s_tap_dik && rt_frame - s_tap_frame <= 2) {
        if (rt_frame - s_tap_frame >= 1 && s_tap_dik < size) k[s_tap_dik] = 0x80u;
    } else {
        s_tap_dik = 0;
    }
    if (getenv("SH4_LOG_CTRL")) {
        static int last = -1000;
        bool any = false;
        for (uint32_t i = 0; i < std::min<uint32_t>(size, 0xEEu); i++) any |= (k[i] & 0x80u) != 0u;
        if (any && rt_frame - last >= 15) {
            last = rt_frame;
            rt_log("SH4KB f=%d mkb=%d size=%u active=%d state=%u fd5aa0=%u menus=%d binds L=%02X R=%02X TL=%02X",
                   rt_frame, sh4_modern_mkb() ? 1 : 0, size, sh4_player_control_active() ? 1 : 0, MEM32(kStateTop),
                   MEM32(0x00FD5AA0u), menus_open() ? 1 : 0, g_sh3_config.key_left, g_sh3_config.key_right,
                   g_sh3_config.key_free_look);
        }
    }
    // Number keys 1 / 2 browse SH4's item bar (its Left / Right keys) in first and third person - the
    // bar opens on the first press like the D-pad on PS2. Not in menus or the HD inventory.
    if (size > 0xCDu && (sh4_player_control_active() || sh4_ots_active() || sh4_item_bar_visible()) &&
        !menus_open() && !sh4_inventory_ui_active()) {
        if (k[0x02] & 0x80u) k[0xCB] = 0x80u;   // 1 -> Left
        if (k[0x03] & 0x80u) k[0xCD] = 0x80u;   // 2 -> Right
        k[0x02] = k[0x03] = 0u;
    }
    if (!sh4_modern_mkb() || size < 0xD1u || !(sh4_player_control_active() || sh4_ots_active())) {
        s_kb_move = s_pose_held = false;
        return;
    }
    load_sh4_targets();
    const Sh4Targets &t = s_tg;
    uint8_t phys[256];
    memset(phys, 0, sizeof(phys));
    memcpy(phys, k, std::min<uint32_t>(size, 256u));
    float mx = 0.0f, my = 0.0f;
    SDL_MouseButtonFlags mb = (rt_is_mouse_captured() && rt_window_focused()) ? SDL_GetMouseState(&mx, &my) : 0u;
    auto down = [&](uint8_t code) -> bool {
        switch (code) {
        case kBindMouseLMB: return (mb & SDL_BUTTON_LMASK) != 0u;
        case kBindMouseRMB: return (mb & SDL_BUTTON_RMASK) != 0u;
        case kBindMouseMMB: return (mb & SDL_BUTTON_MMASK) != 0u;
        case kBindMouseX1:  return (mb & SDL_BUTTON_X1MASK) != 0u;
        case kBindMouseX2:  return (mb & SDL_BUTTON_X2MASK) != 0u;
        default:            return code < 256u && (phys[code] & 0x80u) != 0u;
        }
    };
    const auto &cfg = g_sh3_config;
    // The player's bindings alone decide SH4's gameplay keys: clear every bound key and every SH4 target.
    const uint8_t bound[15] = {cfg.key_forward, cfg.key_backward, cfg.key_left, cfg.key_right, cfg.key_free_look,
                               cfg.key_reload, cfg.key_fire, cfg.key_interact, cfg.key_aim, cfg.key_run,
                               cfg.key_flashlight, cfg.key_inventory, cfg.key_map, cfg.key_quicksave, cfg.key_quickload};
    const uint8_t targets[14] = {t.fwd, t.back, t.sl, t.sr, t.tl, t.tr, t.action, t.pose, t.run, t.evade, t.item, t.map, t.rear, t.scrap};
    for (uint8_t b : bound) if (b < size) k[b] = 0u;
    for (uint8_t g : targets) if (g < size) k[g] = 0u;
    auto set = [&](uint8_t target, bool on) { if (on && target < size) k[target] = 0x80u; };

    bool f = down(cfg.key_forward), bk = down(cfg.key_backward), l = down(cfg.key_left), r = down(cfg.key_right);
    const bool stance = down(cfg.key_aim);
    if (sh4_ots_active() && stance) {
        // Fight stance (gun and melee): SH4's own stance moves - W/S step forward/back and SH4's TURN keys
        // side-step (Henry keeps facing the aim); SH4's side keys are its quick dodge, so A/D must not
        // press those. The camera-relative trick below presses only "forward" (every key walked forward).
        s_kb_move = false;
        set(t.fwd, f); set(t.back, bk); set(t.tl, l); set(t.tr, r);
    } else if (sh4_ots_active()) {
        // Over-the-shoulder: move relative to the camera (SH3:DE style). SH4 gets "forward" and the
        // heading is set to camera yaw + input angle after 0x0052F260. Turning is the mouse / camera.
        float fx = (f ? 1.0f : 0.0f) - (bk ? 1.0f : 0.0f);
        float sx = (r ? 1.0f : 0.0f) - (l ? 1.0f : 0.0f);
        s_kb_move = (fx != 0.0f || sx != 0.0f);
        s_kb_move_angle = s_kb_move ? atan2f(sx, fx) : 0.0f;
        set(t.fwd, s_kb_move);
    } else {
        s_kb_move = false;
        set(t.fwd, f); set(t.back, bk); set(t.sl, l); set(t.sr, r);
        set(t.tl, down(cfg.key_free_look)); set(t.tr, down(cfg.key_reload));
    }
    // While SH4's item bar is on screen, Interact (E) picks the highlighted item (SH4's Item key, which
    // Tab pressed before) instead of interacting; the Inventory key (Tab) only opens the bar.
    const bool bar = sh4_item_bar_visible();
    set(t.action, down(cfg.key_fire) || (down(cfg.key_interact) && !bar));
    // A message waiting for a button (frame mode 2) is closed with SH4's Enter key, not Action.
    if (MEM32(0x00FD5C20u) == 2u) set(t.enter, down(cfg.key_fire) || down(cfg.key_interact));
    set(t.pose, down(cfg.key_aim));
    set(t.run, down(cfg.key_run));
    set(t.evade, down(cfg.key_flashlight));
    set(t.item, bar ? down(cfg.key_interact) : down(cfg.key_inventory));
    set(t.map, down(cfg.key_map));
    set(t.rear, down(cfg.key_quicksave));
    s_rear_key_frame = down(cfg.key_quicksave) ? rt_frame : s_rear_key_frame;
    set(t.scrap, down(cfg.key_quickload));
    s_pose_held = (k[t.pose] & 0x80u) != 0u;
}


// Controller -> SH4's item bar. Pad input reaches SH4 as injected keyboard keys (dinput8_sdl3.cpp), and the
// inherited SH3 table sends the Inventory button as 'I' (SH4: camera up), so no pad button reached SH4's
// Item key. Called after that injection: Inventory opens the bar, and while the bar is up Interact picks
// the highlighted item (as Tab / E on the keyboard) instead of also pressing Action / Enter.
bool dinput_pad_bind_down(uint8_t pad_btn);
void sh4_controls_pad_item_keys(uint8_t *k, uint32_t size) {
    if (!sh4_modern_mkb() || MEM32(kStateTop) != 6u || menus_open() || sh4_inventory_ui_active()) return;
    load_sh4_targets();
    const auto &cfg = g_sh3_config;
    const uint8_t item = s_tg.item;
    if (item >= size) return;
    if (dinput_pad_bind_down(cfg.pad_inventory)) {
        k[item] = 0x80u;
        if (0x17u < size) k[0x17] = 0u;   // not SH4's camera-up
    }
    if (sh4_item_bar_visible() && dinput_pad_bind_down(cfg.pad_interact)) {
        k[item] = 0x80u;
        if (0x39u < size) k[0x39] = 0u;
        if (0x1Cu < size) k[0x1C] = 0u;
        if (s_tg.action < size) k[s_tg.action] = 0u;
        if (s_tg.enter < size) k[s_tg.enter] = 0u;
    }
}

// ---- Modern controller layout ----------------------------------------------------------------
// SH4 reads the pad as DirectInput buttons 0..11 (our order: X/Square, A/Cross, B/Circle, Y/Triangle,
// LB, RB, LT, RT, Back, Start, L3, R3); input.ini Pad_* = 0x3n80 assigns button n to each action.
// With Modern Controls the player's controller bindings (Options > Controls) decide which physical
// button presses each SH4 action, and in first person the sticks work like a modern shooter: left
// stick moves and strafes, right stick turns and looks (sensitivity = Controller Sensitivity).
struct Sh4PadTargets {
    int action = 0, cancel = 1, run = 1, item = 2, scrap = 3, sl = 4, sr = 5, rear = 6, pose = 7, info = 8,
        pause = 9, evade = 10, map = 11;
};
static Sh4PadTargets s_pt;
static bool s_run_toggle = false;
static void load_pad_targets(void) {
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    FILE *f = fopen("input.ini", "r");
    if (!f) return;
    struct { const char *name; int *dst; } map[] = {
        {"Pad_Action", &s_pt.action}, {"Pad_Cancel", &s_pt.cancel}, {"Pad_Run", &s_pt.run}, {"Pad_Item", &s_pt.item},
        {"Pad_ScrapBook", &s_pt.scrap}, {"Pad_MoveLeft", &s_pt.sl}, {"Pad_MoveRight", &s_pt.sr},
        {"Pad_RearCamera", &s_pt.rear}, {"Pad_Pose", &s_pt.pose}, {"Pad_Iteminfo", &s_pt.info},
        {"Pad_Pause", &s_pt.pause}, {"Pad_Evade", &s_pt.evade}, {"Pad_Map", &s_pt.map},
    };
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        for (auto &m : map) {
            size_t n = strlen(m.name);
            unsigned v = 0;
            if (strncmp(line, m.name, n) == 0 && line[n] == '=' && sscanf(line + n + 1, "%x", &v) == 1)
                *m.dst = ((v & 0xF0FFu) == 0x3080u && ((v >> 8) & 0xFu) < 12u) ? static_cast<int>((v >> 8) & 0xFu) : -1;
        }
    }
    fclose(f);
}

bool dinput_pad_bind_down(uint8_t pad_btn);
void dinput_get_left_stick(float *out_x, float *out_y);

// Proportional sticks. SH4's PC port reads its analog actions as on/off (0x00407480 returns the turn /
// move / camera words already thresholded), so Henry only stood or ran and the camera jerked. With
// Modern Controls the words come from the stick itself (as in the PS2 version): a light push walks.
void sh4_controls_analog_words(int16_t *turn, int16_t *move, int16_t *cam_x, int16_t *cam_y) {
    if (!sh4_modern_mkb() || !sh4_player_control_active()) return;
    float lx = 0.0f, ly = 0.0f;
    dinput_get_left_stick(&lx, &ly);   // radial deadzone, SDL: +y = down
    auto word = [](float v) { return static_cast<int16_t>(std::clamp(v, -1.0f, 1.0f) * 32767.0f); };
    if (lx != 0.0f || ly != 0.0f) {
        *move = word(-ly);
        // First person: the left stick strafes (sh4_controls_remap_pad); turning is the right stick.
        *turn = sh4_first_person() ? 0 : word(lx);
    }
    (void)cam_x; (void)cam_y;   // right stick: removed from SH4's pad state in modern first person (our look)
}

// btn[12]: native button states (in/out). axes[4]: raw SDL stick values LX, LY, RX, RY (in/out).
void sh4_controls_remap_pad(uint8_t *btn, int16_t *axes) {
    if (!sh4_modern_mkb()) return;
    load_pad_targets();
    const auto &cfg = g_sh3_config;
    const bool gameplay = sh4_player_control_active();
    for (int i = 0; i < 12; i++) btn[i] = 0u;
    auto set = [&](int target, bool on) { if (on && target >= 0 && target < 12) btn[target] = 1u; };
    auto down = [&](uint8_t b) { return dinput_pad_bind_down(b); };
    set(s_pt.action, down(cfg.pad_interact) || down(cfg.pad_fire));
    set(s_pt.cancel, down(cfg.pad_cancel));
    set(s_pt.pose, down(cfg.pad_aim));
    set(s_pt.evade, down(cfg.pad_reload));
    set(s_pt.scrap, down(cfg.pad_flashlight));
    set(s_pt.item, down(cfg.pad_inventory));
    set(s_pt.map, down(cfg.pad_map));
    set(s_pt.pause, down(cfg.pad_pause));
    set(s_pt.rear, down(cfg.pad_free_look));
    if (down(cfg.pad_free_look)) s_rear_key_frame = rt_frame;
    set(s_pt.info, down(PAD_LB) && !gameplay);   // Item info inside the item screen
    // Run: click the Run button to toggle running; stops when the stick is released.
    static bool prev_run = false;
    bool run_btn = down(cfg.pad_run);
    float lx = static_cast<float>(axes[0]) / 32767.0f, ly = static_cast<float>(axes[1]) / 32767.0f;
    bool moving = (lx * lx + ly * ly) > 0.06f;
    if (run_btn && !prev_run) s_run_toggle = !s_run_toggle;
    prev_run = run_btn;
    if (!gameplay || !moving) s_run_toggle = s_run_toggle && gameplay && run_btn;
    if (gameplay) set(s_pt.run, s_run_toggle);
    if (gameplay && sh4_first_person()) {
        // Left stick X strafes (SH4 strafes digitally), right stick turns/looks (sh4_controls_frame).
        set(s_pt.sl, lx < -0.45f);
        set(s_pt.sr, lx > 0.45f);
        axes[0] = 0;
        axes[2] = 0;
        axes[3] = 0;
    }
}

// ---- Over-the-shoulder camera (third-person areas) -----------------------------------------
//
// Every SH4 camera mode publishes its result through 0x004F7080(mat) -> camera world matrix
// 0x00FD5B00 (rows: right, down-ish "up", forward, eye; Y points down). The render camera is
// taken from there later in the frame, so replacing it right after each publish moves the view.
// Movement: 0x00502040 turns the stick into a world vector with the game's camera and stores the
// heading atan2(x, z) at 0x010A1918 (magnitude 0x010A1910); we rotate that heading by the
// difference between our camera and the game's so W always walks away from the camera.
namespace {
constexpr uint32_t kCamWorld   = 0x00FD5B00u;
constexpr uint32_t kCamFov     = 0x00FD5B80u;
constexpr uint32_t kMoveMag    = 0x010A1910u;
constexpr uint32_t kMoveHead   = 0x010A1918u;
constexpr uint32_t kCtrlType   = 0x00BCC1A8u;   // SH4 option: 0 = 3D (tank), else 2D (camera relative)
// SH4 frame mode: selects the per-frame step table 0x0062BD00[mode] run by 0x004EF980.
// 0 = normal play (room camera 0x004EF7C0), 1 = scripted moment (event camera 0x004EF7F0; cutscenes also set
// the letterbox flags), 2 = a message waiting for a button (no camera step at all).
constexpr uint32_t kFrameMode  = 0x00FD5C20u;
constexpr float kEyeH = 300.0f;                 // SH4: eye = feet - 300 (Y down)

struct Ots {
    bool active = false;
    int frame = -1;
    float yaw = 0.0f, pitch = 0.08f;
    float game_yaw = 0.0f;
    float dist = 0.0f, shoulder = -1.0f;
    float game_fov = 0.0f;      // the room's own vertical FOV (restored when the OTS camera turns off)
    float our_fov = -1.0f;      // the vertical FOV we wrote last frame
    float follow[3] = {};       // smoothed pivot position (lags Henry slightly, smooths stairs/bob)
    float aim = 0.0f;           // 0 = explore framing, 1 = weapon-ready framing (eased)
    float mat[16];
    Uint64 last_perf = 0;
    uint32_t world = 0, room = 0;
    float last_pos[3] = {};
    float side = 0.0f;          // sideways push away from a wall beside the camera (eased)
    float lift = 0.0f;          // camera raised over the shoulder when the boom is crushed (eased)
    int view_frame = -1;        // frame our matrix was forced into SH4's render view (0x0055BE90)
    int event_cam_frame = -100; // last frame SH4 set its view from an event/scripted camera
    Uint64 off_ms = 0;          // when it last handed over (a short gap resumes instead of resetting)
} g_ots;

// Shoulder-camera rig (tuned against Silent Hill 2 remake footage), at reference horizontal FOVs 75 / 62:
// [0..2] walking / melee: boom, shoulder offset, pivot height above the feet; [3..5] the same aiming a gun.
// Dev: SH4_KEYFILE "rig d s p ad as ap" changes it live.
float s_rig[6] = {290.0f, 110.0f, 315.0f, 230.0f, 170.0f, 330.0f};
bool ots_gun_aim(void) {
    const uint32_t w = MEM32(0x010A1164u);
    return s_pose_held && (w == 0x10u || w == 0x11u);   // pistol, revolver (melee keeps the walking framing)
}
float wrap_pi(float a) {
    while (a > 3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

struct CamGuestGuard {   // keep the interrupted guest state intact around our own guest calls
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, seh_ebp, fp_top, fp_cc;
    double fp[8];
    int fp_cmp, df;
    CamGuestGuard() {
        eax = g_eax; ebx = g_ebx; ecx = g_ecx; edx = g_edx; esi = g_esi; edi = g_edi; ebp = g_ebp;
        seh_ebp = g_seh_ebp; memcpy(fp, g_fp_stack, sizeof(fp));
        fp_top = g_fp_top; fp_cmp = g_fp_cmp; fp_cc = g_fp_cc; df = g_df;
    }
    ~CamGuestGuard() {
        g_eax = eax; g_ebx = ebx; g_ecx = ecx; g_edx = edx; g_esi = esi; g_edi = edi; g_ebp = ebp;
        g_seh_ebp = seh_ebp; memcpy(g_fp_stack, fp, sizeof(fp));
        g_fp_top = fp_top; g_fp_cmp = fp_cmp; g_fp_cc = fp_cc; g_df = df;
    }
};

// The room collision mesh pointer (0x012F6D78) is only written when a room loads (0x00561A20) and never
// cleared, so between a door and the end of the next room's load it points into memory the new room's
// file is being read over. SH4 itself does no collision then, but the shoulder camera did: walking
// through the door to the hole bathroom in the subway crashed in the mesh walk (0x0041DA00). Only cast
// once SH4 has set the mesh up for the current room.
int s_coll_set_frame = -1000000, s_room_change_frame = -1000000;
uint32_t s_coll_mesh = 0, s_coll_world = 0xFFFFFFFFu, s_coll_room = 0xFFFFFFFFu;
bool collision_ready(void) {
    const uint32_t world = MEM32(kWorld), room = MEM32(kWorld + 4u);
    if (world != s_coll_world || room != s_coll_room) {
        s_coll_world = world; s_coll_room = room;
        s_room_change_frame = rt_frame;
    }
    const uint32_t mesh = MEM32(0x012F6D78u);
    if (mesh == 0u || mesh != s_coll_mesh) return false;
    // Set for this room: after the room number changed, or just before it (SH4 may load first).
    if (s_coll_set_frame < s_room_change_frame - 90) return false;
    if (MEM32(0x01236D4Cu) != 6u) return false;   // in game
    // In-game state stack [6 2 1 2 x]: x = 4 while a room runs (3 for one frame before); 5..7 leaving,
    // 0..2 loading the next room while its files are still being read over the mesh. A world change (the
    // holes, a warp) sets the new mesh pointer before that load is done, so the checks above alone let a
    // cast walk a half-loaded mesh (crash in 0x0041DA00 two frames after entering the room).
    if (MEM32(0x01236D50u) == 2u && MEM32(0x01236D54u) == 1u) {
        const uint32_t x = MEM32(0x01236D5Cu);
        if (x != 3u && x != 4u) return false;
    }
    return true;
}

// SH4's own segment cast against the room collision mesh: 0x00561CD0(seg[2] vec4, out vec4) -> 1 on hit.
// Returns the hit fraction along a->b (1 = clear).
uint32_t s_seg_va = 0;
int s_cast_count = 0, s_cast_hits = 0;
float cast_seg(const float a[3], const float b[3]) {
    if (!collision_ready()) return 1.0f;
    if (!s_seg_va) s_seg_va = galloc(64);
    if (!s_seg_va) return 1.0f;
    float *f = static_cast<float *>(GPTR(s_seg_va));
    f[0] = a[0]; f[1] = a[1]; f[2] = a[2]; f[3] = 1.0f;
    f[4] = b[0]; f[5] = b[1]; f[6] = b[2]; f[7] = 1.0f;
    uint32_t args[2] = {s_seg_va, s_seg_va + 32u};
    uint32_t hit;
    {
        CamGuestGuard guard;
        hit = guest_call(0x00561CD0u, 2, args, 0);
    }
    s_cast_count++;
    if (!hit) return 1.0f;
    s_cast_hits++;
    if (getenv("SH4_LOG_CTRL") && (s_cast_hits % 997) == 0)
        rt_log("SH4CAST a=(%.0f %.0f %.0f) b=(%.0f %.0f %.0f) hit=(%.0f %.0f %.0f %.2f)", a[0], a[1], a[2], b[0], b[1], b[2],
               f[8], f[9], f[10], f[11]);
    // The result is the plane that was hit: normal xyz + distance w. Find where a->b crosses it.
    float nx = f[8], ny = f[9], nz = f[10], w = f[11];
    float na = nx * a[0] + ny * a[1] + nz * a[2], nb = nx * b[0] + ny * b[1] + nz * b[2];
    for (float sgn : {1.0f, -1.0f}) {
        float da = na + sgn * w, db = nb + sgn * w;
        if ((da > 0.0f) != (db > 0.0f) && fabsf(da - db) > 1e-4f) return std::clamp(da / (da - db), 0.0f, 1.0f);
    }
    return 1.0f;
}

}  // namespace
bool dx_get_scene_projection(float out16[16], float *out_screen_aspect);
namespace {
bool sh4_cutscene_now(void) { return MEM32(0x01079C24u) != 0u || MEM32(0x01079B8Cu) != 0u; }
// The cinema-bar flags alone don't mean a cutscene: SH4 also raises them for short in-game moments with
// the room camera (vending machine, some enemy attacks - frame mode 0, no event camera). Handing the view
// over there swung to the fixed camera for a moment. A real cutscene also runs a scripted frame mode.
static bool ots_cutscene(void) { return sh4_cutscene_now() && MEM32(kFrameMode) != 0u; }
Uint64 s_ots_last_ctrl_ms = 0;
Uint64 s_ots_publish_ms = 0;   // last time the shoulder camera was computed (SH4's camera step ran)
float s_aud_spine[3] = {};   // Henry's head point on the shoulder camera rig (3D sound listener)   // last time Henry had control (or a message / scripted moment paused him)
// Scripted moments and messages that only pause Henry: the shoulder camera stays, however long they last.
bool sh4_paused_moment(void) {
    const uint32_t mode = MEM32(kFrameMode);
    return (mode == 1u || mode == 2u) && !sh4_cutscene_now() && MEM32(kStateTop) == 6u && !menus_open();
}
bool sh4_ots_keep_through_event(void) {
    if (!sh4_modern_mkb() || g_sh3_config.camera_mode != CAM_OTS || sh4_first_person()) return false;
    const bool recent = g_ots.active || (g_ots.off_ms && SDL_GetTicks() - g_ots.off_ms < 1000u);
    return recent && MEM32(kFrameMode) == 1u && sh4_paused_moment();
}
bool ots_wanted(void) {
    if (!sh4_modern_mkb() || g_sh3_config.camera_mode != CAM_OTS || sh4_first_person() || MEM32(kPlayerPtr) == 0u)
        return false;
    // World 10 is the hole passage between Room 302 and the other worlds: Henry walks a straight tunnel
    // while SH4 moves its own camera inside it. Our camera ended up outside the tunnel mesh (white void).
    if (MEM32(kWorld) == 10u) return false;
    // SH4 pauses the player control step during attacks, pickups, short interactions, being grabbed or
    // knocked down. Like the Silent Hill 2 remake, keep the shoulder camera through such gaps; hand over
    // for cutscenes (letterbox flags 0x01079C24 / 0x01079B8C), SH4's event cameras (0x004EF7F0 /
    // 0x004F2D90 setting the view), menus, loading, or (safety net) 20 s without any control.
    Uint64 &s_last_ctrl = s_ots_last_ctrl_ms;
    const Uint64 t = SDL_GetTicks();
    const bool event_cam = rt_frame - g_ots.event_cam_frame <= 2;
    // The combat stance (aim held) runs its own step instead of the turn step: that is the player in
    // control too (long fights flipped to the fixed camera after 8 s, then back - playtest video).
    const bool stance = s_pose_held && MEM32(kFrameMode) == 0u && MEM32(kStateTop) == 6u;
    if ((sh4_player_control_active() || stance) && !event_cam) { s_last_ctrl = t; return true; }
    if (sh4_paused_moment()) s_last_ctrl = t;   // messages / scripted moments: the count starts after them
    const bool cutscene = ots_cutscene();
    const bool recent = g_ots.active || (g_ots.off_ms && t - g_ots.off_ms < 1000u);
    return recent && MEM32(kStateTop) == 6u && !menus_open() && !cutscene && !event_cam &&
           (t - s_last_ctrl < 20000u || sh4_paused_moment());
}
}  // namespace

bool sh4_ots_active(void) { return g_ots.active; }

// End of frame: cutscenes don't run the camera step we hook (0x004F7080), so the OTS camera would stay
// "active" with our FOV in place. If it didn't run for two frames, hand everything back.
void sh4_ots_frame_end(void) {
    // SH4 runs no camera step while a message is open, so ots_wanted isn't asked then: keep the "last
    // control" time fresh here, or closing a long message read as 8 s without control (camera flicked off).
    if (sh4_paused_moment()) s_ots_last_ctrl_ms = SDL_GetTicks();
    if (!g_ots.active || rt_frame - g_ots.frame < 2) return;
    // Messages, pickups and attacks can skip SH4's camera for a while with nothing else drawing a view:
    // stay (dormant) so the next room-camera frame gets the shoulder view again, unchanged. Hand over only
    // to a cutscene, an event camera, menus or loading.
    const bool cutscene = ots_cutscene();
    if (MEM32(kStateTop) == 6u && !cutscene && !menus_open() && rt_frame - g_ots.event_cam_frame > 2 &&
        (SDL_GetTicks() - s_ots_publish_ms < 8000u || sh4_paused_moment()))   // 8 s at any frame rate (was 240 frames: 4 s at 60 FPS)
        return;
    if (g_ots.our_fov > 0.0f && MEMF(kCamFov) == g_ots.our_fov && g_ots.game_fov > 0.0f) MEMF(kCamFov) = g_ots.game_fov;
    g_ots.our_fov = -1.0f;
    g_ots.active = false;
    g_ots.off_ms = SDL_GetTicks();
    rt_log("SH4OTS off (camera step not running)");
}

void sh4_ots_after_camera_publish(void) {
    // Never replace a first-person view: if SH4's own camera (just published to 0x00FD5B00) sits at
    // Henry's eyes (eye = feet - 300, Y down), the game is showing first person - Room 302, the hole
    // passages, peep holes, scripted looks - and keeps its camera.
    bool game_fp = false;
    if (uint32_t pl = MEM32(kPlayerPtr)) {
        const float ex = MEMF(kCamWorld + 0x30u), ey = MEMF(kCamWorld + 0x34u), ez = MEMF(kCamWorld + 0x38u);
        const float hx = MEMF(pl + 0x40u), hy = MEMF(pl + 0x44u) - kEyeH, hz = MEMF(pl + 0x48u);
        const float dx = ex - hx, dy = ey - hy, dz = ez - hz;
        // Only trust it when the matrix is the game's (not our own republished one from this frame).
        const bool ours = memcmp(GPTR(kCamWorld), g_ots.mat, sizeof(g_ots.mat)) == 0;   // last frame's, not SH4's
        if (!(g_ots.active && g_ots.frame == rt_frame) && !ours && dx * dx + dy * dy + dz * dz < 110.0f * 110.0f) {
            // ...and looks the way Henry faces: a room's fixed camera can sit near his head at some spots
            // (subway poster corridor: 90 units) and flicked the shoulder camera off for a frame.
            const float fx = MEMF(kCamWorld + 0x20u), fz = MEMF(kCamWorld + 0x28u), fl = sqrtf(fx * fx + fz * fz);
            const float yaw = MEMF(pl + 0x84u);
            game_fp = fl < 0.3f || (fx * sinf(yaw) + fz * cosf(yaw)) / fl > 0.7f;
        }
    }
    static bool s_fp_logged = false;
    if (game_fp != s_fp_logged) {
        rt_log("SH4OTS %s (game camera %s first person)", game_fp ? "held off" : "allowed", game_fp ? "is" : "is not");
        s_fp_logged = game_fp;
    }
    if (game_fp || !ots_wanted()) {
        if (g_ots.active) {
            rt_log("SH4OTS off t=%.1f (fp=%d ctrl=%d mode=%u state=%u cut=%d menus=%d evcam=%d)", SDL_GetTicks() * 0.001, game_fp ? 1 : 0,
                   sh4_player_control_active() ? 1 : 0, MEM32(kFrameMode), MEM32(kStateTop), sh4_cutscene_now() ? 1 : 0,
                   menus_open() ? 1 : 0, rt_frame - g_ots.event_cam_frame <= 2 ? 1 : 0);
            g_ots.off_ms = SDL_GetTicks();
        }
        // Hand the FOV back to the room's camera if nothing else has set it since.
        if (g_ots.our_fov > 0.0f && MEMF(kCamFov) == g_ots.our_fov && g_ots.game_fov > 0.0f) MEMF(kCamFov) = g_ots.game_fov;
        g_ots.our_fov = -1.0f;
        g_ots.active = false;
        return;
    }
    // FOV: SH4 keeps a full vertical FOV in radians at 0x00FD5B80 (default 30 deg; each fixed camera sets
    // its own, so without this the shoulder camera zoomed differently in every room). The sliders are
    // horizontal degrees at the screen's aspect (view +0x48).
    {
        const float cur = MEMF(kCamFov);
        if (cur != g_ots.our_fov && cur > 0.05f && cur < 3.0f) g_ots.game_fov = cur;
        float aspect = 16.0f / 9.0f;
        if (uint32_t view = MEM32(0x012E4160u)) {
            float a = MEMF(view + 0x48u);
            if (a > 0.5f && a < 5.0f) aspect = a;
        }
        const float h_ots = std::clamp(g_sh3_config.fov_ots, 55.0f, 100.0f);
        const float h_aim = std::clamp(g_sh3_config.fov_aim, 40.0f, 85.0f);
        const float h = (h_ots + (h_aim - h_ots) * g_ots.aim) * 0.01745329f;
        // The projection also applies a zoom factor (view +0x44) and the widescreen aspect, so measure
        // what is really on screen: k = tan(written/2) * P[5] maps the written angle to the shown one.
        static float s_k = 1.0f;
        float P[16];
        float screen_ar = 0.0f;
        if (g_ots.our_fov > 0.0f && dx_get_scene_projection(P, &screen_ar)) {
            const float k = tanf(g_ots.our_fov * 0.5f) * fabsf(P[5]);
            if (k > 0.2f && k < 5.0f) s_k += (k - s_k) * 0.25f;
            if (screen_ar > 0.5f && screen_ar < 5.0f) aspect = screen_ar;   // what the player sees
        }
        const float tan_v = tanf(h * 0.5f) / aspect;            // wanted on screen
        g_ots.our_fov = 2.0f * atanf(tan_v * s_k);
        MEMF(kCamFov) = g_ots.our_fov;
        if (getenv("SH4_LOG_CTRL") && rt_frame % 60 == 0)
            rt_log("SH4FOV h=%.1f aspect=%.3f k=%.3f written=%.3f shown_v=%.1f", h * 57.2958f, aspect, s_k, g_ots.our_fov,
                   2.0f * atanf(tan_v) * 57.2958f);
    }
    // Remember the game's own camera heading (for camera-relative movement).
    float gf_x = MEMF(kCamWorld + 0x20u), gf_z = MEMF(kCamWorld + 0x28u);
    if (gf_x * gf_x + gf_z * gf_z > 1e-6f) g_ots.game_yaw = atan2f(gf_x, gf_z);

    if (g_ots.frame == rt_frame && g_ots.active) {   // already computed this frame: republish
        memcpy(GPTR(kCamWorld), g_ots.mat, sizeof(g_ots.mat));
        return;
    }
    uint32_t p = MEM32(kPlayerPtr);
    float px = MEMF(p + 0x40u), py = MEMF(p + 0x44u), pz = MEMF(p + 0x48u);
    uint32_t world = MEM32(kWorld), room = MEM32(0x00FD5A94u);
    float tdx = px - g_ots.last_pos[0], tdz = pz - g_ots.last_pos[2];
    bool reset = !g_ots.active || world != g_ots.world || room != g_ots.room || tdx * tdx + tdz * tdz > 600.0f * 600.0f;
    // Back within 4 s where Henry was (an event camera, a menu): carry on where the camera was
    // instead of snapping behind Henry again.
    if (reset && !g_ots.active && g_ots.off_ms && SDL_GetTicks() - g_ots.off_ms < 4000u && world == g_ots.world &&
        room == g_ots.room && tdx * tdx + tdz * tdz <= 250.0f * 250.0f) {
        reset = false;
        if (getenv("SH4_LOG_CAM")) rt_log("SH4OTS resume after %u ms", static_cast<unsigned>(SDL_GetTicks() - g_ots.off_ms));
    }
    if (reset) {
        g_ots.yaw = wrap_pi(MEMF(p + 0x84u));
        g_ots.pitch = -0.12f;
        g_ots.dist = 0.0f;
        g_ots.shoulder = -1.0f;
        g_ots.side = 0.0f;
        g_ots.lift = 0.0f;
        g_ots.follow[0] = px; g_ots.follow[1] = py; g_ots.follow[2] = pz;
        g_ots.aim = ots_gun_aim() ? 1.0f : 0.0f;
        g_ots.world = world; g_ots.room = room;
        s_ots_dyaw = s_ots_dpitch = 0.0f;
        rt_log("SH4OTS on world=%u room=%u yaw=%.2f ctrl_type=%u", world, room, g_ots.yaw, MEM8(kCtrlType));
    }
    g_ots.active = true;
    g_ots.frame = rt_frame;
    s_ots_publish_ms = SDL_GetTicks();
    g_ots.last_pos[0] = px; g_ots.last_pos[1] = py; g_ots.last_pos[2] = pz;

    Uint64 now = SDL_GetPerformanceCounter();
    float dt = 1.0f / 30.0f;
    if (g_ots.last_perf) dt = std::clamp(static_cast<float>(now - g_ots.last_perf) / static_cast<float>(SDL_GetPerformanceFrequency()), 0.001f, 0.1f);
    g_ots.last_perf = now;

    // Controller: right stick turns the camera.
    float rsx = 0.0f, rsy = 0.0f;
    dinput_get_right_stick(&rsx, &rsy);
    float c_sens = std::clamp(g_sh3_config.controller_sensitivity, 0.1f, 5.0f);
    s_ots_dyaw += rsx * 2.4f * c_sens * dt;
    s_ots_dpitch -= rsy * 1.8f * c_sens * dt * (g_sh3_config.invert_y ? -1.0f : 1.0f);

    // Aiming: ease into the closer framing and turn slower for precise aim (Silent Hill 2 remake style).
    g_ots.aim += ((ots_gun_aim() ? 1.0f : 0.0f) - g_ots.aim) * (1.0f - expf(-9.0f * dt));
    const float turn_scale = 1.0f - 0.3f * g_ots.aim;
    s_ots_dyaw *= turn_scale;
    s_ots_dpitch *= turn_scale;
    g_ots.yaw = wrap_pi(g_ots.yaw + s_ots_dyaw);
    g_ots.pitch = std::clamp(g_ots.pitch + s_ots_dpitch, -0.9f, 0.75f);
    s_ots_dyaw = s_ots_dpitch = 0.0f;

    float sy = sinf(g_ots.yaw), cy = cosf(g_ots.yaw), sp = sinf(g_ots.pitch), cp = cosf(g_ots.pitch);
    float fwd[3] = {sy * cp, -sp, cy * cp};
    float right[3] = {cy, 0.0f, -sy};
    float up[3] = {fwd[1] * right[2] - fwd[2] * right[1], fwd[2] * right[0] - fwd[0] * right[2],
                   fwd[0] * right[1] - fwd[1] * right[0]};

    // Framing (Silent Hill 2 remake; SH4 units ~5.5 mm, eye = feet - 300). Walking / melee: Henry left
    // of centre (head ~35 % across, ~38 % down), waist up. Aiming a gun: tight over the right shoulder, his
    // head and shoulder at the left edge, the target at the centre. The rig is defined at the default FOVs
    // (75 / 62 deg): the boom follows the FOV setting (dolly) so Henry keeps the same size on screen and the
    // slider only widens the view around him. Looking up brings the camera in (it would sink into the
    // floor), looking down pulls it back a little.
    const float a = g_ots.aim;
    const float want_shoulder = s_rig[1] + (s_rig[4] - s_rig[1]) * a;
    const float pivot_h = s_rig[2] + (s_rig[5] - s_rig[2]) * a;
    const float look_up = std::clamp(g_ots.pitch / 0.75f, 0.0f, 1.0f);     // +pitch = looking up
    const float look_down = std::clamp(-g_ots.pitch / 0.9f, 0.0f, 1.0f);
    float dolly = 1.0f;
    {
        const float h_ref = (75.0f + (62.0f - 75.0f) * a) * 0.00872665f;   // half angles
        const float h_ots = std::clamp(g_sh3_config.fov_ots, 55.0f, 100.0f), h_aim = std::clamp(g_sh3_config.fov_aim, 40.0f, 85.0f);
        const float h_cur = (h_ots + (h_aim - h_ots) * a) * 0.00872665f;
        dolly = std::clamp(tanf(h_ref) / tanf(h_cur), 0.5f, 1.6f);
    }
    // Melee ready stance: Henry leans back toward the camera, so give him ~12 % more room.
    const float melee = (s_pose_held && a < 0.5f) ? 1.12f : 1.0f;
    const float want_dist = (s_rig[0] + (s_rig[3] - s_rig[0]) * a) * dolly * melee * (1.0f - 0.38f * look_up + 0.12f * look_down);
    const float pad = 30.0f;
    float ease_out = 1.0f - expf(-4.0f * dt);
    // Follow: the pivot trails Henry a little (horizontal ~0.07 s, vertical ~0.16 s) so the camera
    // glides instead of copying every animation bob and stair step; never more than 60 units behind.
    {
        const float kh = 1.0f - expf(-30.0f * dt), kv = 1.0f - expf(-6.0f * dt);
        g_ots.follow[0] += (px - g_ots.follow[0]) * kh;
        g_ots.follow[2] += (pz - g_ots.follow[2]) * kh;
        g_ots.follow[1] += (py - g_ots.follow[1]) * kv;
        float lx = g_ots.follow[0] - px, lz = g_ots.follow[2] - pz;
        float lag = sqrtf(lx * lx + lz * lz);
        // (at most 12 units: a longer trail made Henry much smaller on screen walking than standing)
        if (lag > 12.0f) { g_ots.follow[0] = px + lx * 12.0f / lag; g_ots.follow[2] = pz + lz * 12.0f / lag; }
        if (fabsf(g_ots.follow[1] - py) > 80.0f) g_ots.follow[1] = py + std::copysign(80.0f, g_ots.follow[1] - py);
    }
    float spine[3] = {g_ots.follow[0], g_ots.follow[1] - pivot_h, g_ots.follow[2]};

    // Shoulder offset: never push the pivot through a wall to Henry's right.
    float sh_end[3] = {spine[0] + right[0] * (want_shoulder + pad), spine[1], spine[2] + right[2] * (want_shoulder + pad)};
    float sh_t = cast_seg(spine, sh_end);
    float tgt_sh = std::clamp(sh_t * (want_shoulder + pad) - pad, 0.0f, want_shoulder);
    if (g_ots.shoulder < 0.0f || tgt_sh < g_ots.shoulder) g_ots.shoulder = tgt_sh;
    else g_ots.shoulder += (tgt_sh - g_ots.shoulder) * ease_out;
    // Keep Henry in frame when the boom is short: scale the shoulder offset with the boom.
    float sh_eff = g_ots.shoulder * std::clamp(g_ots.dist / 200.0f, 0.35f, 1.0f);
    float pivot[3] = {spine[0] + right[0] * sh_eff, spine[1], spine[2] + right[2] * sh_eff};

    // Boom: pull in instantly when something is between Henry and the camera, ease back out.
    float tgt_dist = want_dist;
    static const float kOff[5][2] = {{0, 0}, {28, 0}, {-28, 0}, {0, 22}, {0, -22}};
    for (int i = 0; i < 5; i++) {
        float o[3] = {right[0] * kOff[i][0] + up[0] * kOff[i][1], right[1] * kOff[i][0] + up[1] * kOff[i][1],
                      right[2] * kOff[i][0] + up[2] * kOff[i][1]};
        float reach = want_dist + pad;
        float end_p[3] = {pivot[0] - fwd[0] * reach + o[0], pivot[1] - fwd[1] * reach + o[1], pivot[2] - fwd[2] * reach + o[2]};
        float t = cast_seg(pivot, end_p);
        if (t < 1.0f) tgt_dist = std::min(tgt_dist, std::max(35.0f, t * reach - pad));
    }
    if (g_ots.dist <= 0.0f || tgt_dist < g_ots.dist) g_ots.dist = tgt_dist;
    else g_ots.dist += (tgt_dist - g_ots.dist) * (1.0f - expf(-(4.0f + 6.0f * a) * dt));   // snappier when aiming
    float eye[3] = {pivot[0] - fwd[0] * g_ots.dist, pivot[1] - fwd[1] * g_ots.dist, pivot[2] - fwd[2] * g_ots.dist};
    {   // 3D sound listener: behind Henry's head on the camera line, centred on him (not the shoulder camera)
        const float fl = sqrtf(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
        const float hx = fl > 1e-4f ? fwd[0] / fl : 0.0f, hz = fl > 1e-4f ? fwd[2] / fl : 1.0f;
        s_aud_spine[0] = spine[0] - hx * 120.0f; s_aud_spine[1] = spine[1]; s_aud_spine[2] = spine[2] - hz * 120.0f;
    }
    // Back to a wall the boom collapses and the camera sat inside Henry's head: lift it over his shoulder
    // instead (Y is down), as far as the ceiling allows.
    {
        const float crush = std::clamp((120.0f - g_ots.dist) / 80.0f, 0.0f, 1.0f);
        float want_lift = 0.0f;
        if (crush > 0.0f) {
            const float max_lift = 75.0f;
            float top[3] = {eye[0], eye[1] - (max_lift + 20.0f), eye[2]};
            want_lift = std::max(0.0f, cast_seg(eye, top) * (max_lift + 20.0f) - 20.0f) * crush;
        }
        g_ots.lift += (want_lift - g_ots.lift) * (1.0f - expf(-8.0f * dt));
        eye[1] -= g_ots.lift;
    }
    // Side clearance: a camera sliding along a wall beside it had that wall sliced by the near plane
    // (SH4's near plane is 50 units out and ~35 wide each side at the shoulder FOV), leaving a dark band at
    // the screen edge. Probe sideways and toward the near plane's corners, keep clear, centred in narrow
    // corridors.
    {
        const float clear = 64.0f, near_f = 58.0f, near_w = 48.0f;
        float need[2] = {0.0f, 0.0f};   // [0] right side, [1] left side
        for (int si = 0; si < 2; si++) {
            const float s = si == 0 ? 1.0f : -1.0f;
            float sp[3] = {eye[0] + right[0] * clear * s, eye[1], eye[2] + right[2] * clear * s};
            float cp[3] = {eye[0] + fwd[0] * near_f + right[0] * near_w * s, eye[1] + fwd[1] * near_f,
                           eye[2] + fwd[2] * near_f + right[2] * near_w * s};
            const float side_need = clear - cast_seg(eye, sp) * clear;
            const float tc = cast_seg(eye, cp);
            const float corner_need = tc < 1.0f ? (1.0f - tc) * near_w + 10.0f : 0.0f;
            need[si] = std::max(side_need, corner_need);
        }
        float want = need[0] - need[1];   // + = move left
        if (need[0] > 0.0f && need[1] > 0.0f) want *= 0.5f;
        want = std::clamp(want, -clear, clear);
        if (fabsf(want) > fabsf(g_ots.side)) g_ots.side = want;            // away from the wall at once
        else g_ots.side += (want - g_ots.side) * (1.0f - expf(-5.0f * dt));  // ease back
        eye[0] -= right[0] * g_ots.side;
        eye[2] -= right[2] * g_ots.side;
    }
    if (getenv("SH4_LOG_CTRL") && rt_frame % 30 == 0)
        rt_log("SH4OTS f=%d yaw=%.2f pitch=%.2f dist=%.0f sh=%.0f side=%.0f near=%.1f casts=%d hits=%d head=%.2f",
               rt_frame, g_ots.yaw, g_ots.pitch, g_ots.dist, g_ots.shoulder, g_ots.side,
               MEM32(0x012E4160u) ? MEMF(MEM32(0x012E4160u) + 0x4Cu) : -1.0f, s_cast_count, s_cast_hits, MEMF(kMoveHead));

    float *m = g_ots.mat;
    m[0] = right[0]; m[1] = right[1]; m[2] = right[2]; m[3] = 0.0f;
    m[4] = up[0];    m[5] = up[1];    m[6] = up[2];    m[7] = 0.0f;
    m[8] = fwd[0];   m[9] = fwd[1];   m[10] = fwd[2];  m[11] = 0.0f;
    m[12] = eye[0];  m[13] = eye[1];  m[14] = eye[2];  m[15] = 1.0f;
    memcpy(GPTR(kCamWorld), m, sizeof(g_ots.mat));
    sh4_free_aim_frame();
}

// ---- Free aim (shoulder camera) ------------------------------------------------------------------
// SH4 aims by itself: when the weapon is readied, 0x005415E0 picks the NEAREST valid enemy (character
// list [0x00FCEFC0], next = [c+0x408]+0x2C, position +0x10, type +0x20), stores it as the lock-on target
// 0x010A115C (+ kind 0x010A1160 from 0x00537AA0) and turns Henry to it - so the shot went to whatever was
// closest, not where the player looked. With the shoulder camera the target is the enemy under the
// crosshair (camera ray), or none: SH4's own check 0x00541250 (enemy kind, alive, room range rules, line
// of sight; mode 2 = without its facing cone) decides what can be hit. Melee keeps SH4's nearest-enemy
// choice but only in front of the camera, so Henry no longer spins round to an enemy behind him.
namespace {
constexpr uint32_t kAimTarget = 0x010A115Cu, kAimTargetKind = 0x010A1160u, kWeaponId = 0x010A1164u;
bool s_xhair_on_target = false;
int s_free_aim_frame = -100;

bool gun_equipped(void) { const uint32_t w = MEM32(kWeaponId); return w == 0x10u || w == 0x11u; }   // pistol, revolver

bool sh4_target_valid(uint32_t c, float range2) {
    uint32_t r2;
    memcpy(&r2, &range2, 4);
    uint32_t args[2] = {r2, 2u};
    CamGuestGuard guard;
    g_eax = c;   // 0x00541250 takes the character in eax
    return guest_call(0x00541250u, 2, args, 0) != 0u;
}

// Gun: the enemy the camera ray passes through (vertical cylinder per enemy, ~2 deg of assist), nearest
// along the ray. Melee: the nearest valid enemy within 50 deg of the camera's heading.
uint32_t free_aim_pick(bool gun) {
    const float *m = g_ots.mat;
    const float o[3] = {m[12], m[13], m[14]}, d[3] = {m[8], m[9], m[10]};
    const uint32_t pl = MEM32(kPlayerPtr);
    if (!pl) return 0u;
    const float range2 = gun ? 2560000.0f : 640000.0f;   // SH4's own (0x005415E0): 1600 / 800 units
    uint32_t best = 0u;
    float best_k = 1e30f;
    uint32_t c = MEM32(0x00FCEFC0u);
    for (int n = 0; c && n < 64; n++) {
        const uint32_t dd = MEM32(c + 0x408u);
        if (!dd) break;
        const uint32_t next = MEM32(dd + 0x2Cu);
        const uint32_t type = MEM32(dd + 0x20u);
        const float px = MEMF(dd + 0x10u), py = MEMF(dd + 0x14u), pz = MEMF(dd + 0x18u);
        const bool valid = sh4_target_valid(c, range2);
        static const bool log_aim = getenv("SH4_LOG_AIM") != nullptr;   // dev
        if (log_aim) {
            const float dl2 = d[0] * d[0] + d[2] * d[2];
            const float t = dl2 > 1e-4f ? ((px - o[0]) * d[0] + (pz - o[2]) * d[2]) / dl2 : 0.0f;
            const float cx = o[0] + d[0] * t - px, cz = o[2] + d[2] * t - pz;
            rt_log("SH4AIMC f=%d %s c=%08X type=%u valid=%d t=%.0f miss=%.0f y=%.0f band=[%.0f %.0f] eye=(%.0f %.0f %.0f) dir=(%.2f %.2f %.2f)",
                   rt_frame, gun ? "gun" : "melee", c, type, valid ? 1 : 0, t, sqrtf(cx * cx + cz * cz), o[1] + d[1] * t,
                   py - (type == 10u ? 190.0f : 340.0f), py + 30.0f, o[0], o[1], o[2], d[0], d[1], d[2]);
        }
        if (valid) {
            if (gun) {
                const float h = type == 10u ? 190.0f : 340.0f;   // dogs low, others human height (Y is down)
                const float rad = type == 10u ? 95.0f : 65.0f;
                const float dl2 = d[0] * d[0] + d[2] * d[2];
                if (dl2 > 1e-4f) {
                    const float t = ((px - o[0]) * d[0] + (pz - o[2]) * d[2]) / dl2;
                    if (t > 0.0f) {
                        const float cx = o[0] + d[0] * t - px, cz = o[2] + d[2] * t - pz;
                        const float miss = sqrtf(cx * cx + cz * cz), assist = 0.035f * t;
                        const float y = o[1] + d[1] * t;
                        if (miss <= rad + assist && y >= py - h - assist && y <= py + 30.0f + assist && t < best_k) {
                            best = c;
                            best_k = t;
                        }
                    }
                }
                // Aiming down at an enemy on the floor (knocked down, crawling - its body lies flat, so the
                // upright cylinder above only covers one end of it): where the ray meets the floor under the
                // enemy, within a body length of it, counts too.
                if (d[1] > 0.08f) {   // looking down (Y is down)
                    const float tf = (py - o[1]) / d[1];
                    if (tf > 0.0f) {
                        const float fx = o[0] + d[0] * tf - px, fz = o[2] + d[2] * tf - pz;
                        const float lie = (type == 10u ? 120.0f : 150.0f) + 0.02f * tf;
                        if (fx * fx + fz * fz <= lie * lie && tf < best_k) { best = c; best_k = tf; }
                    }
                }
            } else {
                const float ex = px - MEMF(pl + 0x40u), ez = pz - MEMF(pl + 0x48u);
                const float dist = sqrtf(ex * ex + ez * ez);
                const float fl = sqrtf(d[0] * d[0] + d[2] * d[2]);
                const float cosang = (dist > 1.0f && fl > 1e-3f) ? (ex * d[0] + ez * d[2]) / (dist * fl) : 1.0f;
                if (cosang >= 0.64f && dist < best_k) { best = c; best_k = dist; }
            }
        }
        c = next;
    }
    return best;
}
}  // namespace

void sh4_ots_set_rig(const float v[6]) {
    for (int i = 0; i < 6; i++) s_rig[i] = v[i];
    rt_log("SH4OTS rig walk %.0f/%.0f/%.0f aim %.0f/%.0f/%.0f", v[0], v[1], v[2], v[3], v[4], v[5]);
}
// 3D sound: SH4 pans each sound by its direction from the camera (0x0056C860: position into the space of
// the camera matrix copy 0x00FD5AC0, then atan2; volume uses the distance to Henry). The shoulder camera sits ~110 units
// right of Henry, so his footsteps and nearby enemies came mostly from the left ear. With the shoulder
// camera the pan is taken from a point just behind Henry's head instead (same orientation), like modern
// third-person games. Returns the view matrix to use, or false to keep SH4's.
bool sh4_ots_audio_view(float out[16]) {
    if (!g_ots.active || g_ots.frame < rt_frame - 2) return false;
    // 0x00FD5AC0 is a copy of the camera's world matrix (rows right / up / forward / eye); SH4 inverts it.
    memcpy(out, GPTR(0x00FD5AC0u), 64);
    out[12] = s_aud_spine[0]; out[13] = s_aud_spine[1]; out[14] = s_aud_spine[2];
    return true;
}
bool sh4_free_aim_active(void) { return sh4_modern_mkb() && g_ots.active && g_ots.frame >= rt_frame - 2; }
bool sh4_crosshair_wanted(void) {
    return g_sh3_config.modern_hud && sh4_free_aim_active() && s_pose_held && gun_equipped() && !menus_open() &&
           MEM32(kStateTop) == 6u && rt_frame - s_free_aim_frame <= 3;
}
bool sh4_crosshair_on_target(void) { return s_xhair_on_target; }

// Wrapper of 0x005415E0 (target search). Returns true and sets *out when the shoulder camera decides.
bool sh4_free_aim_search(uint32_t *out) {
    if (!sh4_free_aim_active()) return false;
    *out = free_aim_pick(gun_equipped());
    return true;
}

// Every frame while a weapon is readied: Henry faces where the camera aims (SH4 only turns him toward a
// locked target, so with the camera swung round he kept facing the old way, or the camera), and with a
// gun SH4's lock-on target follows whatever is under the crosshair.
void sh4_free_aim_frame(void) {
    s_xhair_on_target = false;
    if (!sh4_free_aim_active() || !s_pose_held || MEM32(kStateTop) != 6u) return;
    const uint32_t pl = MEM32(kPlayerPtr);
    if (pl && (gun_equipped() || MEM32(kAimTarget) == 0u)) {
        const float dt = 1.0f / static_cast<float>(std::max<uint32_t>(static_cast<uint32_t>(MEM32(0x005D5248u)), 1u));
        // Face the point under the crosshair, not parallel to the camera: the camera sits ~0.5 m to Henry's
        // right, so a gun pointing along the camera's direction pointed left of the target ("shots don't go
        // straight"). Aim point = the locked enemy, else where the camera ray meets a wall (max ~16 m).
        float want_yaw = g_ots.yaw;
        {
            const float *m = g_ots.mat;
            float ax, az;
            const uint32_t tgt = gun_equipped() ? MEM32(kAimTarget) : 0u;
            const uint32_t td = tgt ? MEM32(tgt + 0x408u) : 0u;
            if (td) { ax = MEMF(td + 0x10u); az = MEMF(td + 0x18u); }
            else {
                const float reach = 3000.0f;
                const float a[3] = {m[12], m[13], m[14]}, b[3] = {m[12] + m[8] * reach, m[13] + m[9] * reach, m[14] + m[10] * reach};
                const float t = std::max(cast_seg(a, b), 0.1f);
                ax = a[0] + (b[0] - a[0]) * t;
                az = a[2] + (b[2] - a[2]) * t;
            }
            const float dx = ax - MEMF(pl + 0x40u), dz = az - MEMF(pl + 0x48u);
            if (dx * dx + dz * dz > 80.0f * 80.0f) want_yaw = atan2f(dx, dz);
        }
        // +0xA4 is the stance's facing (SH4 copies it into the body yaw +0x84 every frame).
        const float cur = MEMF(pl + 0xA4u);
        const float diff = wrap_pi(want_yaw - cur);
        const float step = std::clamp(diff, -14.0f * dt, 14.0f * dt);
        MEMF(pl + 0xA4u) = MEMF(pl + 0x84u) = wrap_pi(cur + step);
    }
    if (!gun_equipped()) {
        // Melee: SH4 keeps a lock until the enemy dies, so Henry kept turning to it after the camera swung
        // away. Re-pick when the locked enemy leaves the cone in front of the camera.
        const uint32_t cur_t = MEM32(kAimTarget);
        if (cur_t && pl) {
            const uint32_t dd = MEM32(cur_t + 0x408u);
            const float *m = g_ots.mat;
            const float ex = (dd ? MEMF(dd + 0x10u) : 0.0f) - MEMF(pl + 0x40u), ez = (dd ? MEMF(dd + 0x18u) : 0.0f) - MEMF(pl + 0x48u);
            const float dist = sqrtf(ex * ex + ez * ez), fl = sqrtf(m[8] * m[8] + m[10] * m[10]);
            const float cosang = (dist > 1.0f && fl > 1e-3f) ? (ex * m[8] + ez * m[10]) / (dist * fl) : 1.0f;
            if (!dd || cosang < 0.64f) {
                const uint32_t pick = free_aim_pick(false);
                uint32_t kind = 0u;
                if (pick) {
                    CamGuestGuard guard;
                    kind = guest_call(0x00537AA0u, 1, &pick, 0);
                }
                MEM32(kAimTarget) = pick;
                MEM32(kAimTargetKind) = kind;
            }
        }
        return;
    }
    s_free_aim_frame = rt_frame;
    const uint32_t pick = free_aim_pick(true);
    s_xhair_on_target = pick != 0u;
    if (MEM32(kAimTarget) == pick) return;
    uint32_t kind = 0u;
    if (pick) {
        CamGuestGuard guard;
        kind = guest_call(0x00537AA0u, 1, &pick, 0);
    }
    MEM32(kAimTarget) = pick;
    MEM32(kAimTargetKind) = kind;
    if (getenv("SH4_LOG_CTRL")) rt_log("SH4AIM f=%d target -> %08X kind=%u", rt_frame, pick, kind);
}

// 0x0055BE90 sets SH4's render view from a camera matrix. During attacks, messages and pickups SH4 can
// skip the camera step we hook (0x004F7080) and still apply its room camera (0x004EF7C0 -> called from
// 0x004EF7D9), so the fixed angle flashed in for a frame or two. While the shoulder camera is wanted
// that path always gets our matrix; event cameras (0x004EF7F0, 0x004F2D90, ...) keep SH4's view.
void sh4_collision_mesh_set(uint32_t mesh_va) {
    s_coll_mesh = mesh_va;
    s_coll_set_frame = rt_frame;
    static int logged = 0;
    if (logged < 400) { logged++; rt_log("SH4COLL f=%d mesh=%08X world=%u room=%u", rt_frame, mesh_va, MEM32(kWorld), MEM32(kWorld + 4u)); }
}

bool sh4_ots_override_view(uint32_t mat_va, uint32_t caller) {
    if (mat_va != 0x00FD5AC0u) return false;
    if (caller != 0x004EF7D9u && sh4_ots_keep_through_event()) {
        // SH4's frame mode 0x00FD5C20 = 1 (scripted moment: item close-ups, ghost attacks, examining something
        // new) without the cutscene letterbox: keep the shoulder camera like the Silent Hill 2 remake instead
        // of cutting to SH4's event camera and back (the camera "flipped" every few seconds in ghost fights).
        // A first-person event view still goes through (after_camera_publish sees SH4's eye at Henry's).
        if (g_ots.frame != rt_frame) sh4_ots_after_camera_publish();
        if (g_ots.active && g_ots.frame == rt_frame) {
            memcpy(GPTR(mat_va), g_ots.mat, sizeof(g_ots.mat));
            memcpy(GPTR(kCamWorld), g_ots.mat, sizeof(g_ots.mat));
            if (getenv("SH4_LOG_CAM") && g_ots.view_frame < rt_frame - 1)
                rt_log("SH4OTS f=%d holding through an event view from %08X (mode %u)", rt_frame, caller, MEM32(kFrameMode));
            g_ots.view_frame = rt_frame;
            return true;
        }
    }
    if (caller != 0x004EF7D9u) {   // an event/scripted camera: SH4's view this frame
        static uint32_t s_last_caller = 0;
        static int s_last_log = -1000;
        if (caller != s_last_caller || rt_frame - s_last_log > 90) {   // always on: traces camera bugs in playtests
            rt_log("SH4VIEW t=%.1f f=%d event view from %08X (ret2 %08X %08X %08X) ots=%d mode=%u", SDL_GetTicks() * 0.001, rt_frame, caller, MEM32(g_esp + 8u),
                   MEM32(g_esp + 12u), MEM32(g_esp + 16u), g_ots.active ? 1 : 0, MEM32(kFrameMode));
            s_last_caller = caller;
            s_last_log = rt_frame;
        }
        g_ots.event_cam_frame = rt_frame;
        return false;
    }
    if (!g_ots.active && !(g_ots.off_ms && SDL_GetTicks() - g_ots.off_ms < 1000u)) return false;
    if (g_ots.frame != rt_frame) {
        sh4_ots_after_camera_publish();   // follow Henry from here (decides on/off as usual)
        if (!g_ots.active || g_ots.frame != rt_frame) return false;
    }
    memcpy(GPTR(mat_va), g_ots.mat, sizeof(g_ots.mat));
    memcpy(GPTR(kCamWorld), g_ots.mat, sizeof(g_ots.mat));
    if (g_ots.view_frame != rt_frame - 1 && g_ots.view_frame != rt_frame && getenv("SH4_LOG_CAM"))
        rt_log("SH4OTS f=%d holding view through another camera path", rt_frame);
    g_ots.view_frame = rt_frame;
    return true;
}
// 0x0055BE50 sets the projection FOV: keep ours while our view is in place.
float sh4_ots_override_fov(float fov) {
    // (the event camera path sets the FOV before the view: last frame's hold counts too)
    return (g_ots.active && g_ots.view_frame >= rt_frame - 1 && g_ots.our_fov > 0.0f) ? g_ots.our_fov : fov;
}

void sh4_ots_after_cam_heading(void) {
    // 0x0052F260 returns the 2D movement input (+0 magnitude, +8 absolute heading taken from the
    // render camera = our OTS camera); the turn steps then set the player yaw from +8.
    uint32_t in = g_eax;
    uint32_t p = MEM32(kPlayerPtr);
    if (!g_ots.active || in < 0x00400000u || !p) return;
    float target;
    // Weapon readied: leave SH4's stance input alone (W/S step, turn keys side-step); facing the aim is
    // done in sh4_free_aim_frame. Steering this heading to the camera turned S into "walk forward".
    if (s_pose_held) return;
    if (s_kb_move) target = wrap_pi(g_ots.yaw + s_kb_move_angle);
    else if (MEMF(in) > 0.0f) target = MEMF(in + 8u);
    else return;
    // Turn the body toward the wanted direction quickly but not instantly (no 1-frame snaps).
    float frame_dt = 1.0f / static_cast<float>(std::max<uint32_t>(static_cast<uint32_t>(MEM32(0x005D5248u)), 1u));
    float cur = MEMF(p + 0x84u);
    float diff = wrap_pi(target - cur);
    float step = 11.0f * frame_dt;
    MEMF(in + 8u) = wrap_pi(cur + std::clamp(diff, -step, step));
}

