#include <unordered_set>
#include <cstdlib>
#include <unordered_map>
#include <mutex>
#include <vector>
#include <string>
#include <algorithm>
// Silent Hill 4: The Room — game layer.
//
// This file owns everything game-specific the engine calls into: init, the
// manual-override table for lifted functions, and the "modern" feature hooks
// declared in definitive_edition.h / definitive_ui.h.
//
// Boot milestone: all modern features report "inactive" so the engine runs the
// original game untouched. Each feature is switched on here as it is ported
// (see PORTING.md). The SH3 implementation is kept in reference/sh3_game/.
#include <SDL3/SDL.h>
#include "../runtime/rt.h"
#include "game_config.h"
#include "game_addrs.h"
#include "sh4_photo.h"
#include "definitive_edition.h"
#include "definitive_ui.h"
#include "sh4_options.h"
#include "sh4_controls.h"
#include "sh4_inventory.h"
bool dx_is_scene_3d_eligible(void);   // d3d12_shader.cpp

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cstdlib>
#include <cstring>

static bool g_in_options_menu = false;
bool game_in_options_menu(void) { return g_in_options_menu; }

// Lifted functions replaced by hand-written code (src/recomp/manual_overrides.c).
extern "C" void sub_00413880(void);   // FMV open -> native playback (sh4_movie.cpp)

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

extern "C" void sub_004F8E90_gen(void);
extern "C" void sub_004F8A30_gen(void);
extern "C" void sub_00521100(void);   // map available?
extern "C" void sub_0056CC40(void);   // play UI sound (cdecl, 1 arg)

static constexpr uint32_t kPauseCursor   = 0x0107BF68u;
static constexpr uint32_t kMenuScreen    = 0x0107BF54u;
static constexpr uint32_t kKeyConfirm    = 0x005FF28Cu;   // read by 0x00405490 (==1 and prev==0)
static constexpr uint32_t kKeyConfirmPrv = 0x005FF2BCu;
static constexpr uint32_t kKeyCancel     = 0x005FF290u;   // read by 0x004054B0
static constexpr uint32_t kDlgState      = 0x0108CF60u;   // yes/no dialog: 4 = answered
static constexpr uint32_t kDlgChoice     = 0x0108CF90u;   // 1 = No

static uint32_t guest_call0(void (*fn)(void)) {
    g_esp -= 4u;
    MEM32(g_esp) = 0u;   // return address (popped by the callee's ret)
    fn();
    return g_eax;
}
static void guest_cdecl1(void (*fn)(void), uint32_t arg) {
    g_esp -= 4u;
    MEM32(g_esp) = arg;
    g_esp -= 4u;
    MEM32(g_esp) = 0u;
    fn();
    g_esp += 4u;         // caller cleans the argument
}
void sh4_play_ui_sound(int id) { if (id > 0) guest_cdecl1(sub_0056CC40, static_cast<uint32_t>(id)); }


// ---- Frame rate ----------------------------------------------------------------------
// SH4 is written against a frame-rate variable: 0x005D5248 (int, set to 30 by device init;
// read via 0x0055AE50 / frame time 0x0055AE60, ~640 call sites). The main loop paces frames with
// a QPC period 0x00610DDC = QueryPerformanceFrequency (0x013DC398) / 30. 0x0055ABF0 runs at the
// end of every frame, right before the loop schedules the next one.
extern "C" void sub_0055ABF0_gen(void);
static uint32_t s_game_fps = 30u;
uint32_t sh4_game_fps(void) { return s_game_fps; }
// 30 / frame rate: scales SH4's hard-coded per-frame steps (see apply_hooks.py FRAME_STEP_PATCHES).
extern "C" float sh4_frame_step_scale(void) {
    uint32_t r = MEM32(0x005D5248u);
    return (r >= 10u && r <= 1000u) ? 30.0f / static_cast<float>(r) : 1.0f;
}

uint32_t sh4_display_hz(void) {   // refresh rate of the monitor the game window is on
    static uint32_t hz = 0;
    static Uint64 checked = 0;
    Uint64 now = SDL_GetTicks();
    if (!hz || now - checked > 2000u) {
        checked = now;
        DEVMODEW dm = {};
        dm.dmSize = sizeof(dm);
        hz = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1u ? dm.dmDisplayFrequency : 60u;
    }
    return hz;
}
static int s_dev_fps = 0;   // dev: SH4_KEYFILE "fps <n>" switches the game rate live (A/B speed checks)
static uint32_t sh4_wanted_fps(void) {
    if (s_dev_fps >= 30 && s_dev_fps <= 240) return static_cast<uint32_t>(s_dev_fps);
    static int env = -1;
    if (env < 0) {
        const char *e = getenv("SH4_GAME_FPS");
        env = e ? atoi(e) : 0;
    }
    if (env >= 30 && env <= 240) return static_cast<uint32_t>(env);   // dev: any rate
    if (!kSh4HighFpsEnabled) return 30u;                               // parked (see game_config.h)
    const int gf = g_sh3_config.game_fps;
    uint32_t want = gf >= 60 ? 60u : 30u;   // 60 max: frame generation takes it to 120
    // SH4 advances a fixed step per frame: with VSync the game can only run as fast as the display,
    // so never ask for more frames than the monitor shows (the game would slow down instead).
    if (g_sh3_config.vsync && want > 30u) {
        uint32_t hz = sh4_display_hz();
        if (hz >= 50u && want > hz + 1u) want = (hz >= 240u) ? 240u : (hz >= 144u) ? 144u : (hz >= 120u) ? 120u : 60u;
    }
    return want;
}

// ---- Player control probes (dev, SH4_LOG_CTRL=1) ------------------------------------
extern "C" void sub_0052D710_gen(void);
extern "C" void sub_0052DBD0_gen(void);
extern "C" void sub_00534590_gen(void);
extern "C" void sub_00534620_gen(void);
static int s_ctrl_calls[4];
extern "C" void sub_00571130_gen(void);
extern "C" void sub_00570F30_gen(void);
extern "C" void sub_00570590_gen(void);
static int s_sl_task_frame = -100;
static uint32_t s_sl_save_sub = 0xFFFFFFFFu;
// SH4's own menu-mouse flags (0x00405850 "mouse moved" / 0x00405760 rect hit tests) target the original
// layout; while the HD screen is up they are cleared around SH4's input so only our hit boxes count.
struct Sh4MenuMouseMute {
    uint32_t a, b;
    bool on;
    explicit Sh4MenuMouseMute(bool enable) : a(MEM32(0x005FF270u)), b(MEM32(0x005FF274u)), on(enable) {
        if (on) { MEM32(0x005FF270u) = 0u; MEM32(0x005FF274u) = 0u; }
    }
    ~Sh4MenuMouseMute() { if (on) { MEM32(0x005FF270u) = a; MEM32(0x005FF274u) = b; } }
};
// ---- SH4 sound settings (BGM / SE volume, 0..10) ------------------------------------------------
// SH4 keeps its options at 0x01091AD0 (loaded with the save file's system data by 0x00524470) and
// applies them in 0x00524320: BGM byte 0x01091ADD -> 0x0056D3A0(vol * 0.1f), SE byte 0x01091ADE ->
// 0x0056C470(vol * 0.1f). The HD menu writes the same bytes; the ini keeps a copy so the HD value
// wins when SH4 reloads its settings, while changes made in SH4's own Options screen are adopted.
static constexpr uint32_t kSh4OptBgm = 0x01091ADDu, kSh4OptSe = 0x01091ADEu;
static int s_sh4_opt_menu_frame = -100;
static int s_known_bgm = -1, s_known_se = -1;
static void sh4_apply_volume(uint32_t fn, int v) {
    float f = static_cast<float>(std::clamp(v, 0, 10)) * 0.1f;
    uint32_t bits;
    memcpy(&bits, &f, 4);
    guest_call(fn, 1, &bits, 0);
}
int sh4_audio_volume(int which) { return std::clamp(static_cast<int>(MEM8(which ? kSh4OptSe : kSh4OptBgm)), 0, 10); }
void sh4_audio_set_volume(int which, int v) {
    v = std::clamp(v, 0, 10);
    MEM8(which ? kSh4OptSe : kSh4OptBgm) = static_cast<uint8_t>(v);
    if (which) { g_sh3_config.sh3_sfx_volume = v; s_known_se = v; sh4_apply_volume(0x0056C470u, v); }
    else { g_sh3_config.sh3_music_volume = v; s_known_bgm = v; sh4_apply_volume(0x0056D3A0u, v); }
}
static constexpr uint32_t kSh4OptSubtitles = 0x01091AE2u;   // read live through 0x00525480
int sh4_language_index(void) { return MEM8(0x01091AE1u); }   // 0 Japanese, 1 English, 2 French, 3 German, 4 Italian, 5 Spanish

// ---- Languages --------------------------------------------------------------------------------------
// SH4 keeps its text language in option byte 0x01091AE1 (valid 1..5; the config loader 0x00524630 resets
// anything else to English) and loads data\message_*_<b|f|g|i|s>.bin by it. Arabic is the community
// translation by the "Al-Hulm Al-Mutajaddid" team (etrdream.com): it replaces the English files and the
// font page fontdata_kr.bin. The remaster never overwrites game files: with Arabic selected, any data file
// that exists under languages\arabic\data\ is opened from there instead.
static constexpr uint32_t kSh4OptLanguage = 0x01091AE1u;
static int s_arabic_installed = -1;
bool sh4_arabic_installed(void) {
    if (s_arabic_installed < 0) {
        char p[512];
        rt_path("languages\\arabic\\data\\message_common_eu.bin", p, sizeof(p));
        DWORD a = GetFileAttributesA(p);
        s_arabic_installed = (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
        rt_log("SH4: Arabic translation %s (%s)", s_arabic_installed ? "found" : "not installed", p);
    }
    return s_arabic_installed == 1;
}
static bool sh4_arabic_active(void) { return g_sh3_config.sh4_language == 9 && sh4_arabic_installed(); }
// 1..5 = SH4 language, 9 = Arabic
int sh4_current_language(void) {
    int b = MEM8(kSh4OptLanguage);
    if (b == 1 && sh4_arabic_active()) return 9;
    return (b >= 1 && b <= 5) ? b : 1;
}
static void sh4_reload_text(int lang);
void sh4_set_language(int v) {
    if (v == 9 && !sh4_arabic_installed()) v = 1;
    if (!((v >= 1 && v <= 5) || v == 9)) v = 1;
    const int was = sh4_current_language();
    g_sh3_config.sh4_language = v;
    if (was != v) sh4_reload_text(v);
    MEM8(kSh4OptLanguage) = static_cast<uint8_t>(v == 9 ? 1 : v);
    rt_log("SH4: language -> %d", v);
}
// Called by the file layer (open_guest_file) with the resolved host path of every file the game opens.
extern "C" bool sh4_redirect_data_path(const char *host, char *out, size_t cap) {
    if (!host || g_sh3_config.sh4_language != 9) return false;
    const char *p = host;
    const char *data = nullptr;
    if (_strnicmp(p, "data", 4) == 0 && (p[4] == '\\' || p[4] == '/')) data = p + 5;   // relative "data\..."
    for (const char *s = p; *s; s++) {   // or the last "\data\" component of an absolute path
        if ((s[0] == '\\' || s[0] == '/') && _strnicmp(s + 1, "data", 4) == 0 && (s[5] == '\\' || s[5] == '/')) data = s + 6;
    }
    if (!data || !*data) return false;
    if (!sh4_arabic_installed()) return false;
    char alt[512];
    rt_path("languages\\arabic\\data\\", alt, sizeof(alt));
    size_t n = strlen(alt);
    if (n + strlen(data) + 1 > sizeof(alt)) return false;
    memcpy(alt + n, data, strlen(data) + 1);
    DWORD a = GetFileAttributesA(alt);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY)) return false;
    if (strlen(alt) + 1 > cap) return false;
    memcpy(out, alt, strlen(alt) + 1);
    static int logged = 0;
    if (logged < 40) { logged++; rt_log("SH4: Arabic file %s", data); }
    return true;
}
// ---- Live language switch ----------------------------------------------------------------------------
// SH4 reads its text once (common text and the glyph page at boot, items/memos at New Game/Load, each
// room's text on entry), so switching language in game left that text in the old language - and English
// and Arabic even share language byte 1. Every read of a data\message_*.bin / fontdata_kr.bin is
// remembered (guest buffer, size SH4 asked for, checksum, which language it holds). Whenever the
// language changes - by any route through the list - each chunk holding another language is read again,
// in place, from the target language's file: message_*_<b|f|g|i|s>.bin by suffix, Arabic from
// languages\arabic\data\. A chunk is rewritten only if the buffer still holds exactly what was read
// (checksum) and the new file fits the buffer SH4 set aside; otherwise it switches on the next load.
namespace {
struct TextChunk { char name[48]; uint32_t dst, off, n, cap; uint64_t sum; int lang; };   // lang: 1..5, 9, 0 = any non-Arabic
std::mutex g_txt_mx;
std::vector<TextChunk> g_txt;
std::unordered_map<uint32_t, std::pair<std::string, int>> g_txt_open;   // handle -> (data file name, language)
uint64_t txt_sum(const uint8_t *p, uint32_t n) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
bool is_text_file(const char *name) {   // the text, and the glyph page the Arabic translation replaces
    return (_strnicmp(name, "message_", 8) == 0 || _stricmp(name, "fontdata_kr.bin") == 0) && strlen(name) < 48;
}
const char kLangSuffix[6] = {0, 'b', 'f', 'g', 'i', 's'};   // SH4 language byte 1..5
// message_xxx_<suffix>.bin -> pointer to the suffix letter, or nullptr (common_eu, fontdata_kr)
char *lang_suffix(char *name) {
    size_t n = strlen(name);
    if (n < 7 || _stricmp(name + n - 4, ".bin") != 0 || name[n - 6] != '_') return nullptr;
    char c = static_cast<char>(tolower(static_cast<unsigned char>(name[n - 5])));
    for (int l = 1; l <= 5; l++) if (c == kLangSuffix[l]) return name + n - 5;
    return nullptr;
}
int chunk_lang(const char *name, bool arabic_dir) {
    if (arabic_dir) return 9;
    char tmp[48];
    snprintf(tmp, sizeof(tmp), "%s", name);
    char *s = lang_suffix(tmp);
    if (!s) return 0;
    for (int l = 1; l <= 5; l++) if (tolower(static_cast<unsigned char>(*s)) == kLangSuffix[l]) return l;
    return 0;
}
}  // namespace
extern "C" void sh4_file_opened(uint32_t handle, const char *host) {
    const char *base = host;
    for (const char *s = host; *s; s++) if (*s == '\\' || *s == '/') base = s + 1;
    const bool arabic_dir = strstr(host, "languages\\arabic") != nullptr || strstr(host, "languages/arabic") != nullptr;
    std::lock_guard<std::mutex> lk(g_txt_mx);
    if (is_text_file(base)) g_txt_open[handle] = {base, chunk_lang(base, arabic_dir)};
    else g_txt_open.erase(handle);
}
extern "C" void sh4_file_closed(uint32_t handle) {
    std::lock_guard<std::mutex> lk(g_txt_mx);
    g_txt_open.erase(handle);
}
extern "C" void sh4_file_read(uint32_t handle, uint32_t at, uint32_t dst, uint32_t n, uint32_t asked) {
    std::lock_guard<std::mutex> lk(g_txt_mx);
    auto it = g_txt_open.find(handle);
    if (it == g_txt_open.end()) return;
    // a buffer that now holds this chunk no longer holds whatever was recorded there before
    g_txt.erase(std::remove_if(g_txt.begin(), g_txt.end(), [&](const TextChunk &c) {
        return c.dst < dst + n && dst < c.dst + c.n;
    }), g_txt.end());
    TextChunk c{};
    snprintf(c.name, sizeof(c.name), "%s", it->second.first.c_str());
    c.dst = dst; c.off = at; c.n = n; c.cap = asked > n ? asked : n;   // SH4 asks for its buffer size
    c.sum = txt_sum(static_cast<const uint8_t *>(GPTR(dst)), n);
    c.lang = it->second.second;
    g_txt.push_back(c);
    if (g_txt.size() > 64) g_txt.erase(g_txt.begin());
    if (getenv("SH4_LOG_FILES")) rt_log("SH4TXT read %s off=%u n=%u asked=%u lang=%d -> %08X", c.name, at, n, asked, c.lang, dst);
}
static void sh4_reload_text(int lang) {   // lang 1..5 or 9
    std::lock_guard<std::mutex> lk(g_txt_mx);
    const bool arabic = lang == 9;
    const int sfx = arabic ? 1 : lang;
    int done = 0, skipped = 0;
    bool font = false;
    for (TextChunk &c : g_txt) {
        char want_name[48];
        snprintf(want_name, sizeof(want_name), "%s", c.name);
        int want_lang;
        if (char *s = lang_suffix(want_name)) { *s = kLangSuffix[sfx]; want_lang = arabic ? 9 : sfx; }
        else want_lang = arabic ? 9 : 0;
        if (c.lang == want_lang || (c.lang != 9 && want_lang == 0)) continue;   // already right
        if (c.off != 0 || txt_sum(static_cast<const uint8_t *>(GPTR(c.dst)), c.n) != c.sum) { skipped++; continue; }
        char p[512], rel[128];
        p[0] = 0;
        if (arabic) {
            snprintf(rel, sizeof(rel), "languages\\arabic\\data\\%s", want_name);
            rt_path(rel, p, sizeof(p));
            DWORD a = GetFileAttributesA(p);
            if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY)) p[0] = 0;
        }
        if (!p[0]) { snprintf(rel, sizeof(rel), "data\\%s", want_name); rt_path(rel, p, sizeof(p)); }
        FILE *f = fopen(p, "rb");
        if (!f) { skipped++; continue; }
        _fseeki64(f, 0, SEEK_END);
        const int64_t size = _ftelli64(f);
        if (size <= 0 || size > static_cast<int64_t>(c.cap)) { fclose(f); skipped++; continue; }   // doesn't fit
        _fseeki64(f, 0, SEEK_SET);
        uint8_t *dst = static_cast<uint8_t *>(GPTR(c.dst));
        const size_t got = fread(dst, 1, static_cast<size_t>(size), f);
        fclose(f);
        if (got < c.n) memset(dst + got, 0, c.n - got);   // clear the old, longer tail
        c.n = static_cast<uint32_t>(got);
        c.sum = txt_sum(dst, c.n);
        c.lang = strstr(p, "languages\\arabic") ? 9 : (lang_suffix(want_name) ? sfx : 0);
        snprintf(c.name, sizeof(c.name), "%s", want_name);
        if (_stricmp(c.name, "fontdata_kr.bin") == 0) font = true;
        done++;
    }
    rt_log("SH4: text reloaded for language %d (%d part(s), %d left for the next room/load)", lang, done, skipped);
    if (font) {
        // SH4 caches drawn glyphs (285 slots, 0x0125BBC8, looked up by 0x00556F40): letters already drawn
        // kept the old page's shapes. Its own reset (as in the font init 0x00559EE0) marks every slot free,
        // so each letter is drawn again from the new page.
        const uint32_t args[4] = {0x0125BBC8u, 0x0125BBD8u, 6u, 0x11Du};
        guest_call(0x00551C60u, 4, args, 0);
    }
}

