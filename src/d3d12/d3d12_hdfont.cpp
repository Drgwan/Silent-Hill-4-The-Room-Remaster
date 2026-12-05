// HD font: SH4 draws all of its own text (subtitles, intro text, messages, memos, item names) from one 512x512
// glyph sheet that it fills at run time. Each letter is decoded from data\fontdata_kr.bin into a 26x34 slot of a
// 4-bit image in game memory (0x01237208, 19 x 15 slots, written by 0x00556BC0), which the game then converts
// through its font palette and uploads as an A8R8G8B8 texture whenever a new letter is added. Because the sheet
// changes with every new letter it can never match a fixed replacement id, so it gets its own path:
//
// remaster\font\hd_font.bin holds every glyph of the European font and of the Arabic translation's font,
// upscaled 4x offline (scripts/font, Real-ESRGAN) and keyed by the hash of the 26x34 slot the game writes for
// it. When the sheet is uploaded, each slot of the game's 4-bit image is hashed; changed slots are redrawn from
// their 4x glyph into a 2048x2048 sheet (bilinear fallback for anything unknown), and that sheet is drawn instead
// of the game's. Letters therefore stay exactly where the game put them; only their resolution changes.
// Without the file (or with SH4_HD_FONT_OFF=1) the game's own sheet is used.
#include "d3d12_backend.h"
#include "../runtime/rt.h"

#include <D3D12MemAlloc.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace {

constexpr uint32_t kSheetVa = 0x01237208u;     // 4-bit glyph image, 512 px wide (256 bytes per row)
constexpr int kSheet = 512, kCellW = 26, kCellH = 34, kCols = 19, kRows = 15, kSlots = kCols * kRows;
constexpr int kScale = 4, kHd = kSheet * kScale, kHdMips = 2;

struct Glyph { uint16_t w, h; uint32_t off; };
std::unordered_map<uint64_t, Glyph> g_glyphs;
std::vector<uint8_t> g_data;
int g_state = -1;   // -1 not loaded, 0 off, 1 on

struct FontTex {
    DxRes *t = nullptr;
    ID3D12Resource *res = nullptr;
    D3D12MA::Allocation *alloc = nullptr;
    D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_COPY_DEST;
    DXGI_FORMAT fmt = DXGI_FORMAT_B8G8R8A8_UNORM;
    int srv = -1;
    bool fresh = true;
    uint8_t col[3] = {255, 255, 255};
    uint8_t lv_alpha[16] = {};
    uint64_t cell[kSlots] = {};
    std::vector<uint8_t> px;   // kHd x kHd x 4, then the 1024x1024 mip
};
std::vector<FontTex> g_tex;
uint32_t g_unknown_logged = 0;

