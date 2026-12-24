// SH4R_HDBuild - builds the remaster's HD extras on the player's PC and imports the community mods the
// player downloaded. Nothing made from Konami's files is shipped: everything here is rebuilt from the
// player's own copy of the game.
//
//   HD font     data\fontdata_kr.bin (+ the Arabic translation's font if installed) -> remaster\font\hd_font.bin
//   HD maps     14 map sheets from data\map_*.bin, Real-ESRGAN anime 4x then 4x + Lanczos 1/2 (= 8x)
//   HD signs    5 textures with text (notes, signs), Real-ESRGAN general 4x (alpha: bicubic)
//   Mods        FMV pack (remaster\movie), An4rchy's HD menus (*.tpf), the PS2 4K texture pack (matched by
//               hd_textures.txt) and the Arabic translation (languages\arabic\data); archive or folder.
//
// Usage: SH4R_HDBuild.exe --game <dir> [--fmv <p>] [--menus <p>] [--pack <p>] [--arabic <p>] [--cpu]
//        [--only font,maps,signs,mods]
// Progress (stdout, one per line): "@STEP <i> <n> <label>", "@PROG <0..1>", "@MSG <text>", "@WARN <text>",
// "@DONE <ok|fail>". Every file it creates is listed in <game>\remaster\sh4r_hd_files.txt (for the uninstaller).
#include <windows.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "net.h"
#include "gpu.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------------------------------------------
// output / progress

static void out(const char *fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    fputs(buf, stdout);
    fputc('\n', stdout);
    fflush(stdout);
}
static int g_step = 0, g_steps = 1;
static void step(const char *label) { out("@STEP %d %d %s", ++g_step, g_steps, label); }
static void prog(double f) { out("@PROG %.4f", std::clamp(f, 0.0, 1.0)); }

static std::string u8(const std::wstring &w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring wide(const std::string &s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static std::wstring lower(std::wstring s) {
    for (auto &c : s) c = (wchar_t)towlower(c);
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// created-file record (for the uninstaller)

static fs::path g_game;
static std::set<std::wstring> g_created;   // relative to the game folder, lower case for dedupe
static std::vector<std::wstring> g_created_list;

static void load_created() {
    std::ifstream f(g_game / L"remaster" / L"sh4r_hd_files.txt");
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty()) continue;
        std::wstring w = wide(line);
        if (g_created.insert(lower(w)).second) g_created_list.push_back(w);
    }
}
static void save_created() {
    fs::create_directories(g_game / L"remaster");
    std::ofstream f(g_game / L"remaster" / L"sh4r_hd_files.txt", std::ios::binary | std::ios::trunc);
    for (auto &w : g_created_list) f << u8(w) << "\r\n";
}
// Call BEFORE writing `abs`: records it only when we create it (never a file the player already had).
static void will_write(const fs::path &abs) {
    std::error_code ec;
    if (fs::exists(abs, ec)) return;
    std::wstring rel = fs::relative(abs, g_game, ec).wstring();
    if (ec || rel.empty() || rel.rfind(L"..", 0) == 0) return;
    if (g_created.insert(lower(rel)).second) g_created_list.push_back(rel);
}

static bool read_file(const fs::path &p, std::vector<uint8_t> &data) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    std::streamoff n = f.tellg();
    f.seekg(0);
    data.resize((size_t)n);
    if (n > 0) f.read((char *)data.data(), n);
    return (bool)f;
}
static bool write_file(const fs::path &p, const void *d, size_t n) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    will_write(p);
    fs::path tmp = p;
    tmp += L".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write((const char *)d, (std::streamsize)n);
        if (!f) return false;
    }
    return MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
}
static void png_sink(void *ctx, void *data, int size) {
    auto *v = (std::vector<uint8_t> *)ctx;
    v->insert(v->end(), (uint8_t *)data, (uint8_t *)data + size);
}
static bool write_png(const fs::path &p, int w, int h, int comp, const uint8_t *px) {
    std::vector<uint8_t> buf;
    stbi_write_png_compression_level = 6;
    if (!stbi_write_png_to_func(png_sink, &buf, w, h, comp, px, w * comp)) return false;
    return write_file(p, buf.data(), buf.size());
}