bool sh4_subtitles_on(void) { return MEM8(kSh4OptSubtitles) != 0u; }
void sh4_set_subtitles(bool on) {
    MEM8(kSh4OptSubtitles) = on ? 1u : 0u;
    g_sh3_config.sh3_subtitles = on ? 1 : 0;
}
// ---- Fixes ported from Steam006's "Silent Hill 4 PC Fix" ------------------------------------------
// (scripts/recomp/apply_hooks.py CODE_PATCHES puts these into the game code). Credit: Steam006.
// Map aspect: SH4's 640x480 2D space is stretched to the render size; scale the map's height by
// aspect / (4/3) so it keeps its shape (zooms in) instead of being stretched sideways.
extern "C" float sh4_map_zoom_scale(void) {
    const float rw = static_cast<float>(MEM32(0x005D524Cu)), rh = static_cast<float>(MEM32(0x005D5250u));
    if (rw <= 0.0f || rh <= 0.0f) return 1.0f;
    return std::clamp((rw / rh) / (4.0f / 3.0f), 0.5f, 4.0f);
}
// Background screen (the frame frozen behind SH4's own pause menu): screen-sized instead of 4096x4096.
extern "C" unsigned int sh4_bg_screen_size(void) {
    uint32_t w = MEM32(0x005D524Cu), h = MEM32(0x005D5250u);
    if (w == 0u || h == 0u) { w = rt_res_w; h = rt_res_h; }
    uint32_t s = std::max(w, h);
    if (s < 512u) s = 4096u;   // not known yet: keep SH4's size
    return std::min(s, 16384u);
}
extern "C" unsigned int sh4_bg_screen_extent_bits(void) {
    const float f = static_cast<float>(sh4_bg_screen_size()) - 0.5f;
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

extern "C" void sub_00429DF0_gen(void);
// Widescreen Hor+. Camera object fields used by 0x0041CB60 (projection): +0x40 FOV, +0x44 zoom,
// +0x48 vertical/horizontal extent ratio, +0x4C near, +0x50 far; dirty flag bit 0 of +0x280.
// For wide resolutions SH4 sets zoom = (4/3)/aspect, which widens the view horizontally AND
// vertically (everything looks smaller). Scaling +0x48 by the same factor keeps the original
// vertical view, so a wide screen only adds picture at the sides - like SH3:DE's Hor+.
static uint32_t s_hp_cam = 0;
static float s_hp_base_k = 0.0f, s_hp_written_k = 0.0f;
extern "C" void sub_00429DF0(void) {   // camera -> projection 0x00F8D510 / GPU copies
    uint32_t cam = MEM32(g_esp + 4u);
    if (cam) {
        float k = MEMF(cam + 0x48u);
        if (cam != s_hp_cam || k != s_hp_written_k) { s_hp_cam = cam; s_hp_base_k = k; }   // game (re)set it
        float rw = static_cast<float>(MEM32(0x005D524Cu)), rh = static_cast<float>(MEM32(0x005D5250u));   // render size
        float a = (rw > 0.0f && rh > 0.0f) ? (4.0f / 3.0f) / (rw / rh) : 1.0f;
        if (!g_sh3_config.widescreen_fix || a >= 1.0f) a = 1.0f;
        // SH4's camera setup 0x0041D600 already returns a widescreen ratio (0.5825 instead of the 4:3 0.78125)
        // when its resolution option byte 0x01091AF0 is >= 2, which every 16:9 preset sets. Scaling that again
        // squeezed the vertical view a second time: everything was drawn ~1.34x too tall compared to the PS2
        // (measured against PCSX2: bathroom tiles 48x63 px vs the PS2's 45x49). Start from the 4:3 value.
        float base = s_hp_base_k;
        if (g_sh3_config.widescreen_fix && g_sh3_config.aspect_fix && fabsf(base - 0.5825f) < 0.0005f) base = 0.78125f;
        float want = base * a;
        if (want != k) {
            MEMF(cam + 0x48u) = want;
            MEM32(cam + 0x280u) |= 1u;   // rebuild the cached projection
        }
        s_hp_written_k = want;
        static int last = -100;
        if (getenv("SH4_LOG_PROJ") && rt_frame - last >= 30) {
            last = rt_frame;
            rt_log("SH4PROJ f=%d cam=%08X fov=%.4f zoom=%.4f k48=%.4f (base %.4f) near=%.2f far=%.1f", rt_frame, cam,
                   MEMF(cam + 0x40u), MEMF(cam + 0x44u), MEMF(cam + 0x48u), s_hp_base_k, MEMF(cam + 0x4Cu), MEMF(cam + 0x50u));
        }
    }
    sub_00429DF0_gen();
}
// ---- Screen fades at high frame rates ------------------------------------------------------------
// 0x00565CB0(target, step) starts a fade; 0x00565CD0 moves the fade value 0x0137F98C toward the target
// 0x0137F990 by step 0x0137F988 every frame. Callers compute the step in three ways: 0x80 / rate (61),
// a float seconds / rate formula truncated to int (10, e.g. 0x004CD24B), and fixed per-frame constants
// (18). At high rates the divided steps truncate to 0 (fade never finishes: black screen) and the fixed
// ones run too fast. Fix: the 73 frame-rate reads that feed a fade step (return addresses below) see 30,
// so every step is its 30 FPS value, and the update advances step * 30 / rate per frame with a
// fractional accumulator - fades take the same time at any rate.
static const uint32_t kFadeRateSites[] = {
    0x004CD11Eu, 0x004CD149u, 0x004CD24Bu, 0x004CD297u, 0x004CD4FFu, 0x004CE1EFu, 0x004CE265u, 0x004D08B9u,
    0x004D0A37u, 0x004D2962u, 0x004D4881u, 0x004D48F0u, 0x004D49BFu, 0x004D4A27u, 0x004D4CBCu, 0x004D4D87u,
    0x004D622Bu, 0x004D6435u, 0x004D6584u, 0x004D65E2u, 0x004D759Bu, 0x004D7627u, 0x004D8590u, 0x004D865Au,
    0x004D893Eu, 0x004D89BCu, 0x004D8A4Eu, 0x004DA22Cu, 0x004DAC3Bu, 0x004DACF6u, 0x004DCB30u, 0x004DCCCBu,
    0x004DCE14u, 0x004DCE71u, 0x004DE2DFu, 0x004DE5C5u, 0x004DE8DDu, 0x004DED99u, 0x004DEDF6u, 0x004DEF27u,
    0x004DF1B1u, 0x004E3B52u, 0x004E3B7Fu, 0x004E49B1u, 0x004E7D0Bu, 0x004E8F46u, 0x004E8F98u, 0x004E9590u,
    0x004E971Cu, 0x004E98A4u, 0x004E9906u, 0x004EE03Au, 0x004EE073u, 0x004EE93Fu, 0x004EEAABu, 0x004EEE6Au,
    0x004EF037u, 0x004EF0CAu, 0x004EF173u, 0x004EF1BCu, 0x0050A4B9u, 0x0050A50Eu, 0x0050A76Du, 0x0054B439u,
    0x0054B4C2u, 0x0054B537u, 0x0054B5BBu, 0x0054C0A6u, 0x0054C462u, 0x0054C4C5u, 0x0054C650u, 0x0054F424u,
    0x0054F59Du
};
// Henry's item pickups time their key moment with "frame >= / == (rate == 30 ? 28 : rate * 0.9333 - 0.49)"
// against his animation frame. The animation clock keeps the original speed at any rate, so its frames still
// run as at 30 FPS: at 60 FPS the target became 56, which the pickup animation (action 79, holds/loops below
// frame 56) never reaches - picking up ammo/items left Henry frozen with no control (0x00537C30 waits forever;
// reproduced 2 of 4 hidden runs with SH4_ANIMRATE_ORIG=1, 0 of 15 with this fix). These sites see 30, so the
// target stays frame 28 as in the original game. All four functions that compare an animation frame against
// the rate (recomp scan: sub_0055AE50 + sub_00417F50/sub_00418080 in one body) are covered here.
static const uint32_t kAnimFrameRateSites[] = {
    0x00530701u, 0x00530712u,                             // 0x005306E0: action phase (>= frame 28)
    0x00538152u, 0x00538163u, 0x005381A3u, 0x005381B4u,   // 0x00537C30: action step (>= frame 28)
    0x0053C95Du,                                          // 0x0053C250: early-out window (rate * 0.7)
};
static constexpr uint32_t kPickupGrabSite = 0x00540209u;  // 0x00540110: item pickup, grab on frame == 28
extern "C" void sub_0055AE50_gen(void);
extern "C" void sub_0055AE50(void) {
    uint32_t ret = MEM32(g_esp);
    static const bool s_log_rate = std::getenv("SH4_LOG_RATE") != nullptr;
    if (s_log_rate) {
        static uint32_t s_seen[256]; static int s_n = 0;
        bool known = false;
        for (int i = 0; i < s_n; ++i) if (s_seen[i] == ret) { known = true; break; }
        if (!known && s_n < 256) { s_seen[s_n++] = ret; rt_log("SH4RATE site %08X t=%u", ret, rt_frame); }
    }
    for (uint32_t s : kFadeRateSites)
        if (s == ret) { g_eax = 30u; g_esp += 4u; return; }   // + emulated ret
    static const bool s_orig_anim_rate = std::getenv("SH4_ANIMRATE_ORIG") != nullptr;   // dev A/B: old behaviour
    if (s_log_rate) for (uint32_t s : kAnimFrameRateSites)
        if (s == ret) {
            static Uint64 s_next = 0;
            if (SDL_GetTicks() >= s_next) {
                s_next = SDL_GetTicks() + 500u;
                const uint32_t a = MEM32(0x010A10D8u);
                rt_log("SH4ANIMSITE %08X act=%u anim=%08X clock=%d", ret, MEM32(0x010A1134u), a,
                       a ? static_cast<int32_t>(MEM32(a + 0x34u)) : 0);
            }
        }
    if (!s_orig_anim_rate) for (uint32_t s : kAnimFrameRateSites)
        if (s == ret) { g_eax = 30u; g_esp += 4u; return; }
    if (ret == kPickupGrabSite && !s_orig_anim_rate) {
        // Above 30 FPS each animation frame lasts several game frames: grab only when the animation ENTERS
        // frame 28 (the original game saw it once per pass). Frame read with the game's own 0x00417F50, so
        // looping animations behave like the original too. eax 30 -> target 28; eax 0 -> target 0 (no match).
        static uint32_t s_anim = 0u;
        static int32_t s_prev = -1;
        const uint32_t anim = MEM32(g_esi + 0x1B8u);   // Henry's action animation (0x00540110 keeps the player in ESI)
        int32_t frame = -1;
        if (anim) {
            const uint32_t sv_ebx = g_ebx, sv_ecx = g_ecx, sv_edx = g_edx, sv_esi = g_esi, sv_edi = g_edi;
            frame = static_cast<int32_t>(guest_call(0x00417F50u, 1, &anim, 0));
            g_ebx = sv_ebx; g_ecx = sv_ecx; g_edx = sv_edx; g_esi = sv_esi; g_edi = sv_edi;
        }
        if (anim != s_anim) { s_anim = anim; s_prev = -1; }
        const bool repeat = frame == 28 && s_prev == 28;
        if (frame == 28 && !repeat) rt_log("SH4PICKUP grab anim=%08X", anim);
        s_prev = frame;
        g_eax = repeat ? 0u : 30u;
        g_esp += 4u;
        return;
    }
    sub_0055AE50_gen();
}
static double s_fade_scale = 0.0, s_fade_acc = 0.0;
extern "C" void sub_00565CB0_gen(void);
extern "C" void sub_00565CB0(void) {
    uint32_t rate = MEM32(0x005D5248u);
    s_fade_acc = 0.0;
    s_fade_scale = (rate > 30u) ? 30.0 / static_cast<double>(rate) : 0.0;
    sub_00565CB0_gen();
}
extern "C" void sub_00565CD0_gen(void);
extern "C" void sub_00565CD0(void) {
    if (s_fade_scale <= 0.0) { sub_00565CD0_gen(); return; }
    uint32_t saved = MEM32(0x0137F988u);
    s_fade_acc += static_cast<double>(saved) * s_fade_scale;
    uint32_t whole = static_cast<uint32_t>(s_fade_acc);
    s_fade_acc -= whole;
    MEM32(0x0137F988u) = whole;
    sub_00565CD0_gen();
    MEM32(0x0137F988u) = saved;
}
// ---- 30 Hz systems at higher frame rates ------------------------------------------------------------
// A few SH4 systems count or move per frame with no frame-rate input. sh4_tick30() is true on the frames
// where a 30 FPS game would have run a frame (every frame at 30, every other frame at 60, ...); the
// fraction since the last such frame (0..1) is used to draw objects in between. Advanced once per game
// frame at the end of the frame (0x0055ABF0), so it describes the coming frame.
static bool s_tick30 = true;
static double s_tick30_acc = 0.0;
static void sh4_tick30_advance(uint32_t rate) {
    if (rate <= 30u) { s_tick30 = true; s_tick30_acc = 0.0; return; }
    s_tick30_acc += 30.0 / static_cast<double>(rate);
    s_tick30 = s_tick30_acc >= 1.0 - 1e-6;
    if (s_tick30) s_tick30_acc -= 1.0;
    if (s_tick30_acc < 0.0) s_tick30_acc = 0.0;
}
static inline bool sh4_tick30(void) { return s_tick30; }
static inline float sh4_tick30_frac(void) { return static_cast<float>(s_tick30_acc); }
// Skip a cdecl guest call on frames that are not 30 Hz ticks (+ emulated ret).
#define SH4_TICK30_ONLY() do { if (!sh4_tick30()) { g_esp += 4u; return; } } while (0)

// Street traffic (the view from Henry's bedroom window). Cars (0x00550300) step a fixed distance per
// frame: apply_hooks.py scales that step by 30 / rate (sh4_traffic_step_scale), so they drive smoothly
// at the original speed. When a car is spawned, 0x005508A0 pre-runs it for N frames to place it along
// the road: those are 30 FPS frames, so the pre-run keeps the full step. The managers that count frames
// down to the next spawn (cars 0x00550B10 state 2, pedestrians 0x0054E1A0 state 1) only tick at 30 Hz,
// so the street stays as busy as at 30 FPS.
static bool s_traffic_prerun = false;
extern "C" float sh4_traffic_step_scale(void) { return s_traffic_prerun ? 1.0f : sh4_frame_step_scale(); }
extern "C" void sub_005508A0_gen(void);
extern "C" void sub_005508A0(void) {
    const bool outer = !s_traffic_prerun;
    s_traffic_prerun = true;
    sub_005508A0_gen();
    if (outer) s_traffic_prerun = false;
}
extern "C" void sub_00550B10_gen(void);
extern "C" void sub_00550B10(void) {
    const uint32_t obj = MEM32(g_esp + 4u);
    if (obj && MEM16(obj + 0x410u) == 2u) SH4_TICK30_ONLY();
    sub_00550B10_gen();
}
extern "C" void sub_0054E1A0_gen(void);
extern "C" void sub_0054E1A0(void) {
    const uint32_t obj = MEM32(g_esp + 4u);
    if (obj && MEM16(obj + 0x410u) == 1u) SH4_TICK30_ONLY();
    sub_0054E1A0_gen();
}
// ---- Object updates at 30 Hz ------------------------------------------------------------------------
// SH4 updates its objects (player, NPCs, enemies, props, street people...) from one dispatcher
// (0x00553850, the 300-slot table at 0x011B6020, stride 0x430: handler +0x404, flags +0x42C,
// group +0x42E, model struct +0x408). Most handlers already run correctly at any frame rate. The ones in
// s_tick30_handlers step per frame with per-frame constants and would run too fast above 30 FPS: they
// update on 30 Hz ticks only, and on the frames in between the model is drawn ahead along its last
// motion (position + motion * fraction since the tick), so it still moves every frame. The true
// position is put back before the next update, so the game logic never sees the drawn one.
// SH4_TICK30_HANDLERS (dev): extra handler addresses (hex, comma separated); "-" clears the list.
// value: true = the object's +0x408 is a model (position +0x10, matrix via 0x00419C60) and is drawn ahead
// along its motion between ticks; false = characters (their +0x408 is the character data, drawn from
// transforms the handler builds): they move in 30 Hz steps, at the original speed.
static std::unordered_map<uint32_t, bool> s_tick30_handlers = {
    {0x0054CD90u, true},    // street pedestrian (window view): speed/acceleration per frame
    {0x00492C00u, false},   // enemy (type 10; subway, forest, water prison): ~2x fast at 60 in every room it is in
    {0x0049BAE0u, false},   // enemy (water prison): ~1.8-2.9x fast at 60
    // (characters: their root node [obj+0x30] is drawn ahead between ticks, so they move every frame)
};
static bool s_tick30_env_read = false;
// Every enemy type (bosses included) goes through one table: 0x00615348 + type * 16 = {update, init, draw, free}
// (0x00470050). SH4's PC release ran at a fixed 30 FPS and its enemy code steps per frame, so ALL enemy update
// handlers run on the 30 Hz ticks (the original timing) and are drawn ahead in between - one rule for the
// whole game instead of finding each 2x-fast enemy.
// The enemy code is mixed: most of it steps by the enemy frame step 0x00614FF0 (1/rate), some of it per frame.
// So a ticked enemy also sees the 30 FPS rate and frame step (tick30_call) and is created at the 30 FPS rate
// (sub_0045C280): it then behaves exactly as in the 30 FPS game. Measured per enemy type, one room each, 30 vs 60
// (scratch typesweep.sh): types that were off at 60 (animation x1.6, steps x4.6, bursts x1.9) now match 30.
// SH4_TICK30_ENEMIES=0 (dev) switches it off.
static bool tick30_all_enemies() {
    static const bool on = [] { const char *e = std::getenv("SH4_TICK30_ENEMIES"); return !(e && e[0] == '0'); }();
    return on;
}
static void tick30_add_enemy_table() {
    if (!tick30_all_enemies()) return;
    size_t n = 0;
    for (uint32_t t = 0; t < 24u; t++) {
        const uint32_t h = MEM32(0x00615348u + t * 16u);
        if (h < 0x00401001u || h >= 0x005B0000u) continue;   // empty slots / the no-op 0x00401000
        if (s_tick30_handlers.emplace(h, false).second) n++;
    }
    rt_log("SH4TICK30 enemy table: %zu enemy update handlers on 30 Hz ticks (%zu total)", n, s_tick30_handlers.size());
}
static void tick30_read_env() {
    s_tick30_env_read = true;
    tick30_add_enemy_table();
    const char *e = std::getenv("SH4_TICK30_HANDLERS");
    if (!e) return;
    if (e[0] == '-') { s_tick30_handlers.clear(); ++e; }
    while (*e) {
        char *end = nullptr;
        const unsigned long v = std::strtoul(e, &end, 16);
        if (end == e) break;
        if (v) s_tick30_handlers.emplace(static_cast<uint32_t>(v), false);
        e = end;
        while (*e == ',' || *e == ' ') ++e;
    }
    rt_log("SH4TICK30 %zu handlers", s_tick30_handlers.size());
}
static int s_t30_handler_depth = 0;   // > 0 while a 30 Hz-tick handler runs (its per-frame steps are 30 Hz steps)
// Run a 30 Hz-tick handler exactly as the original 30 FPS game did. SH4's code is mixed: some of it steps per
// frame (fixed by ticking at 30 Hz) and some of it reads the frame-rate variable 0x005D5248 (frame time
// 0x0055AE60 = 1 / rate, ~640 call sites). Ticked at 30 Hz but told "60", that second kind would run at half
// speed, so the rate variable reads 30 for the duration of the call - both kinds then step a full 1/30 s.
static void tick30_call(uint32_t h, uint32_t obj) {
    const uint32_t rate = MEM32(0x005D5248u);
    const bool all = tick30_all_enemies();
    // The enemy library steps its timers/motion by its own frame step 0x00614FF0 = 1 / (rate * k) (set by
    // 0x0045E830 from 0x005D5248; 0x00614FEC = rate * k, 0x00614FF4 = 1 / (step + 1), k = 0x00614FE8).
    // On a 30 Hz tick it must be the 30 FPS step, or dt-driven enemies (the subway ghosts) run at half speed.
    float e_rate = 0.0f, e_dt = 0.0f, e_inv = 0.0f;
    if (all) {
        MEM32(0x005D5248u) = 30u;   // the handler sees the 30 FPS rate
        e_rate = MEMF(0x00614FECu); e_dt = MEMF(0x00614FF0u); e_inv = MEMF(0x00614FF4u);
        const int32_t k = static_cast<int32_t>(MEM32(0x00614FE8u));
        const float r = 30.0f * static_cast<float>(k > 0 && k < 16 ? k : 1);
        MEMF(0x00614FECu) = r; MEMF(0x00614FF0u) = 1.0f / r; MEMF(0x00614FF4u) = 1.0f / (1.0f / r + 1.0f);
    }
    s_t30_handler_depth++;
    guest_call(h, 1, &obj, 0);
    s_t30_handler_depth--;
    MEM32(0x005D5248u) = rate;
    if (all) { MEMF(0x00614FECu) = e_rate; MEMF(0x00614FF0u) = e_dt; MEMF(0x00614FF4u) = e_inv; }
}
// Enemy spawn (0x0045C280: allocates the object, stores the type's update/init/draw/free from 0x00615348 and
// sets it up). Enemies compute per-frame values (speed caps, timers) from the rate when they are created; as
// they then run on 30 Hz ticks, they are created as in the 30 FPS game too (measured: a subway ghost created at
// 60 flew at half speed once ticked).
extern "C" void sub_0045C280_gen(void);
extern "C" void sub_0045C280(void) {
    if (!tick30_all_enemies()) { sub_0045C280_gen(); return; }   // experimental (see tick30_add_enemy_table)
    const uint32_t rate = MEM32(0x005D5248u);
    MEM32(0x005D5248u) = 30u;
    s_t30_handler_depth++;
    sub_0045C280_gen();
    s_t30_handler_depth--;
    MEM32(0x005D5248u) = rate;
}
struct Tick30Slot { uint32_t handler, model; float pos[3], d[3], dp[3], tp[3], cd[3], pcd[3], cw; bool valid, drawn, has_tp, need, cdrawn; };
static Tick30Slot s_t30[300];
static inline void t30_pos_get(uint32_t m, float *p) { for (int i = 0; i < 3; i++) p[i] = MEMF(m + 0x10u + 4u * i); }
static inline void t30_pos_set(uint32_t m, const float *p) { for (int i = 0; i < 3; i++) MEMF(m + 0x10u + 4u * i) = p[i]; }
static void t30_model_matrix(uint32_t m) {   // as 0x00419E00: flag 4, clear 0x10, rebuild matrix
    MEM16(m + 0x5Eu) = static_cast<uint16_t>((MEM16(m + 0x5Eu) & 0xFFEFu) | 4u);
    const uint32_t arg = m;
    guest_call(0x00419C60u, 1, &arg, 0);
}
extern "C" void sub_00553850_gen(void);
extern "C" void sub_00553850(void) {
    if (!s_tick30_env_read) tick30_read_env();
    static const bool s_orig = std::getenv("SH4_DISPATCH_ORIG") != nullptr;   // dev: original dispatcher
    if (s_orig) { sub_00553850_gen(); return; }
    const int32_t group = static_cast<int32_t>(MEM32(g_esp + 4u));
    const bool tick = sh4_tick30();
    const float frac = sh4_tick30_frac();
    for (uint32_t i = 0; i < 300u; i++) {
        const uint32_t e = 0x011B6424u + i * 0x430u;
        const uint32_t h = MEM32(e);
        if (!h || (MEM8(e + 0x28u) & 1u) || static_cast<int32_t>(static_cast<int16_t>(MEM16(e + 0x2Au))) != group) continue;
        const uint32_t obj = e - 0x404u;
        Tick30Slot &s = s_t30[i];
        if (s.handler != h) s.valid = false;
        const auto hit = s_tick30_handlers.find(h);
        if (hit == s_tick30_handlers.end()) { s.handler = 0; s.valid = false; guest_call(h, 1, &obj, 0); continue; }
        // Node drawn ahead between ticks: models -> +0x408; characters -> their root transform node (the draw
        // object at [obj+0x30], inside the object, no parent; bone 0 hangs off it), so the whole skeleton moves.
        static const bool no_char_smooth = std::getenv("SH4_NO_CHAR_SMOOTH") != nullptr;   // dev A/B
        auto node_of = [&](void) -> uint32_t {
            if (hit->second) {
                const uint32_t mm = MEM32(obj + 0x408u);
                return (mm < 0x00400000u || (mm & 3u)) ? 0u : mm;
            }
            if (no_char_smooth) return 0u;
            const uint32_t n = MEM32(obj + 0x30u);
            if (n < obj || n >= obj + 0x430u - 0x70u || (n & 3u) || MEM32(n + 0x50u) != 0u) return 0u;
            return n;
        };
        if (!hit->second) {   // character: 30 Hz ticks only; its root node is drawn ahead in between
            const uint32_t n = node_of();
            if (s.handler != h || s.model != n) { s.has_tp = false; s.cdrawn = false; s.need = false; s.cw = 0.0f; }
            s.handler = h; s.model = n; s.valid = false;
            if (tick) {
                if (n && s.cdrawn) {   // put the true position back unless something moved the node since
                    bool ours = true;
                    for (int k = 0; k < 3; k++) ours = ours && MEMF(n + 0x10u + 4u * k) == s.dp[k];
                    if (ours) { t30_pos_set(n, s.tp); t30_model_matrix(n); }
                }
                s.cdrawn = false;
                tick30_call(h, obj);
                s.need = true;   // the node gets its new position later in this frame: sample it next frame
                if (MEM32(e) != h) { s.handler = 0; s.has_tp = false; s.need = false; }
                continue;
            }
            if (!n) continue;
            if (s.need) {
                float cur[3];
                t30_pos_get(n, cur);
                for (int k = 0; k < 3; k++) s.pcd[k] = s.has_tp ? s.cd[k] : 0.0f;
                for (int k = 0; k < 3; k++) s.cd[k] = s.has_tp ? cur[k] - s.tp[k] : 0.0f;
                for (int k = 0; k < 3; k++) s.tp[k] = cur[k];
                // How far to draw ahead: the part of this tick's motion that the previous tick shared (projection,
                // 0..1). Steady motion -> 1 (smooth); a start, turn or reversal (lunges, recoils) -> less, so the
                // body is not thrown past where the next tick puts it (overshoot + snap back read as a longer,
                // faster lunge at 60 FPS). Dev: SH4_T30_FULL_AHEAD=1 restores the full step.
                {
                    static const bool full = std::getenv("SH4_T30_FULL_AHEAD") != nullptr;
                    const float cc = s.cd[0] * s.cd[0] + s.cd[1] * s.cd[1] + s.cd[2] * s.cd[2];
                    const float cp = s.cd[0] * s.pcd[0] + s.cd[1] * s.pcd[1] + s.cd[2] * s.pcd[2];
                    s.cw = full ? 1.0f : (cc > 1e-6f ? std::min(std::max(cp / cc, 0.0f), 1.0f) : 0.0f);
                }
                s.has_tp = true; s.need = false; s.cdrawn = false;
            }
            const float dd = s.cd[0] * s.cd[0] + s.cd[1] * s.cd[1] + s.cd[2] * s.cd[2];
            if (dd <= 1e-6f || dd > 40000.0f) continue;   // still, or warped (200+ units in one tick)
            bool same = true;
            for (int k = 0; k < 3; k++) same = same && MEMF(n + 0x10u + 4u * k) == (s.cdrawn ? s.dp[k] : s.tp[k]);
            if (!same) { s.has_tp = false; s.cdrawn = false; continue; }
            float p[3];
            for (int k = 0; k < 3; k++) p[k] = s.tp[k] + s.cd[k] * (frac * s.cw);
            t30_pos_set(n, p);
            t30_model_matrix(n);
            for (int k = 0; k < 3; k++) s.dp[k] = p[k];
            s.cdrawn = true;
            continue;
        }
        uint32_t m = node_of();
        if (tick || !m) {
            if (s.valid && s.drawn && s.model == m && m) { t30_pos_set(m, s.pos); t30_model_matrix(m); }   // true position back
            float before[3] = {0, 0, 0};
            if (m) t30_pos_get(m, before);
            tick30_call(h, obj);
            m = MEM32(e) == h ? node_of() : 0u;
            s.handler = MEM32(e);
            s.drawn = false;
            if (m && s.handler == h && s.model == m && s.valid) {
                t30_pos_get(m, s.pos);
                for (int k = 0; k < 3; k++) s.d[k] = s.pos[k] - before[k];
            } else if (m) {
                t30_pos_get(m, s.pos);
                s.d[0] = s.d[1] = s.d[2] = 0.0f;
            }
            s.model = m;
            s.valid = m != 0u && s.handler == h;
            continue;
        }
        static const bool logt = std::getenv("SH4_LOG_T30") != nullptr;
        static uint32_t c_inv = 0, c_still = 0, c_moved = 0, c_drawn = 0; static uint64_t t_log = 0;
        if (logt) {
            const uint64_t now = SDL_GetTicks();
            if (!t_log) t_log = now;
            if (now - t_log >= 1000u) {
                rt_log("SH4T30 invalid=%u still=%u moved=%u drawn=%u", c_inv, c_still, c_moved, c_drawn);
                c_inv = c_still = c_moved = c_drawn = 0; t_log = now;
            }
        }
        if (!s.valid || s.model != m) { c_inv++; continue; }   // not a 30 Hz tick: no update
        const float dd = s.d[0] * s.d[0] + s.d[1] * s.d[1] + s.d[2] * s.d[2];
        if (dd <= 1e-6f || dd > 250000.0f) { c_still++; continue; }   // still, or warped / respawned
        // the node must still be where the tick left it (nothing else moved it in between)
        bool same = true;
        for (int k = 0; k < 3; k++) same = same && MEMF(m + 0x10u + 4u * k) == (s.drawn ? s.dp[k] : s.pos[k]);
        if (!same) { s.valid = false; c_moved++; continue; }
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = s.pos[k] + s.d[k] * frac;
        t30_pos_set(m, p);
        t30_model_matrix(m);
        for (int k = 0; k < 3; k++) s.dp[k] = p[k];
        s.drawn = true;
        c_drawn++;
    }
    g_esp += 4u;   // emulated ret
}

// Dev: SH4_LOG_MOTION logs character motion-tree controllers (0x0055B530) and their node callbacks once.
extern "C" void sub_0055B530_gen(void);
extern "C" void sub_0055B530(void) {
    static const bool log = getenv("SH4_LOG_MOTION") != nullptr;
    if (log) {
        static std::unordered_map<uint32_t, int> seen;
        const uint32_t c = MEM32(g_esp + 4u);
        if (c && seen.size() < 64) {
            for (int k = 0; k < 20; k++) {
                const uint32_t n = MEM32(c + 0x94u + 4u * k);
                if (!n) continue;
                const uint32_t key = n ^ MEM32(n + 0x74u);
                if (!seen.emplace(key, 1).second) continue;
                rt_log("SH4MOT ctrl=%08X ret=%08X node%d=%08X cb74=%08X cb78=%08X flags=%08X a10=%.3f a14=%.3f a18=%.3f",
                       c, MEM32(g_esp), k, n, MEM32(n + 0x74u), MEM32(n + 0x78u), MEM32(n + 0x68u), MEMF(n + 0x58u), MEMF(n + 0x5Cu), MEMF(n + 0x60u));
            }
        }
    }
    sub_0055B530_gen();
}

// ---- Character motion-tree clocks at higher frame rates ---------------------------------------------
// Characters (Henry, NPCs) animate through a motion tree (0x0055B530). Each node callback steps its sgAnime
// with 0x004184D0 (time(+0x34) += speed(+0x38), fixed point) and its cross-fade with 0x00419620
// (weight(+0x0C) += step(+0x10)), once per frame with no rate check: at 60 FPS Henry's walk/run cycle played
// twice as fast as his movement (walk 2.29 Hz vs 1.15 Hz at 30, feet sliding). Scale both steps by 30 / rate
// (fraction carried per anim). Inside 30 Hz-tick handlers (enemies) the calls are 30 Hz frames: full step.
static std::unordered_map<uint32_t, float> s_mot_rem;
static float sh4_anim_step_scale(void);
extern "C" void sub_004184D0_gen(void);
extern "C" void sub_004184D0(void) {
    const uint32_t a = MEM32(g_esp + 4u);
    const float sc = sh4_anim_step_scale();
    static const bool logm = getenv("SH4_LOG_ANIM") != nullptr;
    if (logm) {
        static uint32_t n = 0, nsc = 0; static uint64_t t0 = 0;
        n++; if (sc < 0.999f) nsc++;
        const uint64_t now = SDL_GetTicks();
        if (!t0) t0 = now;
        if (now - t0 >= 1000u) {
            rt_log("SH4MOTCLK calls=%u scaled=%u sc=%.3f depth=%d a=%08X spd=%d", n, nsc, sc, s_t30_handler_depth, a, a ? static_cast<int32_t>(MEM32(a + 0x38u)) : 0);
            n = nsc = 0; t0 = now;
        }
    }
    if (!a || sc > 0.999f || !MEM32(a)) { sub_004184D0_gen(); return; }
    const int32_t spd = static_cast<int32_t>(MEM32(a + 0x38u));
    if (spd == 0) { sub_004184D0_gen(); return; }
    if (s_mot_rem.size() > 4096u) s_mot_rem.clear();
    float &rem = s_mot_rem[a];
    const float want = static_cast<float>(spd) * sc + rem;
    const int32_t step = static_cast<int32_t>(want);
    rem = want - static_cast<float>(step);
    MEM32(a + 0x38u) = static_cast<uint32_t>(step);
    sub_004184D0_gen();
    if (MEM32(a + 0x38u) == static_cast<uint32_t>(step)) MEM32(a + 0x38u) = static_cast<uint32_t>(spd);
}
// 0x00418480(anim, delta): time(+0x34) += delta. Called once per frame by the synchronized-blend node
// (0x0055AEC0, Henry's walk/run cycles) and 0x00419580 with a per-frame delta - the clock that actually drives
// the locomotion cycles (0x004184D0 above covers the plain nodes).
extern "C" void sub_00418480_gen(void);
extern "C" void sub_00418480(void) {
    const uint32_t a = MEM32(g_esp + 4u);
    const float sc = sh4_anim_step_scale();
    const int32_t d = static_cast<int32_t>(MEM32(g_esp + 8u));
    if (!a || sc > 0.999f || d == 0) { sub_00418480_gen(); return; }
    if (s_mot_rem.size() > 4096u) s_mot_rem.clear();
    float &rem = s_mot_rem[a ^ 0x80000000u];
    const float want = static_cast<float>(d) * sc + rem;
    const int32_t step = static_cast<int32_t>(want);
    rem = want - static_cast<float>(step);
    MEM32(g_esp + 8u) = static_cast<uint32_t>(step);
    sub_00418480_gen();
}
extern "C" void sub_00419620_gen(void);
extern "C" void sub_00419620(void) {
    const uint32_t b = MEM32(g_esp + 4u);
    const float sc = sh4_anim_step_scale();
    if (!b || sc > 0.999f) { sub_00419620_gen(); return; }
    const float st = MEMF(b + 0x10u);
    if (st == 0.0f) { sub_00419620_gen(); return; }
    const float scaled = st * sc;
    MEMF(b + 0x10u) = scaled;
    sub_00419620_gen();
    if (MEMF(b + 0x10u) == scaled) MEMF(b + 0x10u) = st;   // the fade finished (step cleared) or the game set a new one
}

// ---- Model animation clocks (sgAnime) at higher frame rates -------------------------------------------
// 0x004192A0(anim) evaluates a model animation and then advances its clock by a fixed step per call:
// time (+0x34, fixed point) += speed (+0x38). Nothing reads the frame rate, so every animated prop that
// plays through it ran 2x at 60 FPS - e.g. the subway escalators (room object handler 0x004ED940, speed 256:
// clock 7680/s at 30 FPS, 15360/s at 60). Scale the step by 30 / rate, carrying the fraction per animation,
// so props play at the original speed and still move every frame. Inside 30 Hz-tick handlers and the
// street-traffic pre-run the calls ARE 30 Hz frames: full step there.
static float sh4_anim_step_scale(void) {
    static const bool off = getenv("SH4_NO_ANIMSCALE") != nullptr;   // dev A/B
    return (off || s_t30_handler_depth > 0 || s_traffic_prerun) ? 1.0f : sh4_frame_step_scale();
}
static std::unordered_map<uint32_t, float> s_anim_rem;
static inline uint32_t a_dbg_key(uint32_t a, uint32_t ra) { return a ^ (ra * 2654435761u); }
extern "C" void sub_004192A0_gen(void);
extern "C" void sub_004192A0(void) {
    const uint32_t a = MEM32(g_esp + 4u);
    static const bool off = getenv("SH4_NO_ANIMSCALE") != nullptr;   // dev A/B
    static const bool logp = getenv("SH4_LOG_ANIM") != nullptr;
    if (logp) {
        static std::unordered_map<uint32_t, uint32_t> seen;
        const uint32_t ra = MEM32(g_esp);
        if (seen.size() < 256 && seen.emplace(a_dbg_key(a, ra), 1).second)
            rt_log("SH4ANIM anim=%08X ret=%08X spd=%d depth=%d", MEM32(g_esp + 4u), ra, static_cast<int32_t>(MEM32(MEM32(g_esp + 4u) + 0x38u)), s_t30_handler_depth);
    }
    const float sc = (off || s_t30_handler_depth > 0 || s_traffic_prerun) ? 1.0f : sh4_frame_step_scale();
    if (!a || sc > 0.999f || !MEM32(a)) { sub_004192A0_gen(); return; }
    const int32_t spd = static_cast<int32_t>(MEM32(a + 0x38u));
    if (spd == 0) { sub_004192A0_gen(); return; }
    if (s_anim_rem.size() > 4096u) s_anim_rem.clear();
    float &rem = s_anim_rem[a];
    const float want = static_cast<float>(spd) * sc + rem;
    const int32_t step = static_cast<int32_t>(want);   // toward zero; the remainder keeps the sign
    rem = want - static_cast<float>(step);
    MEM32(a + 0x38u) = static_cast<uint32_t>(step);
    sub_004192A0_gen();
    if (MEM32(a + 0x38u) == static_cast<uint32_t>(step)) MEM32(a + 0x38u) = static_cast<uint32_t>(spd);   // unless the game set a new speed
}
// ---- PC port fixes ---------------------------------------------------------------------------
// Cutscene borders: 0x004F4870 draws the black bar sprites when 0x01079C24 / 0x01079B8C are set.
extern "C" void sub_004F4870_gen(void);
extern "C" void sub_004F4870(void) {
    if (g_sh3_config.sh4_cinema_bars) { sub_004F4870_gen(); return; }
    uint32_t a = MEM32(0x01079C24u), b = MEM32(0x01079B8Cu);
    MEM32(0x01079C24u) = 0u;
    MEM32(0x01079B8Cu) = 0u;
    sub_004F4870_gen();
    MEM32(0x01079C24u) = a;
    MEM32(0x01079B8Cu) = b;
}
// Stereo: the sound init 0x0056E010 seeds the "applied output mode" cache 0x013D6658 with 1, so
// 0x0056C420(mode) skipped applying a saved Stereo setting and sounds played without panning.
extern "C" void sub_0056E010_gen(void);
extern "C" void sub_0056E010(void) {
    sub_0056E010_gen();
    MEM32(0x013D6658u) = 0xFFFFFFFFu;   // nothing applied yet: the saved mode goes through
}
// Analog stick words (turn, move, camera x, camera y) -> proportional values (sh4_controls.cpp).
extern "C" void sub_00407480_gen(void);
extern "C" void sub_00407480(void) {
    uint32_t a0 = MEM32(g_esp + 4u), a1 = MEM32(g_esp + 8u), a2 = MEM32(g_esp + 12u), a3 = MEM32(g_esp + 16u);
    // Dev: SH4_TEST_MOVIE=<id>:<seconds> plays movie\m_<id>.pac (0x005211A0) N seconds into gameplay.
    static const char *tm = getenv("SH4_TEST_MOVIE");
    static Uint64 tm_start = 0;
    static bool tm_done = false;
    if (tm && !tm_done) {
        int id = 0; float secs = 3.0f;
        sscanf(tm, "%d:%f", &id, &secs);
        bool in_game = MEM32(0x01236D4Cu) == 6u;   // state stack level 0: 6 = in game
        if (!in_game) tm_start = 0;
        else if (!tm_start) tm_start = SDL_GetTicks();
        static int tm_phase = 0;   // like event 0x004D2920: fade (0x00565CB0), wait (0x00565D20), movie
        if (tm_start && SDL_GetTicks() - tm_start >= static_cast<Uint64>(secs * 1000.0f)) {
            if (tm_phase == 0) {
                uint32_t rate = MEM32(0x005D5248u) ? MEM32(0x005D5248u) : 30u;
                uint32_t args[2] = {0x80u, 0x80u / rate};
                rt_log("SH4: test fade (step %u)", args[1]);
                guest_call(0x00565CB0u, 2, args, 0);
                tm_phase = 1;
            } else if (tm_phase == 1) {
                if (guest_call(0x00565D20u, 0, nullptr, 0)) tm_phase = 2;
            } else {
                tm_done = true;
                uint32_t mid = static_cast<uint32_t>(id);
                rt_log("SH4: test movie %d", id);
                guest_call(0x005211A0u, 1, &mid, 0);
                rt_log("SH4: test movie %d done", id);
            }
        }
    }
    sub_00407480_gen();
    if (a0 && a1 && a2 && a3)
        sh4_controls_analog_words(reinterpret_cast<int16_t *>(GPTR(a0)), reinterpret_cast<int16_t *>(GPTR(a1)),
                                  reinterpret_cast<int16_t *>(GPTR(a2)), reinterpret_cast<int16_t *>(GPTR(a3)));
}
// Skip Intro: the boot state 0x0042CCD0 shows the logos (next state 1) unless 0x00FD5A64 says they
// already played, then goes to the title (state 3). The logo sequence also applied the saved gamma
// (0x005212E0(config +0x1C)); with the logos skipped that happens when the title first appears.
static bool s_intro_skipped = false;
extern "C" void sub_0042CCD0_gen(void);
extern "C" void sub_0042CCD0(void) {
    if (g_sh3_config.sh4_skip_intro && MEM32(0x00FD5A64u) == 0u) {
        MEM32(0x00FD5A64u) = 1u;
        s_intro_skipped = true;
        rt_log("SH4: Skip Intro - booting to the title");
    }
    sub_0042CCD0_gen();
}
static void sh4_title_apply_gamma_once(void) {
    if (!s_intro_skipped) return;
    s_intro_skipped = false;
    uint32_t gamma = MEM32(0x01091AECu);
    guest_call(0x005212E0u, 1, &gamma, 0);
}
extern "C" void sub_00526BE0_gen(void);
extern "C" void sub_00526BE0(void) {   // SH4's own options screen tick
    s_sh4_opt_menu_frame = rt_frame;
    sub_00526BE0_gen();
}
extern "C" void sub_00524320_gen(void);
extern "C" void sub_00524320(void) {   // SH4: apply options
    bool from_menu = (rt_frame - s_sh4_opt_menu_frame) <= 2;
    int bgm = MEM8(kSh4OptBgm), se = MEM8(kSh4OptSe);
    int &cb = g_sh3_config.sh3_music_volume, &cs = g_sh3_config.sh3_sfx_volume;
    if (from_menu) {   // changed in SH4's own Options screen: adopt
        if (bgm <= 10) cb = bgm;
        if (se <= 10) cs = se;
        g_sh3_config.sh3_subtitles = MEM8(kSh4OptSubtitles) ? 1 : 0;
        if (MEM8(0x01091AF0u) <= 5u) g_sh3_config.sh4_res_preset = MEM8(0x01091AF0u);
        int lb = MEM8(kSh4OptLanguage);   // a language picked in SH4's own screen (Arabic stays on English)
        if (lb >= 1 && lb <= 5 && !(lb == 1 && g_sh3_config.sh4_language == 9)) g_sh3_config.sh4_language = lb;
    } else {           // settings (re)loaded from the save file: the remaster's value wins
        if (cb >= 0 && cb <= 10) MEM8(kSh4OptBgm) = static_cast<uint8_t>(cb);
        if (cs >= 0 && cs <= 10) MEM8(kSh4OptSe) = static_cast<uint8_t>(cs);
        if (g_sh3_config.sh3_subtitles >= 0) MEM8(kSh4OptSubtitles) = g_sh3_config.sh3_subtitles ? 1u : 0u;
        if (g_sh3_config.sh4_res_preset >= 0 && g_sh3_config.sh4_res_preset <= 5)
            MEM8(0x01091AF0u) = static_cast<uint8_t>(g_sh3_config.sh4_res_preset);
        int l = g_sh3_config.sh4_language;
        if (l >= 1 && l <= 5) MEM8(kSh4OptLanguage) = static_cast<uint8_t>(l);
        else if (l == 9) MEM8(kSh4OptLanguage) = 1u;
    }
    s_known_bgm = MEM8(kSh4OptBgm);
    s_known_se = MEM8(kSh4OptSe);
    sub_00524320_gen();
}

// Save slot records: 0x0107C1A0 + mode*0x5E4 + 0x10 + slot*0x30 (+0x10 status 7 = used, +0x12 location,
// +0x14 play time in 1/30 s, +0x24 difficulty, +0x2C number of saves).
Sh4SlotInfo sh4_save_slot_info(uint32_t mode, int slot) {
    Sh4SlotInfo s{};
    if (slot < 0 || slot >= 30 || mode > 15u) return s;
    uint32_t e = 0x0107C1A0u + mode * 0x5E4u + 0x10u + static_cast<uint32_t>(slot) * 0x30u;
    s.used = MEM16(e + 0x10u) == 7u;
    s.location = MEM16(e + 0x12u);
    s.time = MEM32(e + 0x14u);
    s.difficulty = static_cast<int>(MEM32(e + 0x24u));
    s.saves = static_cast<int>(MEM32(e + 0x2Cu));
    return s;
}
// SH4 fades its own save/load screen in for a few frames before the slot-list input runs; the HD
// screen takes over from the first of those frames so the original never flashes up.
static void sh4_saveload_early(bool save_mode) {
    if (!sh4_hd_pause_enabled()) return;
    bool click = false, back = false;
    sh4_saveload_list_frame(save_mode, 0u, static_cast<int>(MEM32(0x013D1A5Cu)), static_cast<int>(MEM32(0x013D1AB0u)), &click, &back);
}
// In-game save task tick (sub-state = word at task+0x410).
extern "C" void sub_00571130(void) {
    uint32_t task = MEM32(g_esp + 4u);
    uint32_t sub = task ? MEM16(task + 0x410u) : 0u;
    if (sub != s_sl_save_sub && getenv("SH4_LOG_SAVE")) rt_log("SH4SAVE f=%d save sub %u -> %u", rt_frame, s_sl_save_sub, sub);
    s_sl_save_sub = sub;
    s_sl_task_frame = rt_frame;
    if (sub < 7u) sh4_saveload_early(true);   // opening (before the list input runs)
    if (sh4_hd_pause_enabled()) {
        // Save task phases: 120-122/300 saving, 153-154 saved, 201-202/302 deleting, 203-204 deleted.
        if ((sub >= 120u && sub <= 122u) || sub == 300u) sh4_saveload_status_frame(3);
        else if (sub == 153u || sub == 154u) sh4_saveload_status_frame(4);
        else if (sub == 201u || sub == 202u || sub == 302u) sh4_saveload_status_frame(5);
        else if (sub == 203u || sub == 204u) sh4_saveload_status_frame(6);
        else if (sub >= 7u) sh4_saveload_hold_frame(false);   // between list / question / message: keep HD up
    }
    sub_00571130_gen();
}
// Save/load slot list input (mode in EAX). 30 slots, cursor *(0x013D1AB0 + mode*4), top row *(0x013D1A5C + mode*4).
extern "C" void sub_00570F30(void) {
    if (!sh4_hd_pause_enabled()) { sub_00570F30_gen(); return; }
    uint32_t mode = g_eax;
    if (mode > 15u) { sub_00570F30_gen(); return; }
    uint32_t cur_a = 0x013D1AB0u + mode * 4u, top_a = 0x013D1A5Cu + mode * 4u;
    bool save_mode = (rt_frame - s_sl_task_frame) <= 1;
    if (getenv("SH4_LOG_SAVE")) {
        static uint32_t last = 0xFFFFFFFFu;
        uint32_t key = (mode << 16) ^ (MEM32(cur_a) << 8) ^ MEM32(top_a);
        if (key != last) {
            last = key;
            uint32_t e = 0x0107C1A0u + mode * 0x5E4u;
            rt_log("SH4SAVE f=%d list mode=%u cur=%u top=%u save=%d rec0: %08X %08X %08X %08X | %08X %08X %08X %08X", rt_frame, mode,
                   MEM32(cur_a), MEM32(top_a), save_mode ? 1 : 0, MEM32(e), MEM32(e + 4), MEM32(e + 8), MEM32(e + 12),
                   MEM32(e + 0x20), MEM32(e + 0x24), MEM32(e + 0x28), MEM32(e + 0x50));
        }
    }
    bool click = false, back = false;
    int hover = sh4_saveload_list_frame(save_mode, mode, static_cast<int>(MEM32(top_a)), static_cast<int>(MEM32(cur_a)), &click, &back);
    if (hover >= 0) {
        int slot = static_cast<int>(MEM32(top_a)) + hover;
        if (slot >= 0 && slot < 30 && static_cast<int>(MEM32(cur_a)) != slot) {
            MEM32(cur_a) = static_cast<uint32_t>(slot);
        }
    }
    if (click) sh4_ui_tap_key(0x1Cu);   // Return = confirm
    if (back) sh4_ui_tap_key(0x01u);    // Escape = back
    Sh4MenuMouseMute mute(true);
    sub_00570F30_gen();
}
// Save task Yes/No prompt input (cursor 0x013D1A00: 0 Yes, 1 No).
extern "C" void sub_00570590(void) {
    if (!sh4_hd_pause_enabled()) { sub_00570590_gen(); return; }
    uint32_t ret = MEM32(g_esp);
    static uint32_t s_last_ret = 0;
    if (ret != s_last_ret && getenv("SH4_LOG_SAVE")) rt_log("SH4SAVE f=%d yes/no from %08X", rt_frame, ret);
    s_last_ret = ret;
    int kind = (ret == 0x0057161Eu) ? 0 : (ret == 0x005717DDu) ? 1 : 2;   // overwrite / delete / other
    bool click = false;
    int hover = sh4_saveload_yn_frame(static_cast<int>(MEM32(0x013D1A00u)), kind, &click);
    if (hover >= 0 && static_cast<int>(MEM32(0x013D1A00u)) != hover) {
        MEM32(0x013D1A00u) = static_cast<uint32_t>(hover);
    }
    if (click) sh4_ui_tap_key(0x1Cu);
    Sh4MenuMouseMute mute(true);
    sub_00570590_gen();
}
extern "C" void sub_004F7080_gen(void);
extern "C" void sub_004F7080(void) { sub_004F7080_gen(); sh4_ots_after_camera_publish(); }
extern "C" void sub_005415E0_gen(void);
extern "C" void sub_005415E0(void) {   // weapon target search (nearest enemy) -> free aim with the shoulder camera
    uint32_t pick = 0u;
    if (sh4_free_aim_search(&pick)) {
        if (getenv("SH4_LOG_AIM")) rt_log("SH4AIMS f=%d from %08X mode=%u -> %08X", rt_frame, MEM32(g_esp), MEM32(g_esp + 4u), pick);
        g_eax = pick;
        g_esp += 4u;   // ret (cdecl: the caller pops the mode argument)
        return;
    }
    sub_005415E0_gen();
}
bool sh4_ots_audio_view(float out[16]);   // sh4_controls.cpp
extern "C" void sub_0056C860_gen(void);
extern "C" void sub_0056C860(void) {   // sound pan angle (eax = position): from Henry, not the shoulder camera
    // (0x00FD5AC0 = camera world matrix copy; SH4 inverts it and takes atan2 of the local position)
    float v[16];
    if (!sh4_ots_audio_view(v)) { sub_0056C860_gen(); return; }
    float *view = static_cast<float *>(GPTR(0x00FD5AC0u)), saved[16];
    memcpy(saved, view, 64);
    static const bool log = getenv("SH4_LOG_AUDIO") != nullptr;
    if (log) {   // dev: direction of a sound from the camera vs from Henry (view-space x / z, angle)
        static Uint64 next = 0, next_near = 0;
        const float *pp = static_cast<const float *>(GPTR(g_eax));
        const uint32_t pl0 = MEM32(0x00FD5BA0u);
        const bool near_henry = pl0 && fabsf(pp[0] - MEMF(pl0 + 0x40u)) < 150.0f && fabsf(pp[2] - MEMF(pl0 + 0x48u)) < 150.0f;
        Uint64 &nx = near_henry ? next_near : next;
        if (SDL_GetTicks() >= nx) {
            nx = SDL_GetTicks() + 500u;
            const float *p = pp;
            auto vx = [&](const float *m) { return (p[0] - m[12]) * m[0] + (p[1] - m[13]) * m[1] + (p[2] - m[14]) * m[2]; };
            auto vz = [&](const float *m) { return (p[0] - m[12]) * m[8] + (p[1] - m[13]) * m[9] + (p[2] - m[14]) * m[10]; };
            const uint32_t pl = MEM32(0x00FD5BA0u);
            rt_log("SH4AUD src=(%.0f %.0f %.0f) henry=(%.0f %.0f) cam x=%.0f z=%.0f ang=%.1f  henry x=%.0f z=%.0f ang=%.1f", p[0], p[1],
                   p[2], pl ? MEMF(pl + 0x40u) : 0.0f, pl ? MEMF(pl + 0x48u) : 0.0f, vx(saved), vz(saved),
                   atan2f(vx(saved), vz(saved)) * 57.3f, vx(v), vz(v), atan2f(vx(v), vz(v)) * 57.3f);
        }
    }
    memcpy(view, v, 64);
    sub_0056C860_gen();
    memcpy(view, saved, 64);
}
extern "C" void sub_00536BA0_gen(void);
extern "C" void sub_00536BA0(void) {   // Henry's own sounds (footsteps, grunts): pan angle 0x010A1D70 from the
    // same camera matrix copy; with the shoulder camera from just behind Henry, so they come from the centre
    float v[16];
    if (!sh4_ots_audio_view(v)) { sub_00536BA0_gen(); return; }
    float *view = static_cast<float *>(GPTR(0x00FD5AC0u)), saved[16];
    memcpy(saved, view, 64);
    memcpy(view, v, 64);
    sub_00536BA0_gen();
    memcpy(view, saved, 64);
    static const bool log = getenv("SH4_LOG_AUDIO") != nullptr;
    static Uint64 next = 0;
    if (log && SDL_GetTicks() >= next) {
        next = SDL_GetTicks() + 500u;
        rt_log("SH4AUD henry pan angle=%.1f vol=%.2f", MEMF(0x010A1D70u) * 57.3f, MEMF(0x010A1D74u));
    }
}
extern "C" void sub_00561A20_gen(void);
extern "C" void sub_00561A20(void) {   // room collision mesh -> 0x012F6D78 (set on every room load)
    sub_00561A20_gen();
    sh4_collision_mesh_set(MEM32(0x012F6D78u));
}
extern "C" void sub_0055BE90_gen(void);
extern "C" void sub_0055BE90(void) {   // render view := matrix (shoulder camera held through attacks / examining)
    static const bool log_cam = getenv("SH4_LOG_CAM") != nullptr;
    if (log_cam) {
        static uint32_t s_m = 0, s_c = 0;
        const uint32_t m = MEM32(g_esp + 4u), c = MEM32(g_esp);
        if (m != s_m || c != s_c) rt_log("SH4VIEW f=%d mat=%08X from %08X", rt_frame, m, c);
        s_m = m; s_c = c;
    }
    if (!sh4_photo_active()) sh4_ots_override_view(MEM32(g_esp + 4u), MEM32(g_esp));
    sub_0055BE90_gen();
}

// Per-frame gameplay steps (menu dispatcher + step table 0x0062BD00[frame mode]). Photo mode replaces the
// frame with "draw only, our camera" (sh4_photo.cpp).
extern "C" void sub_004EF980_gen(void);
// Film grain (mode 1) and dust specks (mode 0): 0x00567040(mode, strength). The strength comes from the room
// data on the PS2 alpha scale (0x80 = opaque) and the PC port used it as a D3D alpha (0xFF = opaque), so the
// grain was drawn at half the strength the PS2 shows (measured against PCSX2: frame-to-frame grain 0.42 vs
// 0.64 mean, doubled 0.72). Doubling restores the PS2 look; SH4_GRAIN_PC=1 keeps the PC port's strength.
extern "C" void sub_00567040_gen(void);
extern "C" void sub_00567040(void) {
    static const bool pc_strength = getenv("SH4_GRAIN_PC") != nullptr;
    if (!pc_strength) {
        int32_t a = static_cast<int32_t>(MEM32(g_esp + 8u));
        if (a > 0) MEM32(g_esp + 8u) = static_cast<uint32_t>(a * 2 > 0xFF ? 0xFF : a * 2);
    }
    sub_00567040_gen();
}

// Screen flicker 0x00565A00 (event effect: ghost damage / hauntings). Same bug as the grain: its alpha is computed
// on the PS2 0x80 = 1.0 scale and handed to the flat-quad draw 0x00566240 as a D3D alpha. Measured in PCSX2 with
// flicker forced to 0x80 (Room 302 bathroom): PS2 flashes reach +51 brightness, the PC's at most +32 (the flicker
// table peaks at 0x20 -> alpha 32/255); doubled the PC reaches the PS2 range. The blur 0x00565C30 is fine - its
// draw 0x00567A30 converts the colour with the port's PS2->D3D helper 0x005637A0 (x2, clamp).
// SH4_GRAIN_PC=1 keeps the PC port's strength for grain and flicker.
static int s_fx_ps2_alpha = 0;
static bool sh4_fx_pc_strength(void) {
    static const bool pc = getenv("SH4_GRAIN_PC") != nullptr;
    return pc;
}
static void sh4_fx_double_alpha(uint32_t arg_addr) {
    uint32_t c = MEM32(arg_addr);
    uint32_t a = (c >> 24) * 2u;
    MEM32(arg_addr) = (c & 0x00FFFFFFu) | ((a > 0xFFu ? 0xFFu : a) << 24);
}
extern "C" void sub_00565A00_gen(void);
extern "C" void sub_00565A00(void) {
    s_fx_ps2_alpha += sh4_fx_pc_strength() ? 0 : 1;
    sub_00565A00_gen();
    s_fx_ps2_alpha = 0;
}
extern "C" void sub_00566240_gen(void);
extern "C" void sub_00566240(void) {   // (blend-state block *, ARGB)
    if (s_fx_ps2_alpha) sh4_fx_double_alpha(g_esp + 8u);
    sub_00566240_gen();
}

extern "C" void sub_004EF980(void) {
    if (sh4_photo_frame_step()) {
        g_esp += 4u;   // ret
        return;
    }
    sub_004EF980_gen();
}
extern "C" void sub_0055BE50_gen(void);
extern "C" void sub_0055BE50(void) {   // projection FOV
    float fov = MEMF(g_esp + 4u);
    float o = sh4_photo_active() ? fov : sh4_ots_override_fov(fov);
    if (o != fov) MEMF(g_esp + 4u) = o;
    sh4_photo_note_fov(o);
    sub_0055BE50_gen();
}
extern "C" void sub_0052F260_gen(void);
extern "C" void sub_0052F260(void) { sub_0052F260_gen(); sh4_ots_after_cam_heading(); }
extern "C" void sub_0052D710(void) { s_ctrl_calls[0]++; sh4_controls_note_ctrl(); sh4_controls_note_tp_turn(); sub_0052D710_gen(); }
extern "C" void sub_0052DBD0(void) { s_ctrl_calls[1]++; sh4_controls_note_ctrl(); sub_0052DBD0_gen(); }
extern "C" void sub_00534590(void) { s_ctrl_calls[2]++; sh4_controls_note_ctrl(); sh4_controls_note_tp_turn(); sub_00534590_gen(); }
extern "C" void sub_00534620(void) { s_ctrl_calls[3]++; sh4_controls_note_ctrl(); sh4_controls_note_tp_turn(); sub_00534620_gen(); }
static void sh4_ctrl_probe_tick(void) {
    static const bool on = getenv("SH4_LOG_CTRL") != nullptr;
    if (!on) return;
    static Uint64 next = 0;
    Uint64 now = SDL_GetTicks();
    if (now < next) return;
    next = now + 1000u;
    rt_log("SH4CTRL t=%.1f world=%u state=%u player=%08X calls=%d,%d,%d,%d pitch=%.3f yaw=%.3f", now * 0.001,
           MEM32(0x00FD5A90u), MEM32(0x01236D4Cu), MEM32(0x00FD5BA0u), s_ctrl_calls[0], s_ctrl_calls[1],
           s_ctrl_calls[2], s_ctrl_calls[3], MEMF(0x01083510u), MEMF(0x01083514u));
    uint32_t pl = MEM32(0x00FD5BA0u);
    if (pl) rt_log("SH4CTRL   player yaw=%.3f pitch=%.3f pos=(%.1f %.1f) active=%d", MEMF(pl + 0x84u), MEMF(pl + 0x80u), MEMF(pl + 0x40u), MEMF(pl + 0x48u),
                   sh4_player_control_active() ? 1 : 0);
    if (pl) {
        const uint32_t anim = MEM32(pl + 0x1B8u);
        rt_log("SH4CTRL   act=%u sub=%u kind=%u 220=%u 228=%u 3b0=%u 3b8=%u anim=%08X clock=%d",
               MEM32(pl + 0x214u), MEM32(pl + 0x218u), MEM32(pl + 0x3A8u), MEM32(pl + 0x220u), MEM32(pl + 0x228u),
               MEM32(pl + 0x3B0u), MEM32(pl + 0x3B8u), anim, anim ? static_cast<int32_t>(MEM32(anim + 0x34u)) : 0);
    }
    s_ctrl_calls[0] = s_ctrl_calls[1] = s_ctrl_calls[2] = s_ctrl_calls[3] = 0;
}

// Dev aid: SH4_WARP="world,entry" asks SH4 to change world exactly like a door/hole does
// (0x004F72B0(world, entry) -> requested world 0x00FD5AA0, entry 0x00FD5AA4), a few seconds after
// the player first has control in Room 302 (world 1, o_3ldk). Worlds (0x0062FF08 table): 1 Room 302,
// 2 subway, 3 forest, 4 water prison, 5 building, 6 home, 7 hospital. Logs every world/room change.
extern "C" void sub_004F72B0(void);
// Dev: SH4_KEYFILE commands that must run inside the game frame ("equip <hex id>", "warp <world> <entry>",
// "chars" = log every character: pointer, type, state, position).
static int s_dev_equip = -1, s_dev_warp_w = -1, s_dev_warp_e = 0;
static int64_t s_dev_gamma = -1;
static int s_dev_fx[5] = {-1, 0, 0, 0, 0};
static bool s_dev_chars = false;
static uint32_t s_dev_call_va = 0, s_dev_call_args[2] = {0, 0};
static int s_dev_call_n = 0;
void sh4_dev_command(const char *line) {
    unsigned id = 0, va = 0, a0 = 0, a1 = 0;
    int w = 0, e = 0, na = 0;
    if ((na = sscanf(line, "devcall %x %x %x", &va, &a0, &a1)) >= 1 && strncmp(line, "devcall", 7) == 0) {
        s_dev_call_va = va; s_dev_call_args[0] = a0; s_dev_call_args[1] = a1; s_dev_call_n = na - 1;
    }
    else if (sscanf(line, "equip %x", &id) == 1) s_dev_equip = static_cast<int>(id);
    else if (sscanf(line, "warp %d %d", &w, &e) == 2) { s_dev_warp_w = w; s_dev_warp_e = e; }
    else if (strncmp(line, "chars", 5) == 0) s_dev_chars = true;
    else if (sscanf(line, "gamma %x", &id) == 1) s_dev_gamma = id;
    else if (sscanf(line, "fx %d %d %d %d %d", &s_dev_fx[0], &s_dev_fx[1], &s_dev_fx[2], &s_dev_fx[3], &s_dev_fx[4]) == 5) {}   // SH4 Brightness value, e.g. 0F0F0F = 1.5
    else if (sscanf(line, "fps %d", &w) == 1) s_dev_fps = w;
    else {
        float r[6];
        if (sscanf(line, "rig %f %f %f %f %f %f", &r[0], &r[1], &r[2], &r[3], &r[4], &r[5]) == 6) sh4_ots_set_rig(r);
    }
}
static void sh4_dev_commands_tick(void) {
    if (MEM32(0x01236D4Cu) != 6u) return;
    if (s_dev_equip >= 0) {
        // Weapon id only (stance, aiming and shooting logic follow it; the held model stays). Calling SH4's
        // equip 0x00544DF0 from here hung the game (it loads the weapon model).
        rt_log("SH4DEV weapon id %02X (was %02X)", s_dev_equip, MEM32(0x010A1164u));
        MEM32(0x010A1164u) = static_cast<uint32_t>(s_dev_equip);
        s_dev_equip = -1;
    }
    if (s_dev_call_va) {   // dev: "devcall <va> [a0] [a1]" calls a guest function (cdecl) inside the game frame
        uint32_t r = guest_call(s_dev_call_va, s_dev_call_n, s_dev_call_args, 0);
        rt_log("SH4DEV devcall %08X(%08X, %08X) n=%d -> %08X", s_dev_call_va, s_dev_call_args[0], s_dev_call_args[1], s_dev_call_n, r);
        s_dev_call_va = 0;
    }
    if (s_dev_fx[0] >= 0) {   // force SH4's screen-effect targets (grain, dust, flicker, wave, blur) like an event does
        for (int i = 0; i < 5; i++) MEM16(0x00FCA114u + 2u * i) = static_cast<uint16_t>(s_dev_fx[i]);
        rt_log("SH4DEV fx %d %d %d %d %d", s_dev_fx[0], s_dev_fx[1], s_dev_fx[2], s_dev_fx[3], s_dev_fx[4]);
    }
    if (s_dev_gamma >= 0) {
        uint32_t g = static_cast<uint32_t>(s_dev_gamma);
        rt_log("SH4DEV gamma %06X", g);
        guest_call(0x005212E0u, 1, &g, 0);
        s_dev_gamma = -1;
    }
    if (s_dev_warp_w >= 0) {
        rt_log("SH4DEV warp world=%d entry=%d", s_dev_warp_w, s_dev_warp_e);
        const uint32_t args[2] = {static_cast<uint32_t>(s_dev_warp_w), static_cast<uint32_t>(s_dev_warp_e)};
        guest_call(0x004F72B0u, 2, args, 0);
        s_dev_warp_w = -1;
    }
    if (s_dev_chars) {
        s_dev_chars = false;
        uint32_t c = MEM32(0x00FCEFC0u);
        for (int n = 0; c && n < 64; n++) {
            const uint32_t d = MEM32(c + 0x408u);
            rt_log("SH4CHAR %08X type=%u state=%u pos=(%.0f %.0f %.0f)", c, MEM32(d + 0x20u), MEM32(d + 0x3Cu),
                   MEMF(d + 0x10u), MEMF(d + 0x14u), MEMF(d + 0x18u));
            c = MEM32(d + 0x2Cu);
        }
    }
}
static void sh4_dev_warp_tick(void) {
    sh4_dev_commands_tick();
    static uint32_t last_world = 0xFFFFFFFFu, last_room = 0xFFFFFFFFu;
    uint32_t world = MEM32(0x00FD5A90u), room = MEM32(0x00FD5A94u);
    if (world != last_world || room != last_room) {
        rt_log("SH4WORLD f=%d world=%u room=%u", rt_frame, world, room);
        last_world = world; last_room = room;
    }
    {   // dev (SH4_LOG_FX): SH4's screen effects 0x00432F60 - blur, flicker, dust, grain, wave strengths
        static const bool lf = getenv("SH4_LOG_FX") != nullptr;
        static uint64_t last_fx = ~0ull;
        if (lf) {
            uint64_t fx = 0;
            for (int i = 0; i < 5; i++) fx = (fx << 12) | (MEM16(0x00FCA120u + 2u * i) & 0xFFFu);
            if (fx != last_fx) {
                rt_log("SH4FX f=%d w=%u r=%u grain=%d dust=%d flicker=%d wave=%d blur=%d", rt_frame, world, room,
                       static_cast<int16_t>(MEM16(0x00FCA120u)), static_cast<int16_t>(MEM16(0x00FCA122u)),
                       static_cast<int16_t>(MEM16(0x00FCA124u)), static_cast<int16_t>(MEM16(0x00FCA126u)),
                       static_cast<int16_t>(MEM16(0x00FCA128u)));
                last_fx = fx;
            }
        }
    }
    static int warp_world = -2, warp_entry = 0;
    if (warp_world == -2) {
        warp_world = -1;
        if (const char *e = getenv("SH4_WARP")) {
            if (sscanf(e, "%d,%d", &warp_world, &warp_entry) < 1) warp_world = -1;
        }
    }
    // Dev aid: SH4_DEV_SAVE=1 opens the in-game save screen (what the Room 302 notebook does,
    // 0x00571AC0) a few seconds after the player first has control.
    static int dev_save = -1;
    static unsigned dev_save_ms = 3000u;
    if (dev_save < 0) {
        const char *ds = getenv("SH4_DEV_SAVE");   // value = seconds of play before opening it
        dev_save = ds ? 1 : 0;
        if (ds && atoi(ds) > 1) dev_save_ms = static_cast<unsigned>(atoi(ds)) * 1000u;
    }
    if (dev_save == 1) {
        static Uint64 save_ms = 0;
        bool play = MEM32(0x01236D4Cu) == 6u && world == 1u && MEM32(0x00FD5AA0u) == 0u && MEM32(0x00FD5BA0u) != 0u;
        if (!play) save_ms = 0;
        else {
            Uint64 now = SDL_GetTicks();
            if (!save_ms) save_ms = now;
            if (now - save_ms > dev_save_ms) {
                rt_log("SH4DEV running the Room 302 notebook save event");
                MEM8(0x00FD1575u) = 0u;   // event step
                dev_save = 2;
            }
        }
    }
    if (dev_save == 2) {
        // Drive the notebook event (0x004CCDC0) every frame like SH4's event system does:
        // fade out, pause the scene, save screen task, fade back in, resume.
        static int steps = 0;
        uint8_t before = MEM8(0x00FD1575u);
        guest_call(0x004CCDC0u, 0, nullptr, 0);
        uint8_t after = MEM8(0x00FD1575u);
        if (after != before) rt_log("SH4DEV notebook event step %u -> %u", before, after);
        if (++steps > 30 * 300 || after > 5u) { dev_save = 3; rt_log("SH4DEV notebook event finished"); }
    }
    if (warp_world < 0) return;
    static Uint64 ready_ms = 0;
    bool in_play = MEM32(0x01236D4Cu) == 6u && world == 1u && MEM32(0x00FD5AA0u) == 0u;
    if (!in_play) { ready_ms = 0; return; }
    Uint64 now = SDL_GetTicks();
    if (!ready_ms) ready_ms = now;
    if (now - ready_ms < 3000u) return;
    rt_log("SH4WARP request world=%d entry=%d", warp_world, warp_entry);
    g_esp -= 4u; MEM32(g_esp) = static_cast<uint32_t>(warp_entry);
    g_esp -= 4u; MEM32(g_esp) = static_cast<uint32_t>(warp_world);
    g_esp -= 4u; MEM32(g_esp) = 0u;
    sub_004F72B0();
    g_esp += 8u;
    warp_world = -1;   // once
}

// Auto frame rate: SH4 advances a fixed 1/rate step per frame, so when the PC can't render the chosen
// rate (path tracing, 4K, ...) the whole game runs in slow motion (measured: "120" rendering at 75 FPS
// played cutscenes and walking at ~0.6x). The governor measures the real frame period and the frame's
// work time (QPC ns; the frame started at its deadline 0x00ECB330, set by the main loop after this
// wrapper) and runs the game at the highest rate it can actually hold: down after 0.75 s below 92 %,
// up after 3 s with the work fitting in 80 % of the next rate's frame. Loading hitches are ignored.
static uint32_t s_auto_rate = 0;      // rate the game runs at (applied only at safe points)
static uint32_t s_auto_reco = 0;      // rate the governor recommends
uint32_t sh4_effective_fps(void) { return s_auto_rate ? s_auto_rate : 30u; }
// Objects store the rate when they are created (cutscene / animation speeds, timers): a rate change in
// the middle of a scene plays it at old/new speed (measured: a scene loaded at 120 then run at 72 played
// at 0.6x). So the rate only changes at safe points - a world/room change (before the new room's
// objects are set up) or outside gameplay (title, loading) - and the governor only recommends.
static uint32_t sh4_auto_rate(uint32_t want) {
    static const bool off = [] { const char *e = getenv("SH4_FPS_AUTO"); return e && e[0] == '0'; }();
    static const uint32_t kLadder[] = {30u, 40u, 45u, 50u, 60u, 72u, 80u, 90u, 100u, 120u, 144u, 165u, 240u};
    static uint64_t last_ns = 0;
    static double ema_dt = 0.0, ema_work = 0.0, down_t = 0.0, up_t = 0.0;
    // Up-steps only see CPU work; a GPU-bound PC (path tracing) looks idle and then fails the new rate.
    // After a failed up-step the rate is capped there and the wait before retrying doubles (20 s .. 10 min).
    static double clock_s = 0.0, last_up_s = -100.0, ceiling_until_s = 0.0, backoff_s = 20.0;
    static uint32_t ceiling = 0u, last_world = 0xFFFFFFFFu, last_room = 0xFFFFFFFFu;
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q);
    QueryPerformanceFrequency(&f);
    const uint64_t now = static_cast<uint64_t>((static_cast<double>(q.QuadPart) * 1e9) / static_cast<double>(f.QuadPart));
    const uint64_t deadline = static_cast<uint64_t>(MEM32(0x00ECB330u)) | (static_cast<uint64_t>(MEM32(0x00ECB334u)) << 32);
    uint32_t &run = s_auto_rate, &reco = s_auto_reco;

    // Safe point?
    const uint32_t world = MEM32(0x00FD5A90u), room = MEM32(0x00FD5A94u);
    const bool safe = run == 0u || MEM32(0x01236D4Cu) != 6u || world != last_world || room != last_room;
    last_world = world;
    last_room = room;

    if (off || want <= 30u) {
        reco = want;
        if (safe) run = want;
        last_ns = now;
        ema_dt = ema_work = down_t = up_t = 0.0;
        return run ? run : want;
    }
    static uint32_t last_want = 0u;
    if (want != last_want) { reco = want; last_want = want; ceiling = 0u; }   // new choice in Options
    if (reco == 0u || reco > want) reco = want;
    if (safe && run != reco) {
        if (run) rt_log("Game frame rate auto: now running at %u (safe point: %s)", reco,
                        MEM32(0x01236D4Cu) != 6u ? "not in game" : "room change");
        run = reco;
        ema_dt = 1.0 / run;
        down_t = up_t = 0.0;
    }
    if (last_ns == 0u) { last_ns = now; return run; }
    const double dt = static_cast<double>(now - last_ns) * 1e-9;
    const uint64_t start = (deadline > last_ns && deadline < now) ? deadline : last_ns;
    const double work = static_cast<double>(now - start) * 1e-9;
    last_ns = now;
    if (dt > 0.1 || dt <= 0.0) return run;   // loading / hitch: don't judge on it
    clock_s += dt;
    if (ema_dt <= 0.0) { ema_dt = dt; ema_work = work; }
    ema_dt += (dt - ema_dt) * 0.05;
    ema_work += (work - ema_work) * 0.05;
    const double fps = 1.0 / ema_dt;
    // Down: the PC can't hold the running rate.
    if (run > 30u && fps < run * 0.92) {
        down_t += dt;
        if (down_t > 0.75) {
            uint32_t to = 30u;
            for (uint32_t r : kLadder) if (r <= want && r <= fps * 0.97) to = r;
            if (to < reco) {
                rt_log("Game frame rate auto: %u -> %u at the next room change (PC renders %.0f FPS)", run, to, fps);
                if (clock_s - last_up_s < 15.0) {   // the last up-step didn't hold: stay below it for a while
                    ceiling = to;
                    ceiling_until_s = clock_s + backoff_s;
                    backoff_s = std::min(backoff_s * 2.0, 600.0);
                }
                reco = to;
            }
            down_t = 0.0;
        }
    } else {
        down_t = 0.0;
    }
    // Up: holding the running rate with CPU headroom for the next one.
    uint32_t next = 0u;
    for (uint32_t r : kLadder) if (r > run && r <= want) { next = r; break; }
    if (ceiling && clock_s >= ceiling_until_s) ceiling = 0u;
    if (ceiling && next > ceiling) next = 0u;
    if (next && reco <= run && fps >= run * 0.97 && ema_work < 0.80 / next) {
        up_t += dt;
        if (up_t > 3.0) {
            rt_log("Game frame rate auto: %u -> %u at the next room change (frame work %.1f ms)", run, next, ema_work * 1e3);
            reco = next;
            last_up_s = clock_s;
            up_t = 0.0;
        }
    } else {
        up_t = 0.0;
    }
    return run;
}

