// Arabic item text for the HD inventory - see sh4_artext.h.
//
// Text format (message_item_msg_b.bin of the translation, same container as the game's): per message a 2-byte
// header, then bytes: 0xE0 + u16 = wide glyph code, 0xE1..0xFF + byte = control (0xFFFF end, 0xFFFD new line,
// others colour / layout), 0x00 = space, anything else = glyph (0xE0 - byte) of the font page (the game's draw
// routine 0x00557660). Glyph width: font table +0x10; kerning byte +0xF0 (low nibble = offset before, high
// nibble = added after, both signed). Letter spacing 0. Glyph bitmaps: port of the game's decoder 0x00556BC0
// (scripts/font/fontdec.py).
#include "sh4_artext.h"
#include "../runtime/rt.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

uint64_t d3d12_upload_ui_rgba(const uint8_t *rgba, unsigned w, unsigned h);   // d3d12_device.cpp
int sh4_current_language(void);                                                 // 9 = Arabic

namespace {

constexpr uint32_t kItemTable = 0x005BFA80u;   // {u32 id, u16 name msg, u16 desc msg} x 0x79
constexpr int kItemTableN = 0x79;
constexpr int kFontH = 32, kWideW = 25, kCellW = 26, kCellH = 34, kHdScale = 4;
constexpr int kNScales = 4;
constexpr float kScales[kNScales] = {0.75f, 1.0f, 1.5f, 2.0f};

enum : uint32_t { TK_GLYPH = 1u << 16, TK_WIDE = 2u << 16, TK_SPACE = 3u << 16 };
using Line = std::vector<uint32_t>;
using Lines = std::vector<Line>;

std::vector<uint8_t> s_font, s_msg;
uint32_t s_base = 0;
int s_limit = 0;
bool s_ok = false;

struct AtlasGlyph { float u0, v0, u1, v1, w, h; };   // w, h in atlas pixels
std::unordered_map<uint32_t, int> s_gidx;           // glyph code -> index
std::vector<AtlasGlyph> s_ag[kNScales];
uint64_t s_tex = 0;

struct ItemLines { Lines name, desc; };
std::unordered_map<int, ItemLines> s_items;
bool s_items_built = false;

bool read_file(const char *path, std::vector<uint8_t> &out) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t buf[65536];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return !out.empty();
}
inline uint16_t rd16(const std::vector<uint8_t> &b, size_t p) { return p + 2 <= b.size() ? static_cast<uint16_t>(b[p] | (b[p + 1] << 8)) : 0; }
inline uint32_t rd32(const std::vector<uint8_t> &b, size_t p) {
    return p + 4 <= b.size() ? (static_cast<uint32_t>(b[p]) | (b[p + 1] << 8) | (b[p + 2] << 16) | (static_cast<uint32_t>(b[p + 3]) << 24)) : 0u;
}

// ---- glyph decoder (0x00556BC0) -------------------------------------------------------------------------
struct Bits {
    const std::vector<uint8_t> &b; size_t p; uint32_t cnt = 0x20, acc = 0;
    Bits(const std::vector<uint8_t> &bb, size_t pos) : b(bb), p(pos) {}
    uint32_t get3() {
        uint32_t hi = 0;
        if (cnt > 0x1D) {
            uint32_t w = rd32(b, p);
            p += 4;
            hi = (w >> ((cnt - 0x1D) & 31)) & 0xE0000000u;
            acc = (w << ((0x20 - cnt) & 31)) | acc;
            cnt -= 0x20;
        }
        uint32_t v = acc & 7u;
        cnt += 3;
        acc = (acc >> 3) | hi;
        return v;
    }
};

int glyph_width(uint32_t code) { return code < 0xE0u ? s_font[s_base + 0x10u + code] : kWideW; }

