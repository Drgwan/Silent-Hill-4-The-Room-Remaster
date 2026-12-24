// Silent Hill 2-style inventory: game data, native item moves, the I key and the Room 302 box.
// The menu itself is drawn by sh4_hd_options.cpp (modern_render_inventory_screen).
#include "sh4_inventory.h"
#include "sh4_options.h"
#include "sh4_controls.h"
#include "game_config.h"
#include "definitive_ui.h"
#include "../runtime/rt.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" void sub_004F6DF0(void);       // deposit carried slot -> box (cdecl slot), 0 = done
extern "C" void sub_004F6D70(void);       // withdraw box index -> carried (cdecl index), 0 = done
extern "C" void sub_00513840(void);
extern "C" void sub_00513840_gen(void);   // Room 302 box task tick
int sh4_language_index(void);

namespace {

constexpr uint32_t kCarried = 0x013D7B60u;   // 10 x 8
constexpr uint32_t kBox = 0x013D7BB0u;       // 136 x 8
constexpr uint32_t kBoxCount = 0x013D7FF0u;  // u16
constexpr int kBoxMax = 0x88;
constexpr uint32_t kItemTable = 0x005BFA80u; // {u32 id, u16 name msg, u16 desc msg} x 0x79
constexpr int kItemTableN = 0x79;
constexpr uint32_t kWeaponId = 0x010A1164u;
constexpr uint32_t kHp = 0x010A0F28u;
constexpr uint32_t kBarCursor = 0x0108EC84u; // u16 item bar cursor (slot)
constexpr uint32_t kBoxState = 0x0108EAE4u;  // box task state: 0 open, 1 browse, ..., 8 close
constexpr uint32_t kBoxSub = 0x0108EAE8u;

uint32_t guest_cdecl1_ret(void (*fn)(void), uint32_t arg) {
    g_esp -= 4u;
    MEM32(g_esp) = arg;
    g_esp -= 4u;
    MEM32(g_esp) = 0u;   // return address (popped by the callee's ret)
    fn();
    g_esp += 4u;         // caller cleans the argument
    return g_eax;
}

// ---- item text (message_item_msg_<lang>.bin, read from the game folder) ----------------------
struct ItemText { std::string name, desc, tag; };
std::unordered_map<int, ItemText> s_text;
int s_text_lang = -1;

void cp1252_to_utf8(unsigned c, std::string &out) {
    static const uint16_t k80[32] = {0x20AC, 0x003F, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                     0x2039, 0x0152, 0x003F, 0x017D, 0x003F, 0x003F, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                     0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x003F, 0x017E, 0x0178};
    unsigned u = (c >= 0x80u && c < 0xA0u) ? k80[c - 0x80u] : c;
    if (u < 0x80u) out += static_cast<char>(u);
    else if (u < 0x800u) { out += static_cast<char>(0xC0u | (u >> 6)); out += static_cast<char>(0x80u | (u & 0x3Fu)); }
    else {
        out += static_cast<char>(0xE0u | (u >> 12));
        out += static_cast<char>(0x80u | ((u >> 6) & 0x3Fu));
        out += static_cast<char>(0x80u | (u & 0x3Fu));
    }
}

// SH4 message text: each byte is inverted; ~b + 1 is the Windows-1252 character (~b == 0xFF is a
// space). ~b == 0 starts a 2-byte control: 0 = end, 2 = new line, others are colours / layout.
std::string decode_msg(const std::vector<uint8_t> &f, int k) {
    std::string out;
    size_t tab = 2u * static_cast<size_t>(9 + k);
    if (k < 0 || tab + 2u > f.size()) return out;
    size_t a = 16u + 2u * static_cast<size_t>(f[tab] | (f[tab + 1] << 8));
    a += 2u;   // per-message header
    for (size_t i = a; i < f.size() && out.size() < 1200u;) {
        unsigned y = static_cast<uint8_t>(~f[i]);
        if (y == 0u) {
            if (i + 1u >= f.size()) break;
            unsigned c = static_cast<uint8_t>(~f[i + 1u]);
            i += 2u;
            if (c == 0u) break;
            if (c == 2u) out += '\n';
            continue;
        }
        i++;
        if (y == 0xFFu) out += ' ';
        else if (y >= 0x1Fu) cp1252_to_utf8(y + 1u, out);
    }
    return out;
}

std::string trim(std::string s) {
    size_t a = s.find_first_not_of(" \n"), b = s.find_last_not_of(" \n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1u);
}

void load_text(void) {
    int lang = sh4_language_index();
    if (lang == s_text_lang && !s_text.empty()) return;
    s_text_lang = lang;
    s_text.clear();
    static const char kSuffix[6] = {'b', 'b', 'f', 'g', 'i', 's'};   // 0 Japanese / Arabic -> English text
    char suffix = (lang >= 1 && lang <= 5) ? kSuffix[lang] : 'b';
    char path[700];
    snprintf(path, sizeof(path), "%s\\data\\message_item_msg_%c.bin", rt_game_dir, suffix);
    FILE *fp = fopen(path, "rb");
    if (!fp && suffix != 'b') {
        snprintf(path, sizeof(path), "%s\\data\\message_item_msg_b.bin", rt_game_dir);
        fp = fopen(path, "rb");
    }
    if (!fp) { rt_log("SH4INV: item text not found (%s)", path); return; }
    std::vector<uint8_t> f;
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) f.insert(f.end(), buf, buf + n);
    fclose(fp);
    for (int i = 0; i < kItemTableN; i++) {
        uint32_t e = kItemTable + static_cast<uint32_t>(i) * 8u;
        int id = static_cast<int>(MEM32(e));
        if (id <= 0 || id > 0xFF) continue;
        ItemText t;
        t.name = trim(decode_msg(f, MEM16(e + 4u)));
        std::string d = decode_msg(f, MEM16(e + 6u));
        size_t nl = d.find('\n');
        std::string first = nl == std::string::npos ? d : d.substr(0, nl);
        size_t lb = first.find('['), rb = first.find(']');
        if (lb != std::string::npos && rb != std::string::npos && rb > lb) t.tag = first.substr(lb + 1u, rb - lb - 1u);
        std::string body = nl == std::string::npos ? std::string() : d.substr(nl + 1u);
        for (char &c : body) if (c == '\n') c = ' ';
        std::string clean;
        for (char c : body) if (!(c == ' ' && !clean.empty() && clean.back() == ' ')) clean += c;
        t.desc = trim(clean);
        if (t.name.empty()) continue;
        s_text[id] = std::move(t);
    }
    rt_log("SH4INV: %zu item names loaded (%s)", s_text.size(), path);
}

const ItemText *text_of(int id) {
    load_text();
    auto it = s_text.find(id);
    return it == s_text.end() ? nullptr : &it->second;
}

Sh4InvItem read_slot(uint32_t a, int index) {
    Sh4InvItem it;
    uint32_t d = MEM32(a);
    memcpy(&it.dur, &d, 4);
    it.count = MEM16(a + 4u);
    it.id = MEM8(a + 6u);
    it.index = index;
    return it;
}

// ---- I key / Use state ----
int s_direct_req_frame = -1000;
bool s_prev_i = true;
struct UseReq {
    bool pending = false;
    int slot = 0, id = 0;
    Uint64 t0 = 0;
} s_use;

uint32_t gc(uint32_t va, std::initializer_list<uint32_t> a) {
    uint32_t args[6] = {};
    int n = 0;
    for (uint32_t v : a) if (n < 6) args[n++] = v;
    return guest_call(va, n, args, 0);
}
uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

// SH4's item-use handler 0x00530130 for one slot, without its button checks: the same gate (player
// free, not busy) and the same per-item actions (heal + consume, equip, reload, Saint Medallion,
// Holy Candle, Sword of Obedience, Eileen's weapons). Returns false if the game would not use it now.
bool native_use(int slot) {
    const uint32_t pl = MEM32(0x00FD5BA0u);
    if (!pl || slot < 0 || slot >= 10) return false;
    const uint32_t st = MEM32(pl + 0x214u);
    if (MEM32(0x010A1914u) != 0u || st >= 100u) return false;
    if (gc(0x00537A50u, {}) != 0u) return false;
    if (gc(0x005328C0u, {}) == 0u && st != 99u) return false;
    const uint32_t s = static_cast<uint32_t>(slot);
    const int id = MEM8(kCarried + s * 8u + 6u);
    const int kind = static_cast<int>(gc(0x004F5E10u, {s}) & 0xFFu);
    const uint32_t world = MEM32(0x00FD5A90u);
    switch (kind) {
    case 1: {
        if (id >= 1 && id <= 3) return false;   // ammo is used by reloading
        const int type = static_cast<int>(gc(0x004F5600u, {static_cast<uint32_t>(id)}));
        if (type != 3) {
            if (type == 4) {
                if (id == 10) gc(0x0052D210u, {0u});
                else if (id == 11) gc(0x0052D290u, {0u});
                else {
                    // Nutrition Drink (type 4 is only ids 9..11): 40 / 28 / 22 by difficulty, as in 0x00530130.
                    uint32_t diff = gc(0x004F7640u, {});
                    float amount = diff < 2u ? 40.0f : (diff < 3u ? 28.0f : 22.0f);
                    gc(0x0052D1D0u, {0u, f2u(amount)});
                }
            }
            gc(0x00516E30u, {s});                                 // consume (+ the item bar's "used")
            gc(0x0056C9B0u, {0xA476u, 0x3F800000u, 0u, 0u, 1u});  // SH4's heal sound
            return true;
        }
        if (id == 5) { MEM32(0x010A19F8u) = 1u; return true; }   // Sword of Obedience
        if (id == 8) { gc(0x00516BE0u, {s}); gc(0x00536E20u, {0x10u, pl}); return true; }   // Saint Medallion
        MEM32(0x010A19F0u) = static_cast<uint32_t>(id);           // Holy Candle (placed by the game)
        return true;
    }
    case 3:   // the equipped gun: reload
        if (id == 0x10) {
            if (gc(0x004F5E90u, {}) == 3u && static_cast<int>(gc(0x004F5A80u, {s})) >= static_cast<int>(gc(0x004F5530u, {3u})))
                return false;
        } else if (id != 0x11) {
            return false;
        }
        if (gc(0x0053DED0u, {pl, static_cast<uint32_t>(id)}) != 0u) MEM32(pl + 0x214u) = 0x58u;
        return true;
    case 4:   // equip a weapon
        if ((st == 0u || st == 99u) && world != 1u && world != 10u && MEM32(pl + 0x220u) == 0u && MEM32(pl + 0x218u) == 0u &&
            MEM32(pl + 0x228u) == 0u && MEM32(pl + 0x3B0u) == 0u && gc(0x00544D80u, {static_cast<uint32_t>(id)}) == 0u) {
            gc(0x005440B0u, {MEM32(pl + 4u)});
            gc(0x005450D0u, {MEM32(pl + 4u), static_cast<uint32_t>(id)});
            MEM32(pl + 0x214u) = 0x62u;
            MEM32(pl + 0x23Cu) = 0u;
            MEM32(pl + 0x240u) = 0u;
            gc(0x00516B10u, {s});
            return true;
        }
        return false;
    case 5: {   // Eileen's weapons: give / take back
        if (gc(0x0044A0A0u, {}) == 0u) return false;
        uint32_t w = 0u;
        switch (id) { case 0x80: w = 1u; break; case 0x81: w = 5u; break; case 0x82: w = 2u; break; case 0x83: w = 3u; break; case 0x84: w = 4u; break; }
        if (gc(0x0044A130u, {}) == w) { gc(0x0044A160u, {0u}); gc(0x00516BD0u, {}); }
        else { gc(0x0044A160u, {w}); gc(0x00516BB0u, {static_cast<uint32_t>(id)}); }
        gc(0x00536E20u, {0x10u, pl});
        return true;
    }
    default:
        return false;
    }
}

}  // namespace