static uint64_t fnv1a64(const uint8_t *p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

// ---------------------------------------------------------------------------------------------------------------
// Real-ESRGAN through ncnn (Vulkan, CPU fallback). Tiled like realesrgan-ncnn-vulkan: 200 px tiles with a 10 px
// edge-clamped border, 4x per pass.

struct Upscaler {
    ncnn::Net net;
    bool ok = false;
    bool load(const fs::path &dir, const char *name, bool gpu) {
        net.opt.use_vulkan_compute = gpu;
        net.opt.num_threads = (int)std::max(1u, std::thread::hardware_concurrency());
        // ncnn's path overloads are narrow (ANSI): open the files ourselves so any game path works
        FILE *fp = _wfopen((dir / (wide(name) + L".param")).c_str(), L"rb");
        FILE *fb = _wfopen((dir / (wide(name) + L".bin")).c_str(), L"rb");
        if (!fp || !fb) {
            if (fp) fclose(fp);
            if (fb) fclose(fb);
            return false;
        }
        bool good = net.load_param(fp) == 0 && net.load_model(fb) == 0;
        fclose(fp);
        fclose(fb);
        ok = good;
        return good;
    }
    // rgb: w*h*3 bytes. Returns (4w)*(4h)*3 bytes.
    std::vector<uint8_t> up4(const uint8_t *rgb, int w, int h, double p0 = 0, double p1 = 1) {
        const int T = 200, P = 10;
        std::vector<uint8_t> dst((size_t)w * 4 * h * 4 * 3);
        int ntx = (w + T - 1) / T, nty = (h + T - 1) / T, done = 0;
        std::vector<float> tile;
        for (int y0 = 0; y0 < h; y0 += T) {
            for (int x0 = 0; x0 < w; x0 += T) {
                int y1 = std::min(y0 + T, h), x1 = std::min(x0 + T, w);
                int tw = (x1 - x0) + 2 * P, th = (y1 - y0) + 2 * P;
                ncnn::Mat in(tw, th, 3);
                for (int c = 0; c < 3; c++) {
                    float *pl = in.channel(c);
                    for (int ty = 0; ty < th; ty++) {
                        int sy = std::clamp(y0 - P + ty, 0, h - 1);
                        for (int tx = 0; tx < tw; tx++) {
                            int sx = std::clamp(x0 - P + tx, 0, w - 1);
                            pl[ty * tw + tx] = rgb[((size_t)sy * w + sx) * 3 + c] * (1.0f / 255.0f);
                        }
                    }
                }
                ncnn::Extractor ex = net.create_extractor();
                ex.input("data", in);
                ncnn::Mat o;
                ex.extract("output", o);
                for (int c = 0; c < 3; c++) {
                    const float *pl = o.channel(c);
                    for (int yy = 0; yy < (y1 - y0) * 4; yy++) {
                        const float *row = pl + (size_t)(yy + P * 4) * o.w + P * 4;
                        uint8_t *drow = dst.data() + (((size_t)(y0 * 4 + yy)) * w * 4 + x0 * 4) * 3 + c;
                        for (int xx = 0; xx < (x1 - x0) * 4; xx++) {
                            float v = std::clamp(row[xx], 0.0f, 1.0f) * 255.0f;
                            drow[xx * 3] = (uint8_t)std::lround(v);
                        }
                    }
                }
                prog(p0 + (p1 - p0) * (double)++done / (ntx * nty));
            }
        }
        return dst;
    }
};

// PIL-style separable resample (Image.resize with LANCZOS a=3 or BICUBIC a=-0.5) of an interleaved 8-bit image.
enum Filter { F_LANCZOS, F_BICUBIC };
static std::vector<uint8_t> pil_resize(const uint8_t *src, int w, int h, int comp, int ow, int oh, Filter flt) {
    auto sinc = [](double x) { if (x == 0.0) return 1.0; x *= 3.14159265358979323846; return std::sin(x) / x; };
    auto kernel = [&](double x) -> double {
        if (flt == F_LANCZOS) return (x > -3.0 && x < 3.0) ? sinc(x) * sinc(x / 3.0) : 0.0;
        const double a = -0.5;
        x = std::fabs(x);
        if (x < 1.0) return ((a + 2.0) * x - (a + 3.0)) * x * x + 1.0;
        if (x < 2.0) return (((x - 5.0) * x + 8.0) * x - 4.0) * a;
        return 0.0;
    };
    const double base_support = flt == F_LANCZOS ? 3.0 : 2.0;
    auto weights = [&](int n_in, int n_out, std::vector<int> &lo, std::vector<int> &cnt, std::vector<double> &wt, int &kmax) {
        double scale = (double)n_in / n_out, fscale = std::max(scale, 1.0), support = base_support * fscale;
        kmax = (int)std::ceil(support) * 2 + 1;
        lo.resize(n_out); cnt.resize(n_out); wt.assign((size_t)n_out * kmax, 0.0);
        for (int i = 0; i < n_out; i++) {
            double center = (i + 0.5) * scale;
            int a = std::max(0, (int)(center - support + 0.5));
            int b = std::min(n_in, (int)(center + support + 0.5));
            double sum = 0;
            for (int j = a; j < b; j++) { double v = kernel((j - center + 0.5) / fscale); wt[(size_t)i * kmax + j - a] = v; sum += v; }
            if (sum != 0) for (int j = 0; j < b - a; j++) wt[(size_t)i * kmax + j] /= sum;
            lo[i] = a; cnt[i] = b - a;
        }
    };
    std::vector<int> lox, cx, loy, cy; std::vector<double> wx, wy; int kx, ky;
    weights(w, ow, lox, cx, wx, kx);
    weights(h, oh, loy, cy, wy, ky);
    // PIL rounds and clamps to 8 bits after each pass
    std::vector<uint8_t> tmp((size_t)ow * h * comp);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < ow; x++)
            for (int c = 0; c < comp; c++) {
                double s = 0;
                for (int k = 0; k < cx[x]; k++) s += wx[(size_t)x * kx + k] * src[((size_t)y * w + lox[x] + k) * comp + c];
                tmp[((size_t)y * ow + x) * comp + c] = (uint8_t)std::clamp((int)std::lround(s), 0, 255);
            }
    std::vector<uint8_t> dst((size_t)ow * oh * comp);
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++)
            for (int c = 0; c < comp; c++) {
                double s = 0;
                for (int k = 0; k < cy[y]; k++) s += wy[(size_t)y * ky + k] * tmp[((size_t)(loy[y] + k) * ow + x) * comp + c];
                dst[((size_t)y * ow + x) * comp + c] = (uint8_t)std::clamp((int)std::lround(s), 0, 255);
            }
    return dst;
}

static inline uint8_t pil_luma(const uint8_t *p) {   // PIL "L" conversion
    return (uint8_t)((p[0] * 19595 + p[1] * 38470 + p[2] * 7471 + 0x8000) >> 16);
}

// ---------------------------------------------------------------------------------------------------------------
// DXT1/3/5 decode (SH4 texture records: "<w u32><h u32><fourcc>", mip0 offset at +0x30 relative to record-0x20)