// ---- Motion smoothing (d3d12_interp.cpp) ------------------------------------------------------------
// The game keeps running 30 frames a second; the renderer adds blended frames in between. Here, at the end
// of each game frame (before SH4 schedules the next one), it is told when this frame started (deadline
// 0x00ECB330, guest QPC = ns), how long until the next (period 0x00610DDC, doubled once when 0x00ECB218
// is set) and whether the camera cut (no blending across a cut).
void dx_interp_tick_end(uint64_t deadline, uint64_t period, int k, bool cut);
int sh4_motion_smoothing_k(void) {
    static int env = -1;
    if (env < 0) { const char *e = getenv("SH4_INTERP"); env = e ? atoi(e) : 0; }
    if (env >= 1) return std::min(env, 8);
    // Display -> Frame Rate "60 FPS (Smoothed)": one in-between frame per game frame (the game logic stays 30).
    return (!kSh4HighFpsEnabled && g_sh3_config.game_fps >= 60) ? 2 : 1;
}
static void sh4_motion_smoothing_tick(uint32_t rate) {
    const uint64_t deadline = static_cast<uint64_t>(MEM32(0x00ECB330u)) | (static_cast<uint64_t>(MEM32(0x00ECB334u)) << 32);
    uint64_t period = MEM32(0x00610DDCu);
    if (MEM32(0x00ECB218u)) period *= 2u;
    const int k = rate == 30u ? sh4_motion_smoothing_k() : 1;   // only on top of the original 30 FPS logic
    static float pe[3], pf[3];
    static uint32_t pworld = 0, proom = 0;
    const float *m = static_cast<const float *>(GPTR(0x00FD5B00u));
    const float de = sqrtf((m[12] - pe[0]) * (m[12] - pe[0]) + (m[13] - pe[1]) * (m[13] - pe[1]) + (m[14] - pe[2]) * (m[14] - pe[2]));
    const float dot = m[8] * pf[0] + m[9] * pf[1] + m[10] * pf[2];
    const uint32_t world = MEM32(0x00FD5A90u), room = MEM32(0x00FD5A94u);
    const bool cut = de > 250.0f || dot < 0.85f || world != pworld || room != proom;
    for (int i = 0; i < 3; i++) { pe[i] = m[12 + i]; pf[i] = m[8 + i]; }
    pworld = world;
    proom = room;
    dx_interp_tick_end(deadline, period, k, cut);
}

