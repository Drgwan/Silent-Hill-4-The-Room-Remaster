// Silent Hill 4: The Room — game layer.
//
// This file owns everything game-specific the engine calls into: init, the
// manual-override table for lifted functions, and the "modern" feature hooks
// declared in definitive_edition.h / definitive_ui.h.
//
// Boot milestone: all modern features report "inactive" so the engine runs the
// original game untouched. Each feature is switched on here as it is ported
// (see PORTING.md). The SH3 implementation is kept in reference/sh3_game/.
#include "../runtime/rt.h"
#include "game_config.h"
#include "game_addrs.h"
#include "definitive_edition.h"
#include "definitive_ui.h"
#include "sh4_options.h"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static bool g_in_options_menu = false;
bool game_in_options_menu(void) { return g_in_options_menu; }

// Lifted functions replaced by hand-written code (src/recomp/manual_overrides.c).
extern "C" void sub_00413880(void);   // FMV open via DirectShow -> skip (see manual_overrides.c)

extern "C" recomp_func_t recomp_lookup_manual(uint32_t va) {
    switch (va) {
    case 0x00413880u: return sub_00413880;
    default: return nullptr;
    }
}

// ---- Title screen: "Options" opens the Remaster HD options menu -----------------
// 0x00528A50 is the title main-menu tick. It returns the index of the confirmed item
// (or -1). Items live at 0x00655138 (16 bytes each); +4 is the state the item leads to
// (6 New Game/Continue, 4 Load, 5 Options, 7 Exit). The cursor is at 0x00655198.
extern "C" void sub_00528A50_gen(void);

static constexpr uint32_t kTitleItems       = 0x00655138u;
static constexpr uint32_t kTitleItemStride  = 16u;
static constexpr uint32_t kTitleStateOptions = 5u;
static constexpr uint32_t kTitleConfirmFlag = 0x01093A57u;  // set by the tick on confirm
static constexpr uint32_t kTitleIdleTimer   = 0x010928A4u;  // attract-mode countdown (frames)

static int title_options_index(void) {
    for (int i = 0; i < 8; i++) {
        uint32_t e = kTitleItems + static_cast<uint32_t>(i) * kTitleItemStride;
        if (MEM32(e) == 0u) break;
        if (MEM32(e + 4u) == kTitleStateOptions) return i;
    }
    return -1;
}

extern "C" void sub_00528A50(void) {
    if (sh4_options_open()) {
        // HD menu is up over the title: keep the title idle and stop the attract-mode
        // countdown so the intro movie doesn't start behind the menu.
        if (static_cast<int32_t>(MEM32(kTitleIdleTimer)) < 600) MEM32(kTitleIdleTimer) = 600u;
        g_eax = 0xFFFFFFFFu;
        g_esp += 4u;  // ret
        return;
    }
    if (sh4_options_take_game_options_request()) {
        // "Original Game Options" chosen in the HD menu: confirm the title's Options item.
        int idx = title_options_index();
        if (idx >= 0) {
            MEM8(kTitleConfirmFlag) = 1u;
            g_eax = static_cast<uint32_t>(idx);
            g_esp += 4u;  // ret
            return;
        }
    }
    uint8_t confirm_before = MEM8(kTitleConfirmFlag);
    sub_00528A50_gen();
    int32_t sel = static_cast<int32_t>(g_eax);
    if (sel >= 0 && sel == title_options_index()) {
        MEM8(kTitleConfirmFlag) = confirm_before;
        g_eax = 0xFFFFFFFFu;   // title stays put; the HD menu takes over
        sh4_options_open_from_title();
    }
}

extern "C" void sh4_movie_open_skipped(uint32_t player_va, uint32_t path_va) {
    const char *path = path_va ? GSTR(path_va) : "?";
    rt_log("FMV skipped (DirectShow playback not implemented yet): player=0x%08X path=%s", player_va, path);
    rt_show_toast("Cutscene movie skipped - FMV playback coming soon");
}

void game_init(void) {
    rt_log("game_init (SH4): display=%ux%u render=%ux%u screen_mode=%d vsync=%d fps_cap=%d",
           g_sh3_config.default_game_w, g_sh3_config.default_game_h,
           g_sh3_config.render_res_w, g_sh3_config.render_res_h,
           g_sh3_config.screen_mode, g_sh3_config.vsync ? 1 : 0, g_sh3_config.fps_cap);
}

// ---------------------------------------------------------------------------
// Modern feature state queried by the engine. All inactive at the boot
// milestone: the engine then behaves exactly like the original game.
// ---------------------------------------------------------------------------

// Gameplay / camera (definitive_edition.h)
bool modern_in_active_gameplay(void) { return false; }
bool modern_camera_active(void) { return false; }      // OTS camera
bool modern_keys_active(void) { return false; }        // modern KB/M scheme
bool modern_is_aiming(void) { return false; }
bool modern_pad_sprint_active(void) { return false; }
bool modern_want_2d_movement(void) { return false; }   // analog 2D movement
bool modern_hud_wants_frame(void) {
    // Dev/reverse-engineering aid: SH4_DUMP_FRAMES="600,900" dumps guest .data/.bss
    // (0x005D5000-0x00FDE000) to SH4_DUMP_DIR\dump_<frame>.bin at those frames.
    static const char *dump_frames = getenv("SH4_DUMP_FRAMES");
    if (dump_frames) {
        char key[16];
        snprintf(key, sizeof(key), "%d", rt_frame);
        const char *p = dump_frames;
        size_t kl = strlen(key);
        while ((p = strstr(p, key)) != nullptr) {
            bool start_ok = (p == dump_frames) || p[-1] == ',';
            bool end_ok = p[kl] == '\0' || p[kl] == ',';
            if (start_ok && end_ok) {
                const char *dir = getenv("SH4_DUMP_DIR");
                char path[512];
                snprintf(path, sizeof(path), "%s\\dump_%05d.bin", dir ? dir : ".", rt_frame);
                if (FILE *f = fopen(path, "wb")) {
                    fwrite(GPTR(0x005D5000u), 1, 0x00FDE000u - 0x005D5000u, f);
                    fclose(f);
                    rt_log("dumped guest data to %s", path);
                }
                break;
            }
            p += kl;
        }
    }
    return sh4_hud_wants_frame();   // options menu, toasts, hint
}
void modern_render_hud(float x, float y, float w, float h) { sh4_hud_render(x, y, w, h); }

// Menus / overlays (definitive_ui.h)
bool modern_title_active(void) { return false; }
bool modern_boot_splash_active(void) { return false; }
// modern_options_active(): sh4_hd_options.cpp (HD options menu)
bool classic_options_overlay_active(void) { return false; }
bool classic_definitive_options_active(void) { return false; }
bool modern_pause_menu_active(void) { return false; }
float modern_pause_blur_strength(void) { return 0.0f; }
bool modern_inventory_active(void) { return false; }
float modern_inventory_blur_strength(void) { return 0.0f; }
bool modern_can_snapshot_world_bg(void) { return false; }
bool modern_saveload_active(void) { return false; }
bool modern_subtitle_active(void) { return false; }
bool modern_choice_prompt_active(void) { return false; }