static void dxt_decode(const uint8_t *src, int w, int h, uint32_t fourcc, std::vector<uint8_t> &rgba) {
    rgba.assign((size_t)w * h * 4, 0);
    bool d1 = fourcc == '1TXD', d3 = fourcc == '3TXD';
    int bs = d1 ? 8 : 16;
    const uint8_t *p = src;
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4, p += bs) {
            const uint8_t *cb = p + (d1 ? 0 : 8);
            uint32_t c0 = cb[0] | cb[1] << 8, c1 = cb[2] | cb[3] << 8;
            uint32_t bits = cb[4] | cb[5] << 8 | cb[6] << 16 | (uint32_t)cb[7] << 24;
            int col[4][4];
            auto unpack = [](uint32_t c, int *o) { o[0] = ((c >> 11) & 31) * 255 / 31; o[1] = ((c >> 5) & 63) * 255 / 63; o[2] = (c & 31) * 255 / 31; o[3] = 255; };
            unpack(c0, col[0]);
            unpack(c1, col[1]);
            if (!d1 || c0 > c1) {
                for (int k = 0; k < 3; k++) { col[2][k] = (2 * col[0][k] + col[1][k]) / 3; col[3][k] = (col[0][k] + 2 * col[1][k]) / 3; }
                col[2][3] = col[3][3] = 255;
            } else {
                for (int k = 0; k < 3; k++) { col[2][k] = (col[0][k] + col[1][k]) / 2; col[3][k] = 0; }
                col[2][3] = 255; col[3][3] = 0;
            }
            int apal[8] = {};
            uint64_t abits = 0;
            if (!d1 && !d3) {
                int a0 = p[0], a1 = p[1];
                apal[0] = a0; apal[1] = a1;
                if (a0 > a1) for (int i = 1; i < 7; i++) apal[1 + i] = ((7 - i) * a0 + i * a1) / 7;
                else { for (int i = 1; i < 5; i++) apal[1 + i] = ((5 - i) * a0 + i * a1) / 5; apal[6] = 0; apal[7] = 255; }
                for (int k = 0; k < 6; k++) abits |= (uint64_t)p[2 + k] << (8 * k);
            }
            for (int i = 0; i < 16; i++) {
                int x = bx + (i & 3), y = by + (i >> 2);
                if (x >= w || y >= h) continue;
                int *c = col[(bits >> (2 * i)) & 3];
                uint8_t *d = &rgba[((size_t)y * w + x) * 4];
                d[0] = (uint8_t)c[0]; d[1] = (uint8_t)c[1]; d[2] = (uint8_t)c[2];
                if (d1) d[3] = (uint8_t)c[3];
                else if (d3) d[3] = (uint8_t)(((p[i / 2] >> (4 * (i & 1))) & 15) * 17);
                else d[3] = (uint8_t)apal[(abits >> (3 * i)) & 7];
            }
        }
}

struct TexSrc {
    const char *id;
    const char *file;
    uint32_t rec;
    int map;
    uint64_t hash;   // FNV-1a 64 of the record's DXT data (GOG 1.0 files)
};
static const TexSrc kTextures[] = {
    {"10d905733c0be807", "sb08.bin", 0x1cee38, 0, 0xc89ff5beeff7ad60ull},      // newspaper stand
    {"44a632b81d8ddf61", "sb08.bin", 0x1cef88, 0, 0x62aee47f6c954f62ull},      // subway sign
    {"2c025ed44c76ef6a", "bd04.bin", 0xbe698, 0, 0x3b6225887ddc5263ull},       // CAUTION tape
    {"6b5068d30e6178ce", "rl00b.bin", 0x25ed28, 0, 0xc6fa882f1fbaba41ull},     // "Don't go Out!!"
    {"c390c01d42e00c04", "event_sb.bin", 0xa358, 0, 0xeb7129a3a0f04eb5ull},    // card
    {"1168a49a9e302417", "map_hs.bin", 0x100, 1, 0xc462465d92c23826ull},
    {"3ad8da72250fd680", "map_ie.bin", 0x198, 1, 0x9a72ece0b2a98971ull},
    {"4644376689384fad", "map_bd.bin", 0x170, 1, 0x392a06caf2234a30ull},
    {"4cd9deffbc258305", "map_fr.bin", 0xd8, 1, 0x5b81243d0a24a75cull},
    {"692897e17f1d601d", "map_cm.bin", 0x198, 1, 0x6b22020ee4cd7ed8ull},
    {"70a0be44ba4f5fc1", "map_sb.bin", 0x150, 1, 0x3f215a48597a7fbcull},
    {"74e29cc042889dbe", "map_cm.bin", 0x208, 1, 0x44ef6238beec5c53ull},
    {"7a4f835754298fca", "map_hs.bin", 0x170, 1, 0xb72d13a3eebe1c97ull},
    {"862064b082597ed3", "map_cm.bin", 0x128, 1, 0x9deab6b498d03bbaull},
    {"9278479638c2fb45", "map_mz.bin", 0x128, 1, 0x86fa536d8d196804ull},
    {"9865e2a70e07ae88", "map_bd.bin", 0x100, 1, 0xd9e4c4ef9d94c66dull},
    {"bfc255d78835dee0", "map_ie.bin", 0x128, 1, 0x6fe4a740e21aa655ull},
    {"de2b47a0577c5423", "map_sb.bin", 0x230, 1, 0x27ebc1010b6e0e76ull},
    {"f7166cb75b0355c3", "map_sb.bin", 0x2a0, 1, 0xe00e96be13c1fe4aull},
};

static bool load_texture(const TexSrc &t, int &w, int &h, std::vector<uint8_t> &rgba) {
    std::vector<uint8_t> b;
    if (!read_file(g_game / L"data" / wide(t.file), b)) return false;
    if (t.rec + 0x34 > b.size()) return false;
    uint32_t fourcc;
    memcpy(&w, &b[t.rec], 4);
    memcpy(&h, &b[t.rec + 4], 4);
    memcpy(&fourcc, &b[t.rec + 8], 4);
    uint32_t mip0;
    memcpy(&mip0, &b[t.rec + 0x30], 4);
    size_t off = (size_t)t.rec - 0x20 + mip0;
    size_t size = (size_t)(w / 4) * (h / 4) * (fourcc == '1TXD' ? 8 : 16);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || off + size > b.size()) return false;
    if (fnv1a64(&b[off], size) != t.hash) return false;
    dxt_decode(&b[off], w, h, fourcc, rgba);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// SH4 font decoder (port of 0x00556BC0; see scripts/font/fontdec.py)

static const int kFontH[4] = {32, 26, 32, 26};
static const int kCjkW[4] = {25, 20, 25, 20};
struct Glyph { int w = 0, h = 0; std::vector<uint8_t> px; };

struct Bits3 {
    const std::vector<uint8_t> &b;
    size_t p;
    uint32_t cnt = 0x20, acc = 0;
    Bits3(const std::vector<uint8_t> &bb, size_t pos) : b(bb), p(pos) {}
    uint32_t get() {
        uint32_t hi = 0;
        if (cnt > 0x1d) {
            uint32_t w = 0;
            if (p + 4 <= b.size()) memcpy(&w, &b[p], 4);
            p += 4;
            hi = (uint32_t)(((uint64_t)w >> ((cnt - 0x1d) & 31)) & 0xe0000000u);
            acc = (uint32_t)(((uint64_t)w << ((0x20 - cnt) & 31)) & 0xffffffffu) | acc;
            cnt -= 0x20;
        }
        uint32_t v = acc & 7;
        cnt += 3;
        acc = (acc >> 3) | hi;
        return v;
    }
};