extern "C" void sub_0055ABF0(void) {
    sub_0055ABF0_gen();
    uint32_t want = sh4_auto_rate(sh4_wanted_fps());
    uint64_t freq = static_cast<uint64_t>(MEM32(0x013DC398u)) | (static_cast<uint64_t>(MEM32(0x013DC39Cu)) << 32);
    if (freq == 0u) return;
    if (want != s_game_fps || MEM32(0x005D5248u) != want) {
        if (want == sh4_wanted_fps()) rt_log("Game frame rate %u -> %u", MEM32(0x005D5248u), want);
        s_game_fps = want;
    }
    MEM32(0x005D5248u) = want;
    MEM32(0x00610DDCu) = static_cast<uint32_t>(freq / want);
    sh4_tick30_advance(want);
    sh4_dev_warp_tick();
    sh4_ctrl_probe_tick();
    sh4_controls_frame();
    sh4_inventory_game_frame();
    {   // Dev: SH4_TEST_LANG="secs,lang" switches the language like the options row does (live switch test).
        // "secs,lang[;secs,lang...]"
        static float tl_at[16];
        static int tl_lang[16], tl_n = -1, tl_i = 0;
        if (tl_n < 0) {
            tl_n = 0;
            for (const char *e = getenv("SH4_TEST_LANG"); e && *e && tl_n < 16;) {
                if (sscanf(e, "%f,%d", &tl_at[tl_n], &tl_lang[tl_n]) == 2) tl_n++;
                e = strchr(e, ';');
                if (e) e++;
            }
        }
        if (tl_i < tl_n && SDL_GetTicks() >= static_cast<Uint64>(tl_at[tl_i] * 1000.0f)) sh4_set_language(tl_lang[tl_i++]);
    }
    {   // Position trail (always on, 1/s): lets a bug at "4:21" in a player's video be found and re-created.
        static Uint64 s_next_pos = 0;
        const Uint64 now_ms = SDL_GetTicks();
        // Dev: SH4_TELEPORT="x,z[,yaw]" puts Henry there 3 s after he first has control (re-create a spot).
        static float tp[3] = {0, 0, 0};
        static int tp_n = -1;
        static Uint64 tp_at = 0;
        if (tp_n < 0) {
            tp_n = 0;
            if (const char *e = getenv("SH4_TELEPORT")) tp_n = sscanf(e, "%f,%f,%f", &tp[0], &tp[1], &tp[2]);
        }
        if (tp_n >= 2) {
            static const int tp_world = getenv("SH4_TELEPORT_WORLD") ? atoi(getenv("SH4_TELEPORT_WORLD")) : -1;
            const bool world_ok = tp_world < 0 || MEM32(0x00FD5A90u) == static_cast<uint32_t>(tp_world);
            if (sh4_player_control_active() && world_ok && tp_at == 0) tp_at = now_ms + 3000u;
            if (tp_at && now_ms >= tp_at) {
                if (uint32_t pl = MEM32(0x00FD5BA0u)) {
                    MEMF(pl + 0x40u) = tp[0]; MEMF(pl + 0x48u) = tp[1];
                    MEMF(0x00FD5AF0u) = tp[0]; MEMF(0x00FD5AF8u) = tp[1];
                    if (tp_n >= 3) MEMF(pl + 0x84u) = tp[2];
                    rt_log("SH4 teleport -> x=%.1f z=%.1f", tp[0], tp[1]);
                }
                tp_n = 0;
            }
        }
        if (now_ms >= s_next_pos && MEM32(0x01236D4Cu) == 6u) {
            s_next_pos = now_ms + 1000u;
            const uint32_t pl = MEM32(0x00FD5BA0u);
            if (pl) rt_log("SH4POS t=%.1f w=%u r=%u x=%.1f y=%.1f z=%.1f yaw=%.3f pitch=%.3f ctrl=%d bp=%.3f vy=%.3f m=%u", now_ms * 0.001,
                           MEM32(0x00FD5A90u), MEM32(0x00FD5A94u), MEMF(pl + 0x40u), MEMF(pl + 0x44u), MEMF(pl + 0x48u),
                           MEMF(pl + 0x84u), MEMF(0x01083510u), sh4_player_control_active() ? 1 : 0,
                           MEMF(pl + 0x80u), MEMF(0x01083514u), MEM32(0x010834C0u));
        }
    }
    static const char *log_cam_env = getenv("SH4_LOG_CAM");
    static const bool log_cam = log_cam_env != nullptr;
    static const bool log_every = log_cam && log_cam_env[0] == '2';
    if (log_cam) {   // dev: camera + player twice a second (SH4_LOG_CAM=2: every frame)
        static Uint64 next = 0;
        Uint64 now = SDL_GetTicks();
        if (log_every || now >= next) {
            next = now + 500u;
            rt_log("SH4PLR t=%.2f f=%d x=%.2f z=%.2f yaw=%.4f", now * 0.001, rt_frame, MEMF(0x00FD5AF0u),
                   MEMF(0x00FD5AF8u), MEMF(0x01083514u));
            const uint32_t m = 0x00F4E720u;
            rt_log("SH4CAM t=%.1f f=%d rate=%u pos=(%.2f %.2f %.2f) fwd=(%.3f %.3f %.3f)", now * 0.001, rt_frame, want,
                   MEMF(m + 48u), MEMF(m + 52u), MEMF(m + 56u), MEMF(m + 8u), MEMF(m + 24u), MEMF(m + 40u));
        }
    }
    sh4_motion_smoothing_tick(want);
}