bool load(void) {
    if (g_state >= 0) return g_state == 1;
    g_state = 0;
    if (getenv("SH4_HD_FONT_OFF")) { rt_log("HD font: off (SH4_HD_FONT_OFF)"); return false; }
    if (!g_sh3_config.hd_font) { rt_log("HD font: off (setting)"); return false; }
    char p[512];
    rt_path("remaster\\font\\hd_font.bin", p, sizeof(p));
    FILE *f = fopen(p, "rb");
    if (!f) { rt_log("HD font: %s not found, using the game's font", p); return false; }
    uint8_t hdr[16];
    uint32_t ver = 0, scale = 0, count = 0;
    if (fread(hdr, 1, 16, f) == 16 && memcmp(hdr, "SH4F", 4) == 0) {
        memcpy(&ver, hdr + 4, 4); memcpy(&scale, hdr + 8, 4); memcpy(&count, hdr + 12, 4);
    }
    if (ver != 1 || scale != static_cast<uint32_t>(kScale) || count == 0 || count > 200000) {
        fclose(f);
        rt_log("HD font: %s has an unknown format", p);
        return false;
    }
    std::vector<uint8_t> idx(static_cast<size_t>(count) * 16);
    bool ok = fread(idx.data(), 1, idx.size(), f) == idx.size();
    long pos = ftell(f);
    fseek(f, 0, SEEK_END);
    long end = ftell(f);
    fseek(f, pos, SEEK_SET);
    if (ok && end > pos) {
        g_data.resize(static_cast<size_t>(end - pos));
        ok = fread(g_data.data(), 1, g_data.size(), f) == g_data.size();
    }
    fclose(f);
    if (!ok) { g_data.clear(); rt_log("HD font: cannot read %s", p); return false; }
    for (uint32_t i = 0; i < count; i++) {
        uint64_t h; Glyph g;
        memcpy(&h, &idx[i * 16], 8); memcpy(&g.w, &idx[i * 16 + 8], 2); memcpy(&g.h, &idx[i * 16 + 10], 2); memcpy(&g.off, &idx[i * 16 + 12], 4);
        if (g.w == 0 || g.h == 0 || g.w > kCellW || g.h > kCellH) continue;
        if (static_cast<size_t>(g.off) + static_cast<size_t>(g.w) * g.h * kScale * kScale > g_data.size()) continue;
        g_glyphs[h] = g;
    }
    g_state = g_glyphs.empty() ? 0 : 1;
    rt_log("HD font: %u glyph(s) at %dx from %s", static_cast<unsigned>(g_glyphs.size()), kScale, p);
    return g_state == 1;
}

inline int nib(const uint8_t *sheet, int x, int y) {
    const uint8_t b = sheet[y * (kSheet / 2) + (x >> 1)];
    return (x & 1) ? (b >> 4) : (b & 15);
}

// Is this upload the glyph sheet? Every pixel's alpha must be the palette alpha of its 4-bit value in the game's
// image (one alpha per value), and at least one letter pixel must be present. Fills the value -> alpha table.
bool matches(const uint8_t *rows, uint32_t pitch, const uint8_t *sheet, uint8_t *lv_alpha, uint8_t *col) {
    int seen[16];
    for (int i = 0; i < 16; i++) seen[i] = -1;
    bool letter = false;
    int best_a = -1;
    for (int y = 0; y < kSheet; y++) {
        const uint8_t *r = rows + static_cast<size_t>(y) * pitch;
        for (int x = 0; x < kSheet; x++) {
            const int n = nib(sheet, x, y);
            const int a = r[x * 4 + 3];
            if (seen[n] < 0) seen[n] = a;
            else if (seen[n] != a) return false;
            if (n >= 1 && n <= 6 && a > 0) {
                letter = true;
                if (a > best_a) { best_a = a; col[0] = r[x * 4]; col[1] = r[x * 4 + 1]; col[2] = r[x * 4 + 2]; }
            }
        }
    }
    if (!letter || seen[0] > 0) return false;
    static const uint8_t kDef[7] = {0, 95, 127, 159, 191, 223, 255};
    for (int i = 0; i < 16; i++) lv_alpha[i] = static_cast<uint8_t>(seen[i] >= 0 ? seen[i] : (i < 7 ? kDef[i] : 0));
    return true;
}

uint64_t cell_hash(const uint8_t *sheet, int slot) {
    const int x0 = (slot % kCols) * kCellW, y0 = (slot / kCols) * kCellH;
    uint64_t h = 0xCBF29CE484222325ull;
    for (int y = 0; y < kCellH; y++)
        for (int x = 0; x < kCellW; x++) { h ^= static_cast<uint64_t>(nib(sheet, x0 + x, y0 + y)); h *= 0x100000001B3ull; }
    return h;
}

inline void put(FontTex &ft, int x, int y, uint8_t a) {
    uint8_t *p = &ft.px[(static_cast<size_t>(y) * kHd + x) * 4];
    p[0] = ft.col[0]; p[1] = ft.col[1]; p[2] = ft.col[2]; p[3] = a;
}

