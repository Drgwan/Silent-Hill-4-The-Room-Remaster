#pragma once
#include <cstdint>
// Silent Hill 4 modern mouse & keyboard controls (sh4_controls.cpp).

bool sh4_modern_mkb(void);                 // Modern layout + mouse look (option "Mouse & Keyboard")
bool sh4_first_person(void);               // Room 302 (world 1)
bool sh4_player_control_active(void);      // in game, player has control, no menus
void sh4_controls_frame(void);             // once per frame (end of frame)
void sh4_controls_note_tp_turn(void);
void sh4_controls_note_ctrl(void);            // a player control step ran this frame
bool sh4_fg_gameplay_now(void);               // frame generation allowed (gameplay, not cutscene/text)
float sh4_controls_take_cam_pitch(void);   // third-person mouse pitch for the camera
void sh4_controls_remap_keyboard(uint8_t *keys, uint32_t size);
bool sh4_ots_active(void);
bool sh4_ots_override_view(uint32_t mat_va, uint32_t caller);
void sh4_collision_mesh_set(uint32_t mesh_va);
// Free aim with the shoulder camera (sh4_controls.cpp): target search 0x005415E0 wrapper, per-frame
// lock-on follow, crosshair state for the HUD.
bool sh4_free_aim_active(void);
void sh4_ots_set_rig(const float v[6]);   // dev: live framing values
bool sh4_free_aim_search(uint32_t *out);
void sh4_free_aim_frame(void);
bool sh4_crosshair_wanted(void);
bool sh4_crosshair_on_target(void);   // SH4 set up the room collision mesh (0x00561A20)
float sh4_ots_override_fov(float fov);                 // over-the-shoulder camera in control this frame
void sh4_ots_frame_end(void);              // end of frame: release the OTS camera/FOV when it stopped running
void sh4_ots_after_camera_publish(void);   // after 0x004F7080 (camera matrix published)
void sh4_ots_after_cam_heading(void);      // after 0x0052F260 (2D movement input / heading)
bool sh4_item_bar_visible(void);
void sh4_controls_pad_item_keys(uint8_t *k, uint32_t size);   // pad -> SH4 item bar keys (after injection)           // SH4's item bar is on screen
void sh4_ui_tap_key(uint8_t dik);         // HD menus: press a DirectInput key once (next frames)
void sh4_controls_remap_pad(uint8_t *btn, int16_t *axes);   // modern controller layout (12 DI buttons, raw LX LY RX RY)
void sh4_controls_analog_words(int16_t *turn, int16_t *move, int16_t *cam_x, int16_t *cam_y);   // after 0x00407480
