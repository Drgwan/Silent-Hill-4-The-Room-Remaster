#pragma once
#include <cstdint>
// Silent Hill 4: The Room - Remaster options menu (HD menu ported from SH3: Definitive Edition).
// Opened from the title screen's "Options" and from the HD pause menu (Escape / Start in game).

void sh4_options_toggle(void);
bool sh4_options_open(void);
bool sh4_hud_wants_frame(void);
void sh4_hud_render(float vp_x, float vp_y, float vp_w, float vp_h);

// Title screen integration (see the sub_00528A50 wrapper in sh4_game.cpp).
void sh4_options_open_from_title(void);
void sh4_options_open_from_pause(void);
bool sh4_options_from_title(void);             // opened from a game menu (title or pause): offer "Original Game Options"
void sh4_options_request_game_options(void);   // "Original Game Options" row was chosen
bool sh4_options_take_game_options_request(void);

// HD pause menu (sh4_hd_options.cpp), driven by the wrapped SH4 pause tick in sh4_game.cpp.
bool sh4_hd_pause_enabled(void);
int sh4_pause_tick(bool map_enabled, int *out_sfx);
void sh4_play_ui_sound(int id);   // SH4 UI sound (sh4_game.cpp)

// HD title screen (sh4_hd_options.cpp), driven by the wrapped SH4 title state / menu tick.
void sh4_title_state_frame(uint32_t sub, float native_black, bool attract);
int sh4_title_menu_input(int mode, int count, const char *const *labels, const bool *enabled, int selected,
                         int *out_idx, bool *out_input);
void sh4_title_note_options_open(void);
void sh4_boot_warning_frame(float native_black);   // HD boot warning (slide 2 of 0x00518E30)

// HD save / load screen (sh4_hd_options.cpp; slot data read from SH4 memory in sh4_game.cpp)
struct Sh4SlotInfo { bool used; int location; uint32_t time; int difficulty; int saves; };
Sh4SlotInfo sh4_save_slot_info(uint32_t mode, int slot);
bool sh4_saveload_active(void);
int sh4_saveload_list_frame(bool save_mode, uint32_t mode, int top, int cur, bool *click, bool *back);
int sh4_saveload_yn_frame(int yn, int kind, bool *click);   // kind 0 overwrite, 1 delete?, 2 other
void sh4_saveload_status_frame(int status);
void sh4_saveload_hold_frame(bool closing);