// level 0..255 (= glyph level 0..6) -> the game's alpha for it, interpolated between the palette steps
inline uint8_t level_alpha(const FontTex &ft, int L) {
    const float lv = static_cast<float>(L) * 6.0f / 255.0f;
    const int i = std::min(5, static_cast<int>(lv));
    const float f = lv - static_cast<float>(i);
    const float a = static_cast<float>(ft.lv_alpha[i]) * (1.0f - f) + static_cast<float>(ft.lv_alpha[i + 1]) * f;
    return static_cast<uint8_t>(std::clamp(a + 0.5f, 0.0f, 255.0f));
}

void draw_cell(FontTex &ft, const uint8_t *sheet, int slot, uint64_t hash) {
    const int x0 = (slot % kCols) * kCellW, y0 = (slot / kCols) * kCellH;
    const int hx = x0 * kScale, hy = y0 * kScale;
    auto it = g_glyphs.find(hash);
    if (it != g_glyphs.end()) {
        const Glyph &g = it->second;
        const uint8_t *src = g_data.data() + g.off;
        const int gw = g.w * kScale, gh = g.h * kScale;
        for (int y = 0; y < kCellH * kScale; y++)
            for (int x = 0; x < kCellW * kScale; x++)
                put(ft, hx + x, hy + y, (x < gw && y < gh) ? level_alpha(ft, src[y * gw + x]) : ft.lv_alpha[0]);
        return;
    }
    // unknown slot content (a letter not in the file): bilinear upscale of the game's own pixels
    bool empty = true;   // empty, or never written (the font init fills the sheet with value 15)
    for (int y = 0; y < kCellH && empty; y++) for (int x = 0; x < kCellW; x++) { const int n = nib(sheet, x0 + x, y0 + y); if (n && n != 15) { empty = false; break; } }
    if (!empty && g_unknown_logged < 30) { g_unknown_logged++; rt_log("HD font: no HD glyph for slot %d (cell %016llx)", slot, static_cast<unsigned long long>(hash)); }
    for (int y = 0; y < kCellH * kScale; y++) {
        const float sy = std::clamp((static_cast<float>(y) + 0.5f) / kScale - 0.5f, 0.0f, static_cast<float>(kCellH - 1));
        const int iy = std::min(static_cast<int>(sy), kCellH - 2); const float fy = sy - static_cast<float>(iy);
        for (int x = 0; x < kCellW * kScale; x++) {
            const float sx = std::clamp((static_cast<float>(x) + 0.5f) / kScale - 0.5f, 0.0f, static_cast<float>(kCellW - 1));
            const int ix = std::min(static_cast<int>(sx), kCellW - 2); const float fx = sx - static_cast<float>(ix);
            auto A = [&](int xx, int yy) { return static_cast<float>(ft.lv_alpha[nib(sheet, x0 + xx, y0 + yy)]); };
            const float a = (A(ix, iy) * (1 - fx) + A(ix + 1, iy) * fx) * (1 - fy) + (A(ix, iy + 1) * (1 - fx) + A(ix + 1, iy + 1) * fx) * fy;
            put(ft, hx + x, hy + y, static_cast<uint8_t>(a + 0.5f));
        }
    }
}

void build_mip(FontTex &ft, int y0, int y1) {   // 2x2 box filter of rows [y0, y1) into the half-size level
    uint8_t *m = ft.px.data() + static_cast<size_t>(kHd) * kHd * 4;
    const int h = kHd / 2;
    for (int y = y0 / 2; y < (y1 + 1) / 2 && y < h; y++)
        for (int x = 0; x < h; x++) {
            int a = 0;
            for (int k = 0; k < 4; k++) a += ft.px[((static_cast<size_t>(y) * 2 + (k >> 1)) * kHd + x * 2 + (k & 1)) * 4 + 3];
            uint8_t *p = m + (static_cast<size_t>(y) * h + x) * 4;
            p[0] = ft.col[0]; p[1] = ft.col[1]; p[2] = ft.col[2]; p[3] = static_cast<uint8_t>((a + 2) / 4);
        }
}

