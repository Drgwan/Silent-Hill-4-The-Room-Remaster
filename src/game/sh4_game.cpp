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
bool modern_hud_wants_frame(void) { return sh4_hud_wants_frame(); }   // options menu, toasts, hint
void modern_render_hud(float x, float y, float w, float h) { sh4_hud_render(x, y, w, h); }

// Menus / overlays (definitive_ui.h)
bool modern_title_active(void) { return false; }
bool modern_boot_splash_active(void) { return false; }
bool modern_options_active(void) { return false; }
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