bool sh4_inventory_enabled(void) { return g_sh3_config.sh4_inventory_menu && sh4_hd_pause_enabled(); }

int sh4_inv_carried(Sh4InvItem out[10]) {
    int n = 0;
    for (int i = 0; i < 10; i++) {
        Sh4InvItem it = read_slot(kCarried + static_cast<uint32_t>(i) * 8u, i);
        if (it.id != 0) out[n++] = it;
    }
    return n;
}

int sh4_inv_storage(Sh4InvItem *out, int cap) {
    int cnt = std::min<int>(MEM16(kBoxCount), kBoxMax), n = 0;
    for (int i = 0; i < cnt && n < cap; i++) {
        Sh4InvItem it = read_slot(kBox + static_cast<uint32_t>(i) * 8u, i);
        if (it.id != 0) out[n++] = it;
    }
    return n;
}

const char *sh4_inv_item_name(int id) {
    const ItemText *t = text_of(id);
    if (t) return t->name.c_str();
    static char buf[24];
    snprintf(buf, sizeof(buf), "Item %02X", id);
    return buf;
}
const char *sh4_inv_item_desc(int id) { const ItemText *t = text_of(id); return t ? t->desc.c_str() : ""; }
const char *sh4_inv_item_tag(int id) { const ItemText *t = text_of(id); return t ? t->tag.c_str() : ""; }
bool sh4_inv_item_breakable(int id) { return id >= 0x13 && id <= 0x35; }
int sh4_inv_equipped_id(void) { return static_cast<int>(MEM32(kWeaponId) & 0xFFu); }
float sh4_inv_health(void) {
    float hp = MEMF(kHp);
    return (hp == hp) ? std::clamp(hp, 0.0f, 100.0f) : 100.0f;
}