static uint16_t rd16(const std::vector<uint8_t> &b, size_t o) { return o + 2 <= b.size() ? (uint16_t)(b[o] | b[o + 1] << 8) : 0; }
static uint32_t rd32(const std::vector<uint8_t> &b, size_t o) { uint32_t v = 0; if (o + 4 <= b.size()) memcpy(&v, &b[o], 4); return v; }

static int code_limit(const std::vector<uint8_t> &b, size_t base) {
    size_t mn = b.size();
    int n = 0;
    for (int c = 0; c < 0x2c80 - 0xe8; c++) {
        size_t pos = base + (size_t)(c + 0xe8) * 2;
        if (pos + 2 > mn) break;
        uint16_t o = rd16(b, pos);
        if (o) mn = std::min(mn, base + (size_t)o * 4);
        n = c + 1;
    }
    return n;
}

static bool font_glyph(const std::vector<uint8_t> &b, size_t base, int limit, int code, int font, Glyph &g) {
    if (code >= limit) return false;
    std::vector<uint16_t> ranges;
    for (size_t i = base;; i += 2) {
        if (i + 2 > b.size()) return false;
        uint16_t v = rd16(b, i);
        if (!v) break;
        ranges.push_back(v);
    }
    int hi = 0;
    for (uint16_t r : ranges) if (r <= code) hi++;
    uint16_t off = rd16(b, base + (size_t)(code + 0xe8) * 2);
    if (!off) return false;
    int w = code < 0xe0 ? (base + 0x10 + code < b.size() ? b[base + 0x10 + code] : 0) : kCjkW[font];
    if (!w) return false;
    int h = kFontH[font];
    Bits3 bits(b, base + ((size_t)hi * 0x10000 + off) * 4);
    g.w = w; g.h = h; g.px.assign((size_t)w * h, 0);
    uint32_t run = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t v;
            if (run == 0) {
                v = bits.get();
                if (v == 7) {
                    v = 0;
                    uint32_t n = bits.get();
                    if (n == 0) {
                        n = bits.get() + 7;
                        if (n == 7) {
                            n = bits.get() + 14;
                            if (n == 14) {
                                uint32_t a = bits.get(), c = bits.get();
                                n = a + 0x15 + c * 8;
                                if (n == 0x15) {
                                    uint32_t a2 = bits.get(), c2 = bits.get(), e2 = bits.get();
                                    n = a2 + 0x54 + c2 * 8 + e2 * 0x40;
                                }
                            }
                        }
                    }
                    run = n;
                }
            } else {
                v = 0;
                run--;
            }
            g.px[(size_t)y * w + x] = (uint8_t)v;
        }
    return true;
}

static const int CELL_W = 26, CELL_H = 34;
static uint64_t cell_hash(const Glyph &g) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (int y = 0; y < CELL_H; y++)
        for (int x = 0; x < CELL_W; x++) {
            uint8_t v = (y < g.h && x < g.w) ? g.px[(size_t)y * g.w + x] : 0;
            h = (h ^ v) * 0x100000001B3ull;
        }
    return h;
}

// (font, code) -> glyph, in the decoder's natural order
static bool load_font(const fs::path &p, std::vector<std::pair<std::pair<int, int>, Glyph>> &outv) {
    std::vector<uint8_t> b;
    if (!read_file(p, b) || b.size() < 16) return false;
    uint32_t cnt = rd32(b, 0);
    if (cnt < 2 || cnt > 16) return false;
    for (int f = 0; f < 2; f++) {
        size_t base = rd32(b, 4 + 4 * f);
        if (base >= b.size()) return false;
        int limit = code_limit(b, base);
        for (int code = 0; code < 0x2c80 - 0xe8; code++) {
            Glyph g;
            if (!font_glyph(b, base, limit, code, f, g)) continue;
            if (g.w > CELL_W || g.h > CELL_H) continue;
            bool any = false;
            for (uint8_t v : g.px) if (v) { any = true; break; }
            if (!any) continue;
            outv.push_back({{f, code}, std::move(g)});
        }
    }
    return true;
}