// HD boot warning: boot splash 0x00518E30, slide 0x0108FA90 (2 = warning), fade 0x0108F990 (0..128).
extern "C" void sub_00518E30_gen(void);
extern "C" void sub_00518E30(void) {
    // SH4 bug at other frame rates: the splash fades/holds for rate * rate / 30 frames
    // (rate * 1/30 * rate) instead of rate frames per second. Use 1/rate for the splash so
    // it lasts the same time at 60 FPS as at 30.
    const uint32_t kOneOver30 = 0x005B7E80u;
    float saved = MEMF(kOneOver30);
    uint32_t rate = MEM32(0x005D5248u);
    if (rate != 30u && rate != 0u) MEMF(kOneOver30) = 1.0f / static_cast<float>(rate);
    sub_00518E30_gen();
    MEMF(kOneOver30) = saved;
    if (sh4_hd_pause_enabled() && MEM32(0x0108FA90u) == 2u) {
        float f = MEMF(0x0108F990u) / 128.0f;
        sh4_boot_warning_frame(f >= 0.0f ? f : 0.0f);
    }
}

// HD title: SH4's title state 0x0052A760 (sub-state 2 fade-in, 3 menu, 4 attract, 100 fade-out)
// calls the menu tick 0x00528A50 (sub-state 0 build, 1 main list, 2 New Game difficulty list).
// With UI Style = Definitive the HD title (sh4_hd_options.cpp) draws over the native title and
// feeds the native menu: cursor moves via 0x00552490, confirm/cancel as synthesized key presses.
extern "C" void sub_0052A760_gen(void);
extern "C" void sub_00552490(void);   // menu_set_cursor(menu, index)