int sh4_inv_store(int slot) {
    if (slot < 0 || slot >= 10) return 3;
    int id = MEM8(kCarried + static_cast<uint32_t>(slot) * 8u + 6u);
    if (id == 0) return 3;
    if (id == sh4_inv_equipped_id()) return 2;
    if (MEM16(kBoxCount) >= kBoxMax) return 1;
    uint32_t r = guest_cdecl1_ret(sub_004F6DF0, static_cast<uint32_t>(slot));
    rt_log("SH4INV store slot %d (item %02X) -> %u, box %u", slot, id, r, MEM16(kBoxCount));
    return r == 0u ? 0 : 1;
}

int sh4_inv_take(int index) {
    if (index < 0 || index >= MEM16(kBoxCount)) return 3;
    int id = MEM8(kBox + static_cast<uint32_t>(index) * 8u + 6u);
    if (id == 0) return 3;
    uint32_t r = guest_cdecl1_ret(sub_004F6D70, static_cast<uint32_t>(index));
    rt_log("SH4INV take box %d (item %02X) -> %u, box %u", index, id, r, MEM16(kBoxCount));
    return r == 0u ? 0 : 1;
}

void sh4_inv_request_use(int slot) {
    s_use = UseReq{};
    s_use.pending = true;
    s_use.slot = slot;
    s_use.id = (slot >= 0 && slot < 10) ? MEM8(kCarried + static_cast<uint32_t>(slot) * 8u + 6u) : 0;
    s_use.t0 = SDL_GetTicks();
    rt_log("SH4INV use: slot %d (item %02X)", slot, s_use.id);
}