bool create(FontTex &ft) {
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = kHd; rd.Height = kHd; rd.DepthOrArraySize = 1; rd.MipLevels = kHdMips;
    rd.Format = ft.fmt;
    rd.SampleDesc.Count = 1;
    D3D12MA::ALLOCATION_DESC ad{};
    ad.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    if (FAILED(g_dx.allocator->CreateResource(&ad, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, &ft.alloc, IID_PPV_ARGS(&ft.res)))) return false;
    ft.st = D3D12_RESOURCE_STATE_COPY_DEST;
    ft.srv = dx_alloc_srv_cpu_slot();
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = ft.fmt;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = kHdMips;
    g_dx.device->CreateShaderResourceView(ft.res, &sd, dx_srv_cpu(ft.srv));
    ft.px.assign(static_cast<size_t>(kHd) * kHd * 4 + static_cast<size_t>(kHd / 2) * (kHd / 2) * 4, 0);
    return true;
}

// Copy rows [y0, y1) of level 0 (and the matching rows of level 1) to the GPU sheet.
void upload_rows(FontTex &ft, int y0, int y1) {
    if (y1 <= y0) return;
    y0 &= ~1; y1 = std::min(kHd, (y1 + 1) & ~1);
    const int h0 = y1 - y0, h1 = h0 / 2;
    const UINT64 pitch0 = static_cast<UINT64>(kHd) * 4, pitch1 = static_cast<UINT64>(kHd / 2) * 4;   // both 256-aligned
    const UINT64 off1 = (pitch0 * h0 + 511) & ~511ull;
    const UINT64 total = off1 + pitch1 * h1;
    D3D12_RESOURCE_DESC ud{};
    ud.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    ud.Width = total; ud.Height = 1; ud.DepthOrArraySize = 1; ud.MipLevels = 1;
    ud.SampleDesc.Count = 1; ud.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12MA::ALLOCATION_DESC uad{};
    uad.HeapType = D3D12_HEAP_TYPE_UPLOAD;
    ID3D12Resource *up = nullptr;
    D3D12MA::Allocation *upa = nullptr;
    if (FAILED(g_dx.allocator->CreateResource(&uad, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, &upa, IID_PPV_ARGS(&up)))) return;
    uint8_t *m = nullptr;
    if (FAILED(up->Map(0, nullptr, reinterpret_cast<void **>(&m)))) { up->Release(); upa->Release(); return; }
    memcpy(m, ft.px.data() + static_cast<size_t>(y0) * pitch0, static_cast<size_t>(pitch0) * h0);
    const uint8_t *mip = ft.px.data() + static_cast<size_t>(kHd) * kHd * 4;
    memcpy(m + off1, mip + static_cast<size_t>(y0 / 2) * pitch1, static_cast<size_t>(pitch1) * h1);
    up->Unmap(0, nullptr);
    dx_transition(ft.res, &ft.st, D3D12_RESOURCE_STATE_COPY_DEST);
    for (int lv = 0; lv < kHdMips; lv++) {
        D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
        dst.pResource = ft.res; dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; dst.SubresourceIndex = static_cast<UINT>(lv);
        src.pResource = up; src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint.Offset = lv ? off1 : 0;
        src.PlacedFootprint.Footprint.Format = ft.fmt;
        src.PlacedFootprint.Footprint.Width = static_cast<UINT>(lv ? kHd / 2 : kHd);
        src.PlacedFootprint.Footprint.Height = static_cast<UINT>(lv ? h1 : h0);
        src.PlacedFootprint.Footprint.Depth = 1;
        src.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(lv ? pitch1 : pitch0);
        if (src.PlacedFootprint.Footprint.Height == 0) continue;
        g_dx.cmd->CopyTextureRegion(&dst, 0, static_cast<UINT>(lv ? y0 / 2 : y0), 0, &src, nullptr);
    }
    dx_transition(ft.res, &ft.st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    dx_defer_release({up, upa, -1, -1, -1});
}

void release(FontTex &ft) {
    if (ft.t && ft.t->hd_srv == ft.srv) { ft.t->hd_srv = -1; ft.t->tex_hash = 0; }
    if (ft.res) dx_defer_release({ft.res, ft.alloc, -1, -1, ft.srv});
    ft = FontTex{};
}

}  // namespace