static constexpr uint32_t kStateDepth     = 0x01236D48u;
static constexpr uint32_t kStateStack     = 0x01236D4Cu;
static constexpr uint32_t kTitleMenuObj   = 0x01092920u;
static constexpr uint32_t kTitleCursor    = 0x00655198u;
static constexpr uint32_t kTitleMainCur   = 0x01093AE0u;
static constexpr uint32_t kTitleFade      = 0x0109289Cu;   // 0..128 (128 = black)
static constexpr uint32_t kTitleNextState = 0x00655280u;   // state chosen on leaving the title
static constexpr uint32_t kSavesExist     = 0x013D1A30u;
static constexpr uint32_t kFrameRate      = 0x005D5248u;
static constexpr uint32_t kKeyConfirmT    = 0x005FF28Cu;
static constexpr uint32_t kKeyConfirmPrvT = 0x005FF2BCu;
static constexpr uint32_t kKeyCancelT     = 0x005FF290u;
static constexpr uint32_t kKeyCancelPrvT  = 0x005FF2C0u;
static constexpr uint32_t kKeyTrigCur     = 0x005FF270u;   // menu axes (0x5FF270..27C), 12 key triggers, 12 "previous"
static uint8_t s_keys_saved[0x60];

static uint32_t child_substate(void) {
    uint32_t d = MEM32(kStateDepth);
    return d + 1u < 15u ? MEM32(kStateStack + (d + 1u) * 4u) : 0u;
}

