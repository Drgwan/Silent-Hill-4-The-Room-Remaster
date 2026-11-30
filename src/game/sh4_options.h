#pragma once
// Silent Hill 4: The Room - Remaster options menu (in-game overlay).
// Open/close: F1 on keyboard, Back/View + Start on a controller.

void sh4_options_toggle(void);
bool sh4_options_open(void);
bool sh4_hud_wants_frame(void);
void sh4_hud_render(float vp_x, float vp_y, float vp_w, float vp_h);