int sh4_inv_use_kind(int slot) {
    if (slot < 0 || slot >= 10) return 0;
    const int id = MEM8(kCarried + static_cast<uint32_t>(slot) * 8u + 6u);
    if (id == 0 || (id >= 1 && id <= 3)) return 0;   // nothing / ammo
    return static_cast<int>(gc(0x004F5E10u, {static_cast<uint32_t>(slot)}) & 0xFFu);
}

bool sh4_inv_can_use_here(int slot) {
    const int kind = sh4_inv_use_kind(slot);
    const uint32_t world = MEM32(0x00FD5A90u);
    if (kind == 4 && (world == 1u || world == 10u)) return false;   // equip: not in Room 302 (0x00530130 case 4)
    return kind == 1 || kind == 3 || kind == 4 || kind == 5;
}

bool sh4_inv_take_direct_request(void) {
    if (rt_frame - s_direct_req_frame > 45) return false;
    s_direct_req_frame = -1000;
    return true;
}

void sh4_inventory_game_frame(void) {
    Uint64 now = SDL_GetTicks();
    // I opens the inventory in gameplay (Escape -> HD pause, which opens straight into it).
    bool i_down = dinput_key_down(SDL_SCANCODE_I);
    if (i_down && !s_prev_i && sh4_inventory_enabled() && !s_use.pending && sh4_player_control_active() &&
        MEM32(0x01079C24u) == 0u && MEM32(0x01079B8Cu) == 0u &&   // not in a cutscene
         !sh4_inventory_ui_active()) {
        s_direct_req_frame = rt_frame;
        sh4_ui_tap_key(0x01u);   // Escape
    }
    s_prev_i = i_down;

    // Use / Equip: once Henry is back in control (menu closed), the game's own use code runs for that slot.
    if (!s_use.pending) return;
    if (now - s_use.t0 > 4000u) { rt_log("SH4INV use: Henry never got control back"); s_use.pending = false; return; }
    if (now - s_use.t0 < 120u || !sh4_player_control_active()) return;
    s_use.pending = false;
    if (MEM8(kCarried + static_cast<uint32_t>(s_use.slot) * 8u + 6u) != s_use.id) { rt_log("SH4INV use: slot changed"); return; }
    bool ok = native_use(s_use.slot);
    rt_log("SH4INV use: item %02X slot %d -> %s (hp %.1f, weapon %02X)", s_use.id, s_use.slot, ok ? "used" : "not now",
           MEMF(kHp), sh4_inv_equipped_id());
}


