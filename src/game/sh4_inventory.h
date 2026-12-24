#pragma once
#include <cstdint>
// Silent Hill 2-style inventory (sh4_inventory.cpp = game data / native calls, UI in sh4_hd_options.cpp).
// SH4 keeps Henry's 10 carried slots at 0x013D7B60 and the Room 302 box at 0x013D7BB0 (136 slots,
// count 0x013D7FF0); every slot is {float durability, u16 count, u8 item id, u8 flags}. Item names and
// descriptions come from the game's own message_item_msg_<lang>.bin through its item table 0x005BFA80.

struct Sh4InvItem {
    int id = 0;          // SH4 item id (0x10 pistol, 0x12 steel pipe, ...)
    int count = 0;
    float dur = 1.0f;    // durability (golf clubs / breakable weapons), 1 = new
    int index = 0;       // carried slot (0..9) or storage index
};

bool sh4_inventory_enabled(void);              // option "Inventory Menu" (and the HD pause style)
int sh4_inv_carried(Sh4InvItem out[10]);       // carried items in slot order; returns how many
int sh4_inv_storage(Sh4InvItem *out, int cap); // items in the box; returns how many
const char *sh4_inv_item_name(int id);         // UTF-8 (game text; English fallback)
const char *sh4_inv_item_desc(int id);         // UTF-8 description body (no title line)
const char *sh4_inv_item_tag(int id);          // "weapon", "ammo", ... or ""
bool sh4_inv_item_breakable(int id);           // shows a durability bar
int sh4_inv_equipped_id(void);                 // weapon in Henry's hands (0 = none)
float sh4_inv_health(void);                    // 0..100
// Moves (game thread, only while the game is paused in the menu). Return 0 = done, otherwise a
// reason: 1 = the other side is full, 2 = equipped weapon, 3 = nothing there.
int sh4_inv_store(int carried_slot);
int sh4_inv_take(int storage_index);
// "Use / Equip": the menu closes, then SH4's own item bar opens on that slot and uses it.
void sh4_inv_request_use(int carried_slot);
bool sh4_inv_item_picture(int id, uint64_t *out_tex, float out_uv[4]);   // the game's own item picture
int sh4_inv_use_kind(int carried_slot);
bool sh4_inv_can_use_here(int carried_slot);   // false: weapon in Room 302, or nothing to use        // SH4 use kind: 0 none (ammo/empty), 1 item, 2 key item, 3 equipped gun, 4 weapon, 5 Eileen weapon
// I key (gameplay): asks the HD pause to open straight into the inventory.
bool sh4_inv_take_direct_request(void);
void sh4_inventory_game_frame(void);           // end of every frame (sh4_game.cpp)

// UI side (sh4_hd_options.cpp)
enum Sh4InvMode { SH4INV_FROM_PAUSE = 0, SH4INV_DIRECT = 1, SH4INV_BOX = 2 };
enum Sh4InvResult { SH4INV_RUNNING = -1, SH4INV_BACK = 0, SH4INV_USE = 1 };
void sh4_inventory_ui_open(int mode);
int sh4_inventory_ui_tick(int *out_sfx, int *out_use_slot);   // game thread, every frame while open
bool sh4_inventory_ui_active(void);
float sh4_inventory_ui_blur(void);               // backdrop blur while open in the box (no pause blur)
void modern_render_inventory_screen(float vp_x, float vp_y, float vp_w, float vp_h);