static bool build_font(Upscaler &up) {
    step("Building the HD font from your game");
    std::vector<std::pair<std::pair<int, int>, Glyph>> orig, ar;
    if (!load_font(g_game / L"data" / L"fontdata_kr.bin", orig)) { out("@WARN Could not read data\\fontdata_kr.bin; HD font skipped."); return false; }
    fs::path arp = g_game / L"languages" / L"arabic" / L"data" / L"fontdata_kr.bin";
    if (fs::exists(arp)) load_font(arp, ar);
    std::map<uint64_t, const Glyph *> pick;   // sorted by hash like the reference tool
    std::map<std::pair<int, int>, const Glyph *> orig_by;
    for (auto &kv : orig) { pick[cell_hash(kv.second)] = &kv.second; orig_by[kv.first] = &kv.second; }
    for (auto &kv : ar) {
        auto it = orig_by.find(kv.first);
        if (kv.first.second < 0xe0 || it == orig_by.end() || it->second->px != kv.second.px || it->second->h != kv.second.h || it->second->w != kv.second.w)
            pick[cell_hash(kv.second)] = &kv.second;
    }
    out("@MSG %zu glyphs (%zu game, %zu Arabic)", pick.size(), orig.size(), ar.size());

    const int SW = 1024, PAD = 8, PW = CELL_W + PAD, PH = CELL_H + PAD, S = 4;
    const int per_row = SW / PW, rows_per = SW / PH, per_sheet = per_row * rows_per;
    static const uint8_t lv[7] = {0, 42, 85, 128, 170, 212, 255};   // round(v*255/6), Python rounding
    std::vector<std::pair<uint64_t, const Glyph *>> items(pick.begin(), pick.end());
    int nsheets = (int)((items.size() + per_sheet - 1) / per_sheet);
    struct Entry { uint64_t h; int w, hh; uint32_t off; };
    std::vector<Entry> entries;
    std::vector<uint8_t> blob;
    for (int n = 0; n < nsheets; n++) {
        std::vector<uint8_t> sheet((size_t)SW * SW * 3, 0);
        size_t first = (size_t)n * per_sheet, last = std::min(items.size(), first + per_sheet);
        for (size_t j = first; j < last; j++) {
            const Glyph &g = *items[j].second;
            int k = (int)(j - first), x = (k % per_row) * PW + PAD / 2, y = (k / per_row) * PH + PAD / 2;
            for (int yy = 0; yy < g.h; yy++)
                for (int xx = 0; xx < g.w; xx++) {
                    uint8_t v = lv[std::min<int>(g.px[(size_t)yy * g.w + xx], 6)];
                    uint8_t *d = &sheet[((size_t)(y + yy) * SW + x + xx) * 3];
                    d[0] = d[1] = d[2] = v;
                }
        }
        auto big = up.up4(sheet.data(), SW, SW, (double)n / nsheets, (double)(n + 1) / nsheets);
        int BW = SW * S;
        for (size_t j = first; j < last; j++) {
            const Glyph &g = *items[j].second;
            int k = (int)(j - first), x = (k % per_row) * PW + PAD / 2, y = (k / per_row) * PH + PAD / 2;
            entries.push_back({items[j].first, g.w, g.h, (uint32_t)blob.size()});
            for (int yy = 0; yy < g.h * S; yy++)
                for (int xx = 0; xx < g.w * S; xx++) {
                    uint8_t L = pil_luma(&big[((size_t)(y * S + yy) * BW + x * S + xx) * 3]);
                    blob.push_back(L < 6 ? 0 : L);   // drop the faint haze around strokes
                }
        }
    }
    std::vector<uint8_t> file;
    auto put = [&](const void *p, size_t n) { file.insert(file.end(), (const uint8_t *)p, (const uint8_t *)p + n); };
    put("SH4F", 4);
    uint32_t hdr[3] = {1, (uint32_t)S, (uint32_t)entries.size()};
    put(hdr, 12);
    for (auto &e : entries) {
        uint16_t wh[2] = {(uint16_t)e.w, (uint16_t)e.hh};
        put(&e.h, 8); put(wh, 4); put(&e.off, 4);
    }
    put(blob.data(), blob.size());
    if (!write_file(g_game / L"remaster" / L"font" / L"hd_font.bin", file.data(), file.size())) {
        out("@WARN Could not write remaster\\font\\hd_font.bin");
        return false;
    }
    out("@MSG HD font: %zu glyphs", entries.size());
    return true;
}