// ---- item pictures ------------------------------------------------------------------------------
// SH4's icon table (exe data 0x005C0125, 5-byte entries {id, cell, atlas, atlas, ?}; cell 0xFF = none)
// says where each item sits in data\item_l.bin (5 atlases x 20 cells of 96x96, 5 per row).
uint64_t d3d12_get_item_atlas_tex(int k);

bool sh4_inv_item_picture(int id, uint64_t *out_tex, float out_uv[4]) {
    static int s_tex[256], s_cell[256];
    static bool s_init = false;
    if (!s_init) {
        s_init = true;
        for (int i = 0; i < 256; i++) s_tex[i] = s_cell[i] = -1;
        int n = 0, prev = 0;
        for (uint32_t a = 0x005C0125u; a < 0x005C0125u + 5u * 0x78u; a += 5u) {   // 0x78 entries
            int iid = MEM8(a), cell = MEM8(a + 1u), atlas = MEM8(a + 2u);
            if (iid == 0) break;
            prev = iid;
            n++;
            if (cell < 20 && atlas < 5 && s_tex[iid] < 0) { s_tex[iid] = atlas; s_cell[iid] = cell; }
        }
        rt_log("SH4INV: item picture table read (%d entries, last id %02X)", n, prev);
    }
    if (id <= 0 || id > 255 || s_tex[id] < 0) return false;
    uint64_t t = d3d12_get_item_atlas_tex(s_tex[id]);
    if (!t) return false;
    *out_tex = t;
    const float c = 96.0f / 512.0f;
    out_uv[0] = static_cast<float>(s_cell[id] % 5) * c;
    out_uv[1] = static_cast<float>(s_cell[id] / 5) * c;
    out_uv[2] = out_uv[0] + c;
    out_uv[3] = out_uv[1] + c;
    return true;
}

// ---- Room 302 box: the inventory replaces SH4's box screen --------------------------------------
// Task 0x00513840 runs the box screen (state 0x0108EAE4: 0 open, 1 browse, 2..7 sub-screens, 8 close,
// then 0x0108EB00 = done). SH4 opens it (state 0); while it browses, the inventory takes over; Back
// sends SH4 to its own close state.
extern "C" void sub_00513840(void) {
    static bool s_ours = false;
    if (!sh4_inventory_enabled()) { s_ours = false; sub_00513840_gen(); return; }
    if (MEM32(kBoxState) == 1u) {
        if (!s_ours) { s_ours = true; sh4_inventory_ui_open(SH4INV_BOX); }
        int sfx = 0, use = -1;
        int r = sh4_inventory_ui_tick(&sfx, &use);
        if (sfx) sh4_play_ui_sound(sfx);
        if (r == SH4INV_RUNNING) {
            // SH4's browse screen must not run, but its per-frame input bookkeeping must (0x00405890 and the
            // edge reads at the top of 0x00513660) - skipping it left a stale key edge that ate the first
            // E press after closing. State 9 is a no-op in 0x00513660's switch.
            MEM32(kBoxState) = 9u;
            sub_00513840_gen();
            MEM32(kBoxState) = 1u;
            return;
        }
        s_ours = false;
        MEM32(kBoxState) = 8u;   // SH4's own close
        MEM32(kBoxSub) = 0u;
    }
    sub_00513840_gen();
}