static void sh4_title_apply_gamma_once(void);
extern "C" void sub_0052A760(void) {
    sh4_title_apply_gamma_once();
    float fade = MEMF(kTitleFade) / 128.0f;
    if (!(fade >= 0.0f)) fade = 0.0f;
    uint32_t sub = child_substate();
    // Sub-state 4 = leaving the title; next state 2 (0x00655280) = idle timeout -> attract movie.
    sh4_title_state_frame(sub, fade, sub == 4u && MEM32(kTitleNextState) == 2u);
    sub_0052A760_gen();
}

static const char *title_item_label(uint32_t e) {
    switch (MEM32(e + 4u)) {
    case 6u: return MEM32(e + 12u) ? "Continue" : "New Game";
    case 4u: return "Load Game";
    case 5u: return "Options";
    case 7u: return "Exit";
    default: return "?";
    }
}

static void title_set_cursor(int idx, bool main_list) {
    g_esp -= 4u; MEM32(g_esp) = static_cast<uint32_t>(idx);
    g_esp -= 4u; MEM32(g_esp) = kTitleMenuObj;
    g_esp -= 4u; MEM32(g_esp) = 0u;
    sub_00552490();
    g_esp += 8u;
    MEM32(kTitleCursor) = static_cast<uint32_t>(idx);
    if (main_list) MEM32(kTitleMainCur) = static_cast<uint32_t>(idx);
}

extern "C" void sub_00528A10(void);   // title background idle? (menu accepts input)
extern "C" void sub_005288B0(void);   // title background: skip to idle
static int s_title_pending = 0;
static int s_title_pending_frames = 0;