bool decode_glyph(uint32_t code, int &w, std::vector<uint8_t> &px) {   // px: w x kFontH levels 0..6
    if (static_cast<int>(code) >= s_limit) return false;
    int hi = 0;
    for (size_t i = s_base;; i += 2) {
        uint16_t v = rd16(s_font, i);
        if (v == 0) break;
        if (v <= code) hi++;
    }
    uint16_t off = rd16(s_font, s_base + (code + 0xE8u) * 2u);
    if (!off) return false;
    w = glyph_width(code);
    if (w <= 0 || w > kCellW) return false;
    Bits bits(s_font, s_base + (static_cast<size_t>(hi) * 0x10000u + off) * 4u);
    px.assign(static_cast<size_t>(w) * kFontH, 0);
    uint32_t run = 0;
    for (int y = 0; y < kFontH; y++)
        for (int x = 0; x < w; x++) {
            uint32_t v = 0;
            if (run == 0) {
                v = bits.get3();
                if (v == 7) {
                    v = 0;
                    uint32_t n = bits.get3();
                    if (n == 0) {
                        n = bits.get3() + 7;
                        if (n == 7) {
                            n = bits.get3() + 14;
                            if (n == 14) {
                                uint32_t a = bits.get3(), c = bits.get3();
                                n = a + 0x15 + c * 8;
                                if (n == 0x15) { a = bits.get3(); c = bits.get3(); uint32_t e = bits.get3(); n = a + 0x54 + c * 8 + e * 0x40; }
                            }
                        }
                    }
                    run = n;
                }
            } else {
                run--;
            }
            px[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(v);
        }
    return true;
}

uint64_t cell_hash(int w, const std::vector<uint8_t> &px) {   // as d3d12_hdfont.cpp / font_sheets.py
    uint64_t h = 0xCBF29CE484222325ull;
    for (int y = 0; y < kCellH; y++)
        for (int x = 0; x < kCellW; x++) {
            uint8_t v = (y < kFontH && x < w) ? px[static_cast<size_t>(y) * w + x] : 0;
            h = (h ^ v) * 0x100000001B3ull;
        }
    return h;
}

// ---- messages ------------------------------------------------------------------------------------------
Lines parse_msg(int k) {
    Lines out(1);
    size_t tab = 2u * static_cast<size_t>(9 + k);
    if (k < 0 || tab + 2u > s_msg.size()) return {};
    size_t i = 16u + 2u * rd16(s_msg, tab) + 2u;
    while (i < s_msg.size() && out.size() < 16) {
        uint8_t b = s_msg[i];
        if (b == 0xE0u) { out.back().push_back(TK_WIDE | rd16(s_msg, i + 1)); i += 3; continue; }
        if (b > 0xE0u) {
            if (i + 1 >= s_msg.size()) break;
            uint32_t c = (static_cast<uint32_t>(b) << 8) | s_msg[i + 1];
            i += 2;
            if (c == 0xFFFFu) break;
            if (c == 0xFFFDu) out.emplace_back();
            continue;
        }
        i++;
        out.back().push_back(b == 0 ? TK_SPACE : (TK_GLYPH | (0xE0u - b)));
    }
    auto blank = [](const Line &l) { for (uint32_t t : l) if ((t & 0xFFFF0000u) != TK_SPACE) return false; return true; };
    while (!out.empty() && blank(out.back())) out.pop_back();
    while (!out.empty() && blank(out.front())) out.erase(out.begin());
    return out;
}

void build_items(void) {
    if (s_items_built) return;
    s_items_built = true;
    for (int i = 0; i < kItemTableN; i++) {
        uint32_t e = kItemTable + static_cast<uint32_t>(i) * 8u;
        int id = static_cast<int>(MEM32(e));
        if (id <= 0 || id > 0xFF) continue;
        ItemLines it;
        it.name = parse_msg(MEM16(e + 4u));
        Lines d = parse_msg(MEM16(e + 6u));
        if (d.size() > 1) it.desc.assign(d.begin() + 1, d.end());   // first line = "name [type]"
        s_items[id] = std::move(it);
    }
}

// ---- atlas ---------------------------------------------------------------------------------------------
void resample_area(const std::vector<float> &src, int sw, int sh, std::vector<float> &dst, int dw, int dh) {
    // separable box filter (exact area coverage)
    std::vector<float> tmp(static_cast<size_t>(dw) * sh, 0.0f);
    const float fx = static_cast<float>(sw) / dw, fy = static_cast<float>(sh) / dh;
    for (int x = 0; x < dw; x++) {
        float a = x * fx, b = a + fx;
        for (int sx = static_cast<int>(a); sx < sw && sx < b; sx++) {
            float cov = std::min(b, sx + 1.0f) - std::max(a, static_cast<float>(sx));
            if (cov <= 0) continue;
            for (int y = 0; y < sh; y++) tmp[static_cast<size_t>(y) * dw + x] += src[static_cast<size_t>(y) * sw + sx] * cov;
        }
        for (int y = 0; y < sh; y++) tmp[static_cast<size_t>(y) * dw + x] /= fx;
    }
    dst.assign(static_cast<size_t>(dw) * dh, 0.0f);
    for (int y = 0; y < dh; y++) {
        float a = y * fy, b = a + fy;
        for (int sy = static_cast<int>(a); sy < sh && sy < b; sy++) {
            float cov = std::min(b, sy + 1.0f) - std::max(a, static_cast<float>(sy));
            if (cov <= 0) continue;
            for (int x = 0; x < dw; x++) dst[static_cast<size_t>(y) * dw + x] += tmp[static_cast<size_t>(sy) * dw + x] * cov;
        }
        for (int x = 0; x < dw; x++) dst[static_cast<size_t>(y) * dw + x] /= fy;
    }
}

bool build_atlas(void) {
    // every glyph the item text uses
    std::vector<uint32_t> codes;
    {
        std::vector<bool> seen(0x3000, false);
        // scan the whole message area token by token
        uint16_t first = rd16(s_msg, 18);
        size_t i = 16u + 2u * first;
        while (i < s_msg.size()) {
            uint8_t b = s_msg[i];
            uint32_t code = 0xFFFFFFFFu;
            if (b == 0xE0u) { code = rd16(s_msg, i + 1); i += 3; }
            else if (b > 0xE0u) { i += 2; }
            else { i++; if (b) code = 0xE0u - b; }
            if (code < 0x3000u && !seen[code]) { seen[code] = true; codes.push_back(code); }
        }
    }
    // HD glyphs
    std::vector<uint8_t> hd;
    std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> hidx;   // hash -> (w | h << 16, data offset)
    size_t hd_data = 0;
    char p[700];
    rt_path("remaster\\font\\hd_font.bin", p, sizeof(p));
    if (read_file(p, hd) && hd.size() > 16 && memcmp(hd.data(), "SH4F", 4) == 0 && rd32(hd, 8) == kHdScale) {
        uint32_t n = rd32(hd, 12);
        hd_data = 16u + static_cast<size_t>(n) * 16u;
        for (uint32_t k = 0; k < n && hd_data <= hd.size(); k++) {
            size_t e = 16u + static_cast<size_t>(k) * 16u;
            uint64_t h = static_cast<uint64_t>(rd32(hd, e)) | (static_cast<uint64_t>(rd32(hd, e + 4)) << 32);
            hidx[h] = {rd16(hd, e + 8) | (static_cast<uint32_t>(rd16(hd, e + 10)) << 16), rd32(hd, e + 12)};
        }
    }
    // 4x source per glyph
    struct Src { uint32_t code; int w; std::vector<float> px; };
    std::vector<Src> srcs;
    int hd_hits = 0;
    for (uint32_t c : codes) {
        int w = 0;
        std::vector<uint8_t> lv;
        if (!decode_glyph(c, w, lv)) continue;
        Src s{c, w, std::vector<float>(static_cast<size_t>(w) * kHdScale * kFontH * kHdScale, 0.0f)};
        auto it = hidx.find(cell_hash(w, lv));
        const int W4 = w * kHdScale;
        if (it != hidx.end() && static_cast<int>(it->second.first & 0xFFFF) == w) {
            const int gh = static_cast<int>(it->second.first >> 16) * kHdScale;
            const size_t off = hd_data + it->second.second;
            if (off + static_cast<size_t>(W4) * gh <= hd.size()) {
                for (int y = 0; y < std::min(gh, kFontH * kHdScale); y++)
                    for (int x = 0; x < W4; x++) s.px[static_cast<size_t>(y) * W4 + x] = hd[off + static_cast<size_t>(y) * W4 + x] / 255.0f;
                hd_hits++;
            }
        } else {
            for (int y = 0; y < kFontH * kHdScale; y++)
                for (int x = 0; x < W4; x++) s.px[static_cast<size_t>(y) * W4 + x] = lv[static_cast<size_t>(y / kHdScale) * w + x / kHdScale] / 6.0f;
        }
        s_gidx[c] = static_cast<int>(srcs.size());
        srcs.push_back(std::move(s));
    }
    if (srcs.empty()) return false;
    // pack all scales into one atlas
    const int AW = 2048, pad = 2;
    struct Place { int x, y, w, h; };
    std::vector<Place> place[kNScales];
    int cx = pad, cy = pad, rowh = 0;
    for (int si = 0; si < kNScales; si++)
        for (const Src &s : srcs) {
            int w = static_cast<int>(std::ceil(s.w * kScales[si])), h = static_cast<int>(std::ceil(kFontH * kScales[si]));
            if (cx + w + pad > AW) { cx = pad; cy += rowh + pad; rowh = 0; }
            place[si].push_back({cx, cy, w, h});
            cx += w + pad;
            rowh = std::max(rowh, h);
        }
    const int AH = ((cy + rowh + pad + 3) / 4) * 4;
    std::vector<uint8_t> rgba(static_cast<size_t>(AW) * AH * 4u, 0);
    for (size_t k = 0; k < rgba.size(); k += 4) rgba[k] = rgba[k + 1] = rgba[k + 2] = 255;
    std::vector<float> dst;
    for (int si = 0; si < kNScales; si++) {
        s_ag[si].clear();
        for (size_t gi = 0; gi < srcs.size(); gi++) {
            const Src &s = srcs[gi];
            const Place &pl = place[si][gi];
            resample_area(s.px, s.w * kHdScale, kFontH * kHdScale, dst, pl.w, pl.h);
            for (int y = 0; y < pl.h; y++)
                for (int x = 0; x < pl.w; x++)
                    rgba[(static_cast<size_t>(pl.y + y) * AW + pl.x + x) * 4u + 3u] =
                        static_cast<uint8_t>(std::clamp(dst[static_cast<size_t>(y) * pl.w + x] * 255.0f + 0.5f, 0.0f, 255.0f));
            s_ag[si].push_back({static_cast<float>(pl.x) / AW, static_cast<float>(pl.y) / AH, static_cast<float>(pl.x + pl.w) / AW,
                                static_cast<float>(pl.y + pl.h) / AH, static_cast<float>(pl.w), static_cast<float>(pl.h)});
        }
    }
    s_tex = d3d12_upload_ui_rgba(rgba.data(), AW, static_cast<unsigned>(AH));
    rt_log("SH4 Arabic item text: %zu glyphs (%d HD), atlas %dx%d %s", srcs.size(), hd_hits, AW, AH, s_tex ? "ok" : "UPLOAD FAILED");
    return s_tex != 0;
}

// ---- layout --------------------------------------------------------------------------------------------
// advance of a token in font pixels; pre = offset before drawing it
float tok_adv(uint32_t t, float &pre) {
    pre = 0.0f;
    const uint32_t kind = t & 0xFFFF0000u, c = t & 0xFFFFu;
    if (kind == TK_SPACE) return static_cast<float>(s_font[s_base + 0x10u]);
    if (kind == TK_WIDE) return static_cast<float>(kWideW);
    if (c >= 0xE0u) return 0.0f;
    const uint8_t k = s_font[s_base + 0xF0u + c];
    int lo = k & 15, hi = k >> 4;
    if (lo > 7) lo -= 16;
    if (hi > 7) hi -= 16;
    pre = static_cast<float>(lo);
    return static_cast<float>(glyph_width(c) + hi);
}
float line_width(const Line &l) {
    float w = 0.0f, pre;
    for (uint32_t t : l) { float a = tok_adv(t, pre); w += pre + a; }
    return w;
}

const Lines *lines_of(int id, int kind) {
    if (!sh4_artext_ready()) return nullptr;
    build_items();
    auto it = s_items.find(id);
    if (it == s_items.end()) return nullptr;
    const Lines &l = kind == 0 ? it->second.name : it->second.desc;
    return l.empty() ? nullptr : &l;
}

}  // namespace