static bool build_textures(Upscaler &anime, Upscaler &general, bool maps) {
    step(maps ? "Building the HD maps from your game" : "Sharpening signs and notes from your game");
    std::vector<const TexSrc *> list;
    for (auto &t : kTextures) if (t.map == (maps ? 1 : 0)) list.push_back(&t);
    int done = 0, bad = 0;
    for (const TexSrc *t : list) {
        double p0 = (double)done / list.size(), p1 = (double)(done + 1) / list.size();
        int w, h;
        std::vector<uint8_t> rgba;
        fs::path dst = g_game / L"remaster" / L"textures" / (wide(t->id) + L".png");
        if (!load_texture(*t, w, h, rgba)) { bad++; done++; out("@WARN %s: not found in data\\%s (different game version?)", t->id, t->file); continue; }
        if (maps) {
            // Line art lives in alpha (over one colour on most sheets): upscale 255-alpha as grey with the anime
            // model, 4x then 4x + Lanczos 1/2 (= 8x), and map back to the original alpha range. Sheets painted in
            // colour get their colour through the same chain.
            int amax = 0;
            bool one_colour = true;
            for (size_t i = 0; i < (size_t)w * h; i++) {
                amax = std::max<int>(amax, rgba[i * 4 + 3]);
                if (memcmp(&rgba[i * 4], &rgba[0], 3) != 0) one_colour = false;
            }
            auto up8 = [&](const std::vector<uint8_t> &in, double q0, double q1) {
                auto a4 = anime.up4(in.data(), w, h, q0, q0 + (q1 - q0) * 0.2);
                auto a16 = anime.up4(a4.data(), w * 4, h * 4, q0 + (q1 - q0) * 0.2, q1);
                std::vector<uint8_t>().swap(a4);
                return pil_resize(a16.data(), w * 16, h * 16, 3, w * 8, h * 8, F_LANCZOS);
            };
            std::vector<uint8_t> grey((size_t)w * h * 3), col;
            for (size_t i = 0; i < (size_t)w * h; i++) grey[i * 3] = grey[i * 3 + 1] = grey[i * 3 + 2] = (uint8_t)(255 - rgba[i * 4 + 3]);
            double mid = one_colour ? p1 : (p0 + p1) / 2;
            auto a8 = up8(grey, p0, mid);
            if (!one_colour) {
                std::vector<uint8_t> rgb((size_t)w * h * 3);
                for (size_t i = 0; i < (size_t)w * h; i++) memcpy(&rgb[i * 3], &rgba[i * 4], 3);
                col = up8(rgb, mid, p1);
            }
            int W = w * 8, H = h * 8;
            std::vector<uint8_t> o((size_t)W * H * 4);
            for (size_t i = 0; i < (size_t)W * H; i++) {
                int L = pil_luma(&a8[i * 3]);
                memcpy(&o[i * 4], one_colour ? &rgba[0] : &col[i * 3], 3);
                o[i * 4 + 3] = (uint8_t)((255 - L) * amax / 255);   // truncate: keeps the empty paper at 0
            }
            if (!write_png(dst, W, H, 4, o.data())) { bad++; out("@WARN could not write %s", u8(dst.wstring()).c_str()); }
        } else {
            // colour: Real-ESRGAN general 4x; alpha (cut-out edges): bicubic 4x clamped to the original range
            std::vector<uint8_t> rgb((size_t)w * h * 3), al((size_t)w * h);
            int amin = 255, amax = 0;
            for (size_t i = 0; i < (size_t)w * h; i++) {
                memcpy(&rgb[i * 3], &rgba[i * 4], 3);
                al[i] = rgba[i * 4 + 3];
                amin = std::min<int>(amin, al[i]); amax = std::max<int>(amax, al[i]);
            }
            auto big = general.up4(rgb.data(), w, h, p0, p1);
            int W = w * 4, H = h * 4;
            std::vector<uint8_t> bigA;
            if (amin != amax) bigA = pil_resize(al.data(), w, h, 1, W, H, F_BICUBIC);
            std::vector<uint8_t> o((size_t)W * H * 4);
            for (size_t i = 0; i < (size_t)W * H; i++) {
                memcpy(&o[i * 4], &big[i * 3], 3);
                o[i * 4 + 3] = amin == amax ? (uint8_t)amin : (uint8_t)std::clamp<int>(bigA[i], amin, amax);
            }
            if (!write_png(dst, W, H, 4, o.data())) { bad++; out("@WARN could not write %s", u8(dst.wstring()).c_str()); }
        }
        done++;
        prog(p1);
        save_created();
    }
    out("@MSG %d of %zu done", (int)list.size() - bad, list.size());
    return bad == 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Mod import. A source is an archive (.zip/.7z/.rar, extracted with the bundled 7-Zip) or a folder (or any file
// inside one).

static fs::path g_tools;   // <game>\sh4r_tools

struct Source {
    bool archive = false;
    fs::path path;                      // archive file or folder
    std::vector<std::wstring> entries;  // archive: entry paths ('\' separated); folder: relative file paths
    std::vector<uint64_t> sizes;
};

static bool run_capture(const std::wstring &cmdline, std::string &output, double p0 = -1, double p1 = -1) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cl(cmdline.begin(), cmdline.end());
    cl.push_back(0);
    BOOL ok = CreateProcessW(nullptr, cl.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return false; }
    char buf[4096];
    DWORD n;
    std::string line;
    while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n) {
        output.append(buf, n);
        if (p0 >= 0) {   // 7-Zip -bsp1 progress: " 42% ..." separated by \b / \r
            for (DWORD i = 0; i < n; i++) {
                char c = buf[i];
                if (c == '\b' || c == '\r' || c == '\n') {
                    int pc;
                    if (sscanf(line.c_str(), " %d%%", &pc) == 1) prog(p0 + (p1 - p0) * pc / 100.0);
                    line.clear();
                } else line += c;
            }
        }
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0 || code == 1;   // 1 = warnings
}

static std::wstring q(const fs::path &p) { return L"\"" + p.wstring() + L"\""; }

static bool open_source(const fs::path &raw, Source &s) {
    std::error_code ec;
    if (!fs::exists(raw, ec)) return false;
    std::wstring ext = lower(raw.extension().wstring());
    if (fs::is_regular_file(raw, ec) && (ext == L".zip" || ext == L".7z" || ext == L".rar")) {
        s.archive = true;
        s.path = raw;
        std::string o;
        if (!run_capture(q(g_tools / L"7z.exe") + L" l -ba -slt -sccUTF-8 " + q(raw), o)) return false;
        std::wstring cur;
        bool dir = false;
        uint64_t size = 0;
        auto flush = [&]() { if (!cur.empty() && !dir) { s.entries.push_back(cur); s.sizes.push_back(size); } cur.clear(); dir = false; size = 0; };
        size_t i = 0;
        while (i < o.size()) {
            size_t e = o.find('\n', i);
            if (e == std::string::npos) e = o.size();
            std::string l = o.substr(i, e - i);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            i = e + 1;
            if (l.rfind("Path = ", 0) == 0) { flush(); cur = wide(l.substr(7)); for (auto &c : cur) if (c == L'/') c = L'\\'; }
            else if (l.rfind("Folder = +", 0) == 0) dir = true;
            else if (l.rfind("Attributes = D", 0) == 0) dir = true;
            else if (l.rfind("Size = ", 0) == 0) size = strtoull(l.c_str() + 7, nullptr, 10);
        }
        flush();
        return !s.entries.empty();
    }
    s.archive = false;
    s.path = fs::is_directory(raw, ec) ? raw : raw.parent_path();
    for (auto it = fs::recursive_directory_iterator(s.path, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it->is_regular_file(ec)) {
            s.entries.push_back(fs::relative(it->path(), s.path, ec).wstring());
            s.sizes.push_back(it->file_size(ec));
        }
    }
    return !s.entries.empty();
}

static std::wstring base_name(const std::wstring &e) {
    size_t p = e.find_last_of(L'\\');
    return p == std::wstring::npos ? e : e.substr(p + 1);
}

// Make the chosen entries available as real files. Archives: extracted (paths kept) into a staging folder next to
// the game so the results can be moved, not copied. Returns entry -> file path.
static bool materialise(Source &s, const std::vector<std::wstring> &want, std::map<std::wstring, fs::path> &files,
                        fs::path &stage, double p0, double p1) {
    if (!s.archive) {
        for (auto &e : want) files[e] = s.path / e;
        return true;
    }
    stage = g_game / L".sh4r_stage";
    std::error_code ec;
    fs::remove_all(stage, ec);
    fs::create_directories(stage, ec);
    fs::path lst = stage / L"list.txt";
    {
        std::ofstream f(lst, std::ios::binary);
        for (auto &e : want) f << u8(e) << "\n";
    }
    std::string o;
    bool ok = run_capture(q(g_tools / L"7z.exe") + L" x -y -bsp1 -bso0 -scsUTF-8 -o" + q(stage) + L" " + q(s.path) + L" @" + q(lst), o, p0, p1);
    for (auto &e : want) files[e] = stage / e;
    return ok;
}

static bool place(const fs::path &src, const fs::path &dst, bool move) {
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    will_write(dst);
    if (fs::exists(dst, ec)) fs::remove(dst, ec);
    if (move && MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    if (!move && CreateHardLinkW(dst.c_str(), src.c_str(), nullptr)) return true;
    return CopyFileW(src.c_str(), dst.c_str(), FALSE) != 0;
}

static bool free_space_ok(uint64_t need) {
    ULARGE_INTEGER avail{};
    if (!GetDiskFreeSpaceExW(g_game.c_str(), &avail, nullptr, nullptr)) return true;
    return avail.QuadPart > need + (512ull << 20);
}

static bool import_fmv(const fs::path &p) {
    step("Installing the FMV cutscene pack");
    Source s;
    if (!open_source(p, s)) { out("@WARN FMV pack: cannot read %s", u8(p.wstring()).c_str()); return false; }
    std::vector<std::wstring> want;
    uint64_t total = 0;
    for (size_t i = 0; i < s.entries.size(); i++) {
        std::wstring b = lower(base_name(s.entries[i]));
        if (b.size() == 8 && b.rfind(L"m_", 0) == 0 && b.substr(4) == L".pac" && iswdigit(b[2]) && iswdigit(b[3])) {
            want.push_back(s.entries[i]);
            total += s.sizes[i];
        }
    }
    if (want.empty()) { out("@WARN That download has no movie files (m_00.pac ...). Is it the FMV cutscenes pack?"); return false; }
    if (!free_space_ok(total)) { out("@WARN Not enough disk space for the FMV pack."); return false; }
    std::map<std::wstring, fs::path> files;
    fs::path stage;
    bool ok = materialise(s, want, files, stage, 0.0, 0.9);
    int n = 0;
    for (auto &e : want)
        if (fs::exists(files[e]) && place(files[e], g_game / L"remaster" / L"movie" / lower(base_name(e)), s.archive)) n++;
    std::error_code ec;
    if (!stage.empty()) fs::remove_all(stage, ec);
    save_created();
    out("@MSG %d cutscenes installed", n);
    prog(1);
    return ok && n == (int)want.size();
}

static bool import_menus(const fs::path &p) {
    step("Installing the HD menus, icons, memos and HUD");
    Source s;
    if (!open_source(p, s)) { out("@WARN HD menus: cannot read %s", u8(p.wstring()).c_str()); return false; }
    std::vector<std::wstring> want;
    for (auto &e : s.entries) if (lower(fs::path(e).extension().wstring()) == L".tpf") want.push_back(e);
    if (want.empty()) { out("@WARN That download has no .tpf file. Is it An4rchy's HD Menus And HUD?"); return false; }
    std::map<std::wstring, fs::path> files;
    fs::path stage;
    bool ok = materialise(s, want, files, stage, 0.0, 0.9);
    int n = 0;
    for (auto &e : want)
        if (fs::exists(files[e]) && place(files[e], g_game / L"remaster" / L"textures" / base_name(e), s.archive)) n++;
    std::error_code ec;
    if (!stage.empty()) fs::remove_all(stage, ec);
    save_created();
    out("@MSG %d texture package(s) installed", n);
    prog(1);
    return ok && n == (int)want.size();
}

static bool import_arabic(const fs::path &p) {
    step("Installing the Arabic translation");
    Source s;
    if (!open_source(p, s)) { out("@WARN Arabic: cannot read %s", u8(p.wstring()).c_str()); return false; }
    // the folder that holds message_common_eu.bin
    std::wstring prefix;
    bool found = false;
    for (auto &e : s.entries) {
        if (lower(base_name(e)) == L"message_common_eu.bin") {
            prefix = e.substr(0, e.size() - base_name(e).size());
            found = true;
            break;
        }
    }
    if (!found) { out("@WARN That download has no data\\message_common_eu.bin. Is it the Eternal Dream Arabic translation?"); return false; }
    std::vector<std::wstring> want;
    for (auto &e : s.entries)
        if (e.size() > prefix.size() && _wcsnicmp(e.c_str(), prefix.c_str(), prefix.size()) == 0 && e.find(L'\\', prefix.size()) == std::wstring::npos)
            want.push_back(e);
    std::map<std::wstring, fs::path> files;
    fs::path stage;
    bool ok = materialise(s, want, files, stage, 0.0, 0.9);
    int n = 0;
    for (auto &e : want)
        if (fs::exists(files[e]) && place(files[e], g_game / L"languages" / L"arabic" / L"data" / base_name(e), s.archive)) n++;
    std::error_code ec;
    if (!stage.empty()) fs::remove_all(stage, ec);
    save_created();
    out("@MSG %d translation files installed (choose Options > General > Language > Arabic in game)", n);
    prog(1);
    return ok && n == (int)want.size();
}

struct PackLine { std::string id; std::wstring src; };

static bool read_pack_list(std::vector<PackLine> &lines) {
    std::ifstream f(g_tools / L"hd_textures.txt");
    if (!f) return false;
    std::string l;
    while (std::getline(f, l)) {
        while (!l.empty() && (l.back() == '\r' || l.back() == '\n')) l.pop_back();
        if (l.empty() || l[0] == '#') continue;
        size_t hash = l.find('#');
        if (hash == std::string::npos) continue;
        std::string src = l.substr(hash + 1);
        while (!src.empty() && src[0] == ' ') src.erase(0, 1);
        std::string ext = src.size() > 4 ? src.substr(src.size() - 4) : "";
        if (ext != ".dds" && ext != ".png") continue;   // "AI x8 ..." lines are built by build_textures
        lines.push_back({l.substr(0, 16), wide(src)});
    }
    return !lines.empty();
}

static bool import_pack(const fs::path &p) {
    step("Installing the PS2 4K texture pack");
    std::vector<PackLine> lines;
    if (!read_pack_list(lines)) { out("@WARN sh4r_tools\\hd_textures.txt is missing"); return false; }
    out("@MSG Reading the pack (this can take a minute)...");
    fs::path src = p;
    {
        std::error_code ec;
        std::wstring ext = lower(src.extension().wstring());
        bool arch = fs::is_regular_file(src, ec) && (ext == L".zip" || ext == L".7z" || ext == L".rar");
        if (!arch) {
            if (fs::is_regular_file(src, ec)) src = src.parent_path();
            std::wstring leaf = lower(src.filename().wstring());
            if (leaf == L"map" || leaf == L"menu") src = src.parent_path();   // a file picked in a sub-folder
        }
    }
    Source s;
    if (!open_source(src, s)) { out("@WARN 4K pack: cannot read %s", u8(p.wstring()).c_str()); return false; }
    // index entries by lower-case path suffix: "<name>" and "<subdir>\<name>"
    std::unordered_map<std::wstring, size_t> idx;
    for (size_t i = 0; i < s.entries.size(); i++) {
        std::wstring e = lower(s.entries[i]);
        size_t a = e.find_last_of(L'\\');
        std::wstring name = a == std::wstring::npos ? e : e.substr(a + 1);
        idx.emplace(name, i);
        if (a != std::wstring::npos) {
            size_t b = e.find_last_of(L'\\', a - 1);
            idx[b == std::wstring::npos ? e : e.substr(b + 1)] = i;
        }
    }
    std::vector<std::wstring> want;
    std::vector<std::pair<std::string, std::wstring>> plan;   // id -> entry
    std::set<std::wstring> seen;
    uint64_t total = 0;
    int missing = 0;
    for (auto &pl : lines) {
        auto it = idx.find(lower(pl.src));
        if (it == idx.end()) { missing++; continue; }
        const std::wstring &e = s.entries[it->second];
        plan.push_back({pl.id, e});
        if (seen.insert(e).second) { want.push_back(e); total += s.sizes[it->second]; }
    }
    if (plan.size() < lines.size() / 2) {
        out("@WARN That download doesn't match the PS2 4K texture pack (%zu of %zu textures found).", plan.size(), lines.size());
        return false;
    }
    bool same_volume = !s.archive && lower(fs::absolute(s.path).root_name().wstring()) == lower(fs::absolute(g_game).root_name().wstring());
    // folder on the same drive: hard links, no extra space
    if (!free_space_ok(same_volume ? 0 : total)) {
        out("@WARN Not enough disk space for the texture pack (%llu MB needed).", (unsigned long long)(total >> 20));
        return false;
    }
    std::map<std::wstring, fs::path> files;
    fs::path stage;
    bool ok = materialise(s, want, files, stage, 0.0, 0.85);
    int n = 0;
    std::map<std::wstring, fs::path> placed;   // entry -> first destination (later ids hard-link to it)
    for (size_t k = 0; k < plan.size(); k++) {
        auto &[id, e] = plan[k];
        fs::path dst = g_game / L"remaster" / L"textures" / (wide(id) + fs::path(e).extension().wstring());
        auto pit = placed.find(e);
        bool good;
        if (pit != placed.end()) good = place(pit->second, dst, false);
        else {
            // the last user of an extracted file may move it; earlier ones are linked/copied from the destination
            good = fs::exists(files[e]) && place(files[e], dst, s.archive);
            if (good) placed[e] = dst;
        }
        if (good) n++;
        if ((k & 31) == 0) prog(0.85 + 0.15 * k / plan.size());
    }
    std::error_code ec;
    if (!stage.empty()) fs::remove_all(stage, ec);
    save_created();
    out("@MSG %d textures installed%s", n, missing ? " (some textures of the list are not in this pack version)" : "");
    prog(1);
    return ok && n == (int)plan.size();
}

static void install_texture_list() {
    // Runtime colour/alpha multipliers for the pack + the AI-built map sheets. Ours: replace an older copy of ours,
    // never a list the player wrote.
    fs::path dst = g_game / L"remaster" / L"textures" / L"hd_textures.txt";
    std::vector<uint8_t> src, cur;
    if (!read_file(g_tools / L"hd_textures.txt", src)) return;
    if (read_file(dst, cur)) {
        static const char kHead[] = "# HD texture pack";
        if (cur.size() < sizeof(kHead) - 1 || memcmp(cur.data(), kHead, sizeof(kHead) - 1) != 0) return;
        if (cur == src) return;
    }
    write_file(dst, src.data(), src.size());
}

// ---------------------------------------------------------------------------------------------------------------

int wmain(int argc, wchar_t **argv) {
    SetConsoleOutputCP(CP_UTF8);
    fs::path fmv, menus, pack, arabic;
    std::wstring only = L"font,maps,signs,mods";
    bool cpu = false;
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        auto next = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
        if (a == L"--game") g_game = next();
        else if (a == L"--fmv") fmv = next();
        else if (a == L"--menus") menus = next();
        else if (a == L"--pack") pack = next();
        else if (a == L"--arabic") arabic = next();
        else if (a == L"--only") only = next();
        else if (a == L"--cpu") cpu = true;
    }
    if (g_game.empty()) {
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        g_game = fs::path(self).parent_path();
    }
    g_tools = g_game / L"sh4r_tools";
    if (!fs::exists(g_game / L"data" / L"fontdata_kr.bin")) { out("@WARN %s is not a Silent Hill 4 folder", u8(g_game.wstring()).c_str()); out("@DONE fail"); return 2; }
    auto want = [&](const wchar_t *k) { return only.find(k) != std::wstring::npos; };
    bool do_font = want(L"font"), do_maps = want(L"maps"), do_signs = want(L"signs"), do_mods = want(L"mods");
    g_steps = (do_font ? 1 : 0) + (do_maps ? 1 : 0) + (do_signs ? 1 : 0) +
              (do_mods ? (!fmv.empty()) + (!menus.empty()) + (!pack.empty()) + (!arabic.empty()) : 0);
    load_created();
    bool all_ok = true;

    // mods first: the HD font also covers the Arabic glyphs when the translation is installed
    if (do_mods) {
        if (!arabic.empty()) all_ok &= import_arabic(arabic);
        if (!fmv.empty()) all_ok &= import_fmv(fmv);
        if (!menus.empty()) all_ok &= import_menus(menus);
        if (!pack.empty()) all_ok &= import_pack(pack);
        install_texture_list();
        save_created();
    }

    if (do_font || do_maps || do_signs) {
        int gpu_count = 0;
        if (!cpu) {
            ncnn::create_gpu_instance();
            gpu_count = ncnn::get_gpu_count();
        }
        out("@MSG Upscaling on %s", gpu_count > 0 ? ncnn::get_gpu_info(ncnn::get_default_gpu_index()).device_name() : "the CPU (no Vulkan GPU found; this is slower)");
        {
            Upscaler general, anime;
            fs::path models = g_tools / L"models";
            bool g_ok = general.load(models, "realesr-general-x4v3", gpu_count > 0);
            bool a_ok = anime.load(models, "realesrgan-x4plus-anime", gpu_count > 0);
            if (!g_ok || !a_ok) { out("@WARN Upscaling models are missing from sh4r_tools\\models"); all_ok = false; }
            else {
                if (do_font) all_ok &= build_font(general);
                save_created();
                if (do_signs) all_ok &= build_textures(anime, general, false);
                if (do_maps) all_ok &= build_textures(anime, general, true);
            }
        }
        if (!cpu) ncnn::destroy_gpu_instance();
    }
    save_created();
    out("@DONE %s", all_ok ? "ok" : "fail");
    return all_ok ? 0 : 1;
}
