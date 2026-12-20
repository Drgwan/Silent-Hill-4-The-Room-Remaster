#pragma once
// Photo mode (sh4_photo.cpp): opened from the HD pause menu; the game stands still, the camera flies free.
void sh4_photo_request(void);       // pause menu "Photo Mode": starts once the game is back in normal play
bool sh4_photo_active(void);
void sh4_photo_note_fov(float fov);   // the FOV SH4 just applied (photo mode starts with it)
bool sh4_photo_frame_step(void);    // from the 0x004EF980 wrapper: true = photo mode ran this frame instead
void sh4_photo_mouse(float dx, float dy);
bool sh4_photo_hides_hud(void);
int sh4_photo_frames_since_end(void);
void sh4_photo_render_ui(float vp_x, float vp_y, float vp_w, float vp_h);