void sh4_artext_init(void) {
    if (s_ok || s_tex) return;
    char p[700];
    snprintf(p, sizeof(p), "%s\\languages\\arabic\\data\\fontdata_kr.bin", rt_game_dir);
    if (!read_file(p, s_font)) return;   // translation not installed
    snprintf(p, sizeof(p), "%s\\languages\\arabic\\data\\message_item_msg_b.bin", rt_game_dir);
    if (!read_file(p, s_msg)) return;
    s_base = rd32(s_font, 4);   // font 0 (32 px)
    if (rd32(s_font, 0) < 1 || s_base + 0x200u > s_font.size()) return;
    // the code -> offset table ends where the first glyph's data starts
    size_t mn = s_font.size();
    s_limit = 0;
    for (int c = 0; c < 0x2C80 - 0xE8; c++) {
        size_t pos = s_base + (static_cast<size_t>(c) + 0xE8u) * 2u;
        if (pos + 2 > mn) break;
        uint16_t o = rd16(s_font, pos);
        if (o) mn = std::min(mn, s_base + static_cast<size_t>(o) * 4u);
        s_limit = c + 1;
    }
    s_ok = build_atlas();
}

bool sh4_artext_ready(void) { return s_ok && sh4_current_language() == 9; }

int sh4_artext_item_lines(int item_id, int kind) {
    const Lines *l = lines_of(item_id, kind);
    return l ? static_cast<int>(l->size()) : 0;
}