// Upload hook (top mip of a 2D texture, rows as converted to DXGI). True when the texture is the game's glyph
// sheet: it then draws from the HD sheet (t->hd_srv) and skips the normal replacement path.
bool hdfont_on_upload(DxRes *t, const uint8_t *rows, uint32_t pitch, uint32_t w, uint32_t h, uint32_t d3d_fmt) {
    auto known = std::find_if(g_tex.begin(), g_tex.end(), [&](const FontTex &f) { return f.t == t; });
    const bool candidate = w == static_cast<uint32_t>(kSheet) && h == static_cast<uint32_t>(kSheet) && d3d_fmt == 21u &&
                           (t->dxgi_fmt == DXGI_FORMAT_B8G8R8A8_UNORM || t->dxgi_fmt == DXGI_FORMAT_R8G8B8A8_UNORM);
    if (!candidate || !load()) {
        if (known != g_tex.end()) { release(*known); g_tex.erase(known); }
        return false;
    }
    const uint8_t *sheet = static_cast<const uint8_t *>(GPTR(kSheetVa));
    uint8_t lv_alpha[16], col[3] = {255, 255, 255};
    if (!sheet || !matches(rows, pitch, sheet, lv_alpha, col)) {
        if (known != g_tex.end()) { release(*known); g_tex.erase(known); }
        return false;
    }
    if (known == g_tex.end()) {
        if (g_tex.size() >= 4) { release(g_tex.front()); g_tex.erase(g_tex.begin()); }
        g_tex.emplace_back();
        known = g_tex.end() - 1;
        known->t = t;
        known->fmt = t->dxgi_fmt;
        if (!create(*known)) { g_tex.erase(known); return false; }
        rt_log("HD font: game glyph sheet found (%ux%u), drawing it at %dx%d", w, h, kHd, kHd);
    }
    FontTex &ft = *known;
    const bool recolor = memcmp(ft.col, col, 3) != 0 || memcmp(ft.lv_alpha, lv_alpha, sizeof(lv_alpha)) != 0;
    memcpy(ft.col, col, 3);
    memcpy(ft.lv_alpha, lv_alpha, sizeof(lv_alpha));
    int dy0 = kHd, dy1 = 0;
    if (ft.fresh || recolor) {   // whole sheet: the space outside the slots, then every slot
        for (int y = 0; y < kHd; y++)
            for (int x = 0; x < kHd; x++) put(ft, x, y, ft.lv_alpha[nib(sheet, x / kScale, y / kScale)]);
        for (int s = 0; s < kSlots; s++) { ft.cell[s] = cell_hash(sheet, s); draw_cell(ft, sheet, s, ft.cell[s]); }
        dy0 = 0; dy1 = kHd;
        ft.fresh = false;
    } else {
        for (int s = 0; s < kSlots; s++) {
            const uint64_t hsh = cell_hash(sheet, s);
            if (hsh == ft.cell[s]) continue;
            ft.cell[s] = hsh;
            draw_cell(ft, sheet, s, hsh);
            const int y = (s / kCols) * kCellH * kScale;
            dy0 = std::min(dy0, y); dy1 = std::max(dy1, y + kCellH * kScale);
        }
    }
    if (dy1 > dy0) { build_mip(ft, dy0, dy1); upload_rows(ft, dy0, dy1); }
    t->tex_hash = kHdFontTexHash;
    t->hd_srv = ft.srv;
    for (int k = 0; k < 4; k++) t->hd_scale[k] = 1.0f;
    return true;
}

void hdfont_on_free(DxRes *t) {
    auto it = std::find_if(g_tex.begin(), g_tex.end(), [&](const FontTex &f) { return f.t == t; });
    if (it == g_tex.end()) return;
    release(*it);
    g_tex.erase(it);
}
