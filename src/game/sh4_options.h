#pragma once
// Silent Hill 4: The Room - Remaster options menu (HD menu ported from SH3: Definitive Edition).
// Open from the title screen's "Options", or anywhere with F1 / Back+Start on a controller.

void sh4_options_toggle(void);
bool sh4_options_open(void);
bool sh4_hud_wants_frame(void);
void sh4_hud_render(float vp_x, float vp_y, float vp_w, float vp_h);

// Title screen integration (see the sub_00528A50 wrapper in sh4_game.cpp).
void sh4_options_open_from_title(void);
bool sh4_options_from_title(void);             // menu was opened from the title "Options" item
void sh4_options_request_game_options(void);   // "Original Game Options" row was chosen
bool sh4_options_take_game_options_request(void);