extern "C" void sub_00528A50(void) {
    if (sh4_options_open()) {
        // HD menu is up over the title: keep the title idle and stop the attract-mode
        // countdown so the intro movie doesn't start behind the menu.
        if (static_cast<int32_t>(MEM32(kTitleIdleTimer)) < 600) MEM32(kTitleIdleTimer) = 600u;
        sh4_title_note_options_open();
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

    bool synth = false;
    uint32_t sub = child_substate();
    if (sh4_hd_pause_enabled() && (sub == 1u || sub == 2u)) {
        const char *labels[8] = {};
        bool enabled[8] = {};
        int count = 0;
        if (sub == 1u) {
            bool saves = MEM32(kSavesExist) != 0u;
            for (; count < 8; count++) {
                uint32_t e = kTitleItems + static_cast<uint32_t>(count) * kTitleItemStride;
                if (MEM32(e) == 0u) break;
                labels[count] = title_item_label(e);
                enabled[count] = !(MEM32(e + 12u) != 0u && !saves);
            }
        } else {
            static const char *kDiff[3] = {"Easy", "Normal", "Hard"};
            for (; count < 3; count++) { labels[count] = kDiff[count]; enabled[count] = true; }
        }
        int sel = static_cast<int>(MEM32(kTitleCursor));
        if (sel < 0 || sel >= count) sel = 0;
        int idx = sel;
        bool input = false;
        int act = sh4_title_menu_input(static_cast<int>(sub), count, labels, enabled, sel, &idx, &input);
        if (input || s_title_pending || act == 2 || act == 3) {
            // What SH4's title state does on any key: reset the idle timer and, if the background
            // is playing one of its animations, skip it so the menu accepts the choice.
            MEM32(kTitleIdleTimer) = MEM32(kFrameRate) * 60u;
            if (guest_call0(sub_00528A10) == 0u) guest_call0(sub_005288B0);
        }
        if (act == 1 && idx >= 0 && idx < count) {
            if (getenv("SH4_LOG_TITLE")) rt_log("SH4TITLE f=%d HD cursor %d -> %d", rt_frame, sel, idx);
            title_set_cursor(idx, sub == 1u);
            guest_cdecl1(sub_0056CC40, 0x9C40u);
        } else if (act == 4) {
            guest_cdecl1(sub_0056CC40, 0x9C47u);
        } else if (act == 2 || act == 3) {
            s_title_pending = act;
            s_title_pending_frames = 90;
        }
        // The main list only reads input while its background scene is idle (0x00528A10);
        // keep a confirm/cancel pending until SH4 is ready to take it.
        int pend = s_title_pending;
        if (pend && sub == 1u && guest_call0(sub_00528A10) == 0u) pend = 0;
        if (pend) {
            act = pend;
            s_title_pending = 0;
        } else if (s_title_pending && --s_title_pending_frames <= 0) {
            s_title_pending = 0;
        }
        // The HD title owns the input: SH4's own list must not also move on the raw keys
        // (it would step twice). Blank SH4's key triggers for its tick, except our synthesized
        // confirm / cancel.
        memcpy(s_keys_saved, GPTR(kKeyTrigCur), sizeof(s_keys_saved));
        memset(GPTR(kKeyTrigCur), 0, sizeof(s_keys_saved));
        if (pend) {
            MEM32(kKeyConfirmT) = act == 2 ? 1u : 0u;
            MEM32(kKeyCancelT) = act == 3 ? 1u : 0u;
        }
        synth = true;
    }

    uint8_t confirm_before = MEM8(kTitleConfirmFlag);
    uint32_t cur_before = MEM32(kTitleCursor);
    sub_00528A50_gen();
    if (getenv("SH4_LOG_TITLE") && MEM32(kTitleCursor) != cur_before)
        rt_log("SH4TITLE f=%d native cursor %u -> %u (sub=%u synth=%d ret=%d)", rt_frame, cur_before, MEM32(kTitleCursor), sub,
               synth ? 1 : 0, static_cast<int32_t>(g_eax));
    if (synth) memcpy(GPTR(kKeyTrigCur), s_keys_saved, sizeof(s_keys_saved));
    int32_t sel = static_cast<int32_t>(g_eax);
    if (sel >= 0 && sel == title_options_index()) {
        MEM8(kTitleConfirmFlag) = confirm_before;
        g_eax = 0xFFFFFFFFu;   // title stays put; the HD menu takes over
        sh4_options_open_from_title();
    }
}

// ---- In-game pause: Escape / Start -> HD pause menu ----------------------------------
// SH4's in-game menu dispatcher 0x004F9110 runs screen 2 (pause) as tick 0x004F8E90 +
// draw 0x004F8A30. Pause cursor 0x0107BF68 (0 Resume, 1 Options, 2 Map, 3 Scrap Book,
// 4 Quit To Title); current screen 0x0107BF54. With the Definitive UI style the native
// text is not drawn and the HD pause (sh4_hd_options.cpp) takes the input; the chosen
// item is then executed by SH4's own tick with a synthesized "confirm" press.
extern "C" void sub_004F8A30(void) {
    if (sh4_hd_pause_enabled()) {   // HD pause draws instead
        g_esp += 4u;                // ret
        return;
    }
    sub_004F8A30_gen();
}

extern "C" void sub_004F8E90(void) {
    if (!sh4_hd_pause_enabled()) {
        sub_004F8E90_gen();
        return;
    }
    bool map_ok = guest_call0(sub_00521100) != 0u;
    int sfx = 0;
    int act = sh4_pause_tick(map_ok, &sfx);
    if (sfx) guest_cdecl1(sub_0056CC40, static_cast<uint32_t>(sfx));
    if (act == 100) {
        // Quit To Title, confirmed in the HD dialog: same result as answering "Yes" in SH4's own
        // dialog (screen 9 sees an answered dialog and starts the return to the title).
        MEM32(kMenuScreen) = 9u;
        MEM32(kDlgState) = 4u;
        MEM32(kDlgChoice) = 0u;
    } else if (act >= 0 && act <= 4) {
        uint32_t c = MEM32(kKeyConfirm), cp = MEM32(kKeyConfirmPrv), x = MEM32(kKeyCancel);
        MEM32(kPauseCursor) = static_cast<uint32_t>(act);
        MEM32(kKeyConfirm) = 1u;
        MEM32(kKeyConfirmPrv) = 0u;
        MEM32(kKeyCancel) = 0u;
        sub_004F8E90_gen();            // executes the item and returns to our caller
        MEM32(kKeyConfirm) = c;
        MEM32(kKeyConfirmPrv) = cp;
        MEM32(kKeyCancel) = x;
        return;
    }
    g_esp += 4u;   // ret
}


// SH4's internal render size: two constants in .data (1024x768 in the shipped exe), only ever
// read. The backbuffer, scene buffers, viewports and 2D scaling are all derived from them, so
// setting them before the game starts makes SH4 render natively at any resolution.
static constexpr uint32_t kSh4RenderW = 0x005D524Cu;
static constexpr uint32_t kSh4RenderH = 0x005D5250u;

// SH4 resolution presets: requested index 0x00610DD4, applied index 0x00610DD8.
// The per-frame loop (0x00414A50 -> 0x004148E0) resets the device when they differ.
static constexpr uint32_t kSh4ResReq = 0x00610DD4u;
static constexpr uint32_t kSh4ResCur = 0x00610DD8u;
static const uint32_t kSh4ResPresets[6][2] = {
    {640, 480}, {1024, 768}, {1366, 768}, {1920, 1080}, {2560, 1440}, {3840, 2160},
};
int sh4_res_preset_count(void) { return 6; }
int sh4_res_preset_requested(void) { return static_cast<int>(MEM32(kSh4ResReq) % 6u); }
int sh4_res_preset_applied(void) { return static_cast<int>(MEM32(kSh4ResCur)); }
static constexpr uint32_t kSh4OptResolution = 0x01091AF0u;   // SH4 option byte (applied via 0x005242A0)
void sh4_res_preset_request(int idx) {
    if (idx < 0 || idx > 5) return;
    MEM32(kSh4ResReq) = static_cast<uint32_t>(idx);
    MEM8(kSh4OptResolution) = static_cast<uint8_t>(idx);
    g_sh3_config.sh4_res_preset = idx;
    rt_log("SH4: resolution preset %d (%ux%u) requested", idx, kSh4ResPresets[idx][0], kSh4ResPresets[idx][1]);
}
void sh4_res_preset_size(int idx, uint32_t *w, uint32_t *h) {
    if (idx < 0 || idx > 5) idx = 1;
    *w = kSh4ResPresets[idx][0];
    *h = kSh4ResPresets[idx][1];
}

bool game_override_backbuffer_size(uint32_t *w, uint32_t *h) {
    uint32_t gw = MEM32(kSh4RenderW), gh = MEM32(kSh4RenderH);
    rt_log("SH4: device %ux%u requested, game render size %ux%u", *w, *h, gw, gh);
    if (gw < 320u || gh < 240u || (gw == *w && gh == *h)) return false;
    rt_log("SH4: backbuffer %ux%u -> game render size %ux%u", *w, *h, gw, gh);
    *w = gw;
    *h = gh;
    return true;
}

void game_init(void) {
    if (const char *e = getenv("SH4_MVEC_DEBUG")) {   // dev: motion-vector debug view (1 = colour wheel)
        g_sh3_config.dx12_mvec_debug = atoi(e);
        if (const char *s = getenv("SH4_MVEC_DEBUG_SCALE")) g_sh3_config.dx12_mvec_debug_scale = static_cast<float>(atof(s));
    }
    // Hardware check: this build skips CheckSpec, leaving CPU class 0x00ED4F40 and video memory
    // 0x00ED4F58 at 0 = the weakest PC (default Realtime Shadow off, reduced engine paths, short
    // resolution list). Report what the top class of 2004 hardware would (as SH4 FusionFix does).
    if (!getenv("SH4_NO_HWCLASS")) {   // dev: SH4_NO_HWCLASS=1 keeps the original (unset) hardware class
        MEM32(0x00ED4F40u) = 4u;
        MEM32(0x00ED4F58u) = 0x10000000u;
        MEM32(0x00ED4F5Cu) = 0u;
    }
    if (const char *r = getenv("SH4_RENDER_RES")) {   // dev: SH4_RENDER_RES=2048x1536
        unsigned w = 0, h = 0;
        if (sscanf(r, "%ux%u", &w, &h) == 2 && w >= 320 && h >= 240 && w <= 8192 && h <= 8192) {
            MEM32(kSh4RenderW) = w;
            MEM32(kSh4RenderH) = h;
        }
    }
    if (g_sh3_config.sh4_res_preset < 0) {
        // First run: the largest preset that fits the display (native up to 4K).
        int best = 1;
        DEVMODEW dm = {};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) {
            rt_log("SH4: desktop %lux%lu", dm.dmPelsWidth, dm.dmPelsHeight);
            for (int i = 0; i < 6; i++)
                if (kSh4ResPresets[i][0] <= dm.dmPelsWidth && kSh4ResPresets[i][1] <= dm.dmPelsHeight &&
                    kSh4ResPresets[i][1] >= kSh4ResPresets[best][1]) best = i;
        }
        g_sh3_config.sh4_res_preset = best;
    }
    if (!getenv("SH4_RENDER_RES")) MEM32(kSh4ResReq) = static_cast<uint32_t>(g_sh3_config.sh4_res_preset);   // applied by the frame loop
    rt_log("game_init (SH4): game render size %ux%u, resolution preset %d", MEM32(kSh4RenderW), MEM32(kSh4RenderH),
           g_sh3_config.sh4_res_preset);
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
    if (sh4_hd_pause_enabled() && MEM32(0x01236D4Cu) == 4u && MEM32(0x01236D50u) == 2u) {
        uint32_t ls = MEM32(0x01236D54u);   // title load: 1..7 list, 100..300 "Loading game data", 301..998 "Loading completed"
        if (ls >= 1u && ls < 100u) sh4_saveload_early(false);
        if (ls >= 100u && ls <= 300u) sh4_saveload_status_frame(1);
        else if (ls > 300u && ls <= 998u) sh4_saveload_status_frame(2);
        else if (ls >= 999u) sh4_saveload_hold_frame(true);   // closing (back to the title)
    } else if (sh4_hd_pause_enabled() && MEM32(0x01236D4Cu) == 4u && MEM32(0x01236D50u) >= 3u) {
        sh4_saveload_hold_frame(true);                          // title load state leaving
    }
    // Dev aid: SH4_LOG_STATE=1 logs every change of SH4's state stack
    // (depth 0x01236D48, states 0x01236D4C[15]).
    static const bool log_state = getenv("SH4_LOG_STATE") != nullptr;
    if (log_state) {
        static uint32_t prev[16] = {0xFFFFFFFFu};
        uint32_t cur[16];
        cur[0] = MEM32(0x01236D48u) | (MEM32(kSh4RenderW) << 16);
        for (int i = 0; i < 15; i++) cur[i + 1] = MEM32(0x01236D4Cu + 4u * i);
        if (memcmp(cur, prev, sizeof(cur)) != 0) {
            memcpy(prev, cur, sizeof(cur));
            rt_log("SH4STATE f=%d depth=%u [%u %u %u %u %u %u]", rt_frame, cur[0], cur[1], cur[2], cur[3],
                   cur[4], cur[5], cur[6]);
        }
    }
    // Dev aid: SH4_LOG_STATS=N logs 3D-scene / upscaler / motion-vector stats every N frames.
    static const int stats_every = getenv("SH4_LOG_STATS") ? atoi(getenv("SH4_LOG_STATS")) : 0;
    if (stats_every > 0 && (rt_frame % stats_every) == 0) {
        const auto &st = g_sh3_config.stats;
        rt_log("SH4STATS f=%d state=%u 3d=%d up=%d(%s) in=%ux%u out=%ux%u bb=%ux%u mv=%d draws=%u matched=%u "
               "fallback=%u cut=%d jit=%d aa=%s fg=%d(%s) fps=%.1f msg=%s",
               rt_frame, MEM32(0x01236D4Cu), dx_is_scene_3d_eligible() ? 1 : 0, st.upscaler_active ? 1 : 0,
               st.active_upscaler_name, st.upscale_in_w, st.upscale_in_h, st.upscale_out_w, st.upscale_out_h,
               st.backbuffer_w, st.backbuffer_h, st.mvec_active ? 1 : 0, st.mvec_draws_total,
               st.mvec_draws_matched, st.mvec_draws_fallback, st.camera_cut ? 1 : 0, st.jitter_active ? 1 : 0,
               st.active_aa_name, st.fg_active ? 1 : 0, st.active_fg_name, st.fps, st.upscaler_status_msg);
    }
    // Dev/reverse-engineering aid: SH4_DUMP_FRAMES="600,900" dumps guest .data/.bss
    // (0x005D5000-0x00FDE000) to SH4_DUMP_DIR\dump_<frame>.bin at those frames.
    static const char *dump_frames = getenv("SH4_DUMP_FRAMES");
    static int dump_next_idx = 0;
    if (dump_frames) {
        // Dump once at the first frame >= each listed frame (the HUD hook does not run every frame).
        int want = -1, k = 0;
        for (const char *p = dump_frames; *p; k++) {
            int v = atoi(p);
            if (k == dump_next_idx) { want = v; break; }
            const char *c = strchr(p, ',');
            if (!c) break;
            p = c + 1;
        }
        if (want >= 0 && rt_frame >= want) {
            dump_next_idx++;
            const char *dir = getenv("SH4_DUMP_DIR");
            char path[512];
            snprintf(path, sizeof(path), "%s\\dump_%05d.bin", dir ? dir : ".", want);
            if (FILE *f = fopen(path, "wb")) {
                fwrite(GPTR(0x005D5000u), 1, 0x01300000u - 0x005D5000u, f);
                fclose(f);
                rt_log("dumped guest data to %s (frame %d)", path, rt_frame);
            }
            uint32_t slots = MEM32(0x0107CD68u);   // save-slot list buffer (0x5A30 bytes, heap)
            if (slots) {
                snprintf(path, sizeof(path), "%s\\slots_%05d.bin", dir ? dir : ".", want);
                if (FILE *fs = fopen(path, "wb")) { fwrite(GPTR(slots), 1, 0x5A30u, fs); fclose(fs); }
            }
        }
    }
    return sh4_hud_wants_frame();   // options menu, toasts, hint
}
void modern_render_hud(float x, float y, float w, float h) { sh4_hud_render(x, y, w, h); }

// Menus / overlays (definitive_ui.h)
// modern_options_active(): sh4_hd_options.cpp (HD options menu)
bool classic_options_overlay_active(void) { return false; }
bool classic_definitive_options_active(void) { return false; }
bool modern_inventory_active(void) { return sh4_inventory_ui_active(); }
float modern_inventory_blur_strength(void) { return 0.0f; }
bool modern_can_snapshot_world_bg(void) { return false; }
bool modern_saveload_active(void) { return sh4_hd_pause_enabled() && sh4_saveload_active(); }
bool modern_subtitle_active(void) { return false; }
bool modern_choice_prompt_active(void) { return false; }