float sh4_artext_draw_item(ImDrawList *dl, int item_id, int kind, float x, float y, float size, float max_w, int align,
                           uint32_t col, uint32_t shadow, float shadow_off, int max_lines) {
    const Lines *ls = lines_of(item_id, kind);
    if (!ls || !dl) return 0.0f;
    const float k0 = size / 30.0f;   // font pixels -> screen pixels
    const float lh = size * 1.32f;
    float yy = y;
    int n = 0;
    for (const Line &l : *ls) {
        if (n++ >= max_lines) break;
        const float lw = line_width(l);
        const float k = (max_w > 0.0f && lw * k0 > max_w) ? max_w / lw : k0;
        int si = kNScales - 1;
        for (int s = 0; s < kNScales; s++) if (kScales[s] >= k * 0.95f) { si = s; break; }
        float px = align == 0 ? x : (align == 1 ? x - lw * k * 0.5f : x - lw * k);
        const float top = yy + (lh - kFontH * k) * 0.5f;
        for (uint32_t t : l) {
            float pre;
            const float adv = tok_adv(t, pre);
            const uint32_t kind_t = t & 0xFFFF0000u;
            if (kind_t == TK_GLYPH || kind_t == TK_WIDE) {
                auto it = s_gidx.find(t & 0xFFFFu);
                if (it != s_gidx.end()) {
                    const AtlasGlyph &g = s_ag[si][it->second];
                    const float gx = px + pre * k, gw = g.w * k / kScales[si], gh = g.h * k / kScales[si];
                    const ImTextureID tex = static_cast<ImTextureID>(s_tex);
                    if (shadow >> 24)
                        dl->AddImage(tex, ImVec2(gx + shadow_off, top + shadow_off), ImVec2(gx + gw + shadow_off, top + gh + shadow_off),
                                     ImVec2(g.u0, g.v0), ImVec2(g.u1, g.v1), shadow);
                    dl->AddImage(tex, ImVec2(gx, top), ImVec2(gx + gw, top + gh), ImVec2(g.u0, g.v0), ImVec2(g.u1, g.v1), col);
                }
            }
            px += (pre + adv) * k;
        }
        yy += lh;
    }
    return yy - y;
}
