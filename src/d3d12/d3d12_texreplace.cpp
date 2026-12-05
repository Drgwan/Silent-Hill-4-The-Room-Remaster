// HD texture replacement (and dev texture dump).
//
// Every 2D game texture gets a 64-bit content id when its top mip level is uploaded (FNV-1a over the
// converted pixel rows + size + format). If <game>\remaster\textures\<id>.png exists, that image is
// drawn instead of the game's texture - at any resolution, because the game samples with normalised
// UVs. Nothing in the game files changes; deleting the folder restores the original look.
//
// Dev: SH4_TEX_DUMP=1 writes every distinct texture of at least 64x64 to <game>\remaster\texture_dump\
// as <id>.png (DXT decoded), so artists can find a screen's textures, repaint them at higher resolution
// and drop them into remaster\textures\ with the same name.
#include "d3d12_backend.h"
#include "../runtime/rt.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <D3D12MemAlloc.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <array>

#include <cstdio>
#include <cstring>
#include <cctype>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#define MINIZ_NO_STDIO
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "../../tools/deps/miniz/miniz.h"

using Microsoft::WRL::ComPtr;

namespace {

struct HdTex {
    ID3D12Resource *res = nullptr;
    D3D12MA::Allocation *alloc = nullptr;
    int srv = -1;
    bool failed = false;
    std::array<float, 4> scale{1.0f, 1.0f, 1.0f, 1.0f};
    int users = 0;   // game textures drawing it; freed (VRAM) when the last one is released
};


std::unordered_set<uint64_t> g_available;   // ids with a replacement PNG / DDS on disk
struct DdsFile { std::string path; };
std::unordered_map<uint64_t, DdsFile> g_dds;   // ids with a .dds replacement
// remaster\textures\hd_textures.txt: "<id> <r> <g> <b> <a>" multipliers per replacement. Textures converted from
// the PS2 version need a = 2 (PS2 alpha runs 0..128) and, where the PC art was graded differently, an RGB gain.
std::unordered_map<uint64_t, std::array<float, 4>> g_scale;
uint32_t g_max_dim = 4096;                     // DDS: largest mip used (setting: HD texture size)
std::unordered_map<uint64_t, HdTex> g_loaded;
std::unordered_set<uint64_t> g_dumped;
bool g_scanned = false;
int g_dump = -1;
std::string g_dir_textures, g_dir_dump;

uint64_t fnv1a(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = static_cast<const uint8_t *>(p);
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001B3ull; }
    return h;
}

// ---- TexMod packages ------------------------------------------------------------------------------
// TexMod (and uMod) name a texture by the CRC-32 of its top level as the game created it (standard
// polynomial, no final inversion). A .tpf is a zip, ZipCrypto-encrypted with TexMod's fixed password and
// then XORed with 0x3FA43FA4; texmod.def inside lists "0xCRC|file". Packages in remaster\textures\ (and
// loose 0xCRC.png/.jpg files) load directly - TexMod itself is not needed.
constexpr uint64_t kTexModTag = 0x5445584D00000000ull;   // 'TEXM' | crc: keeps TexMod ids apart from ours
std::unordered_map<uint32_t, std::vector<uint8_t>> g_texmod;   // crc -> encoded image (png/jpg/bmp/dds via WIC)
std::unordered_map<uint32_t, std::string> g_texmod_files;      // crc -> loose file path

uint32_t crc32_texmod(const uint8_t *rows, uint32_t row_pitch, uint32_t nrows, uint32_t row_bytes) {
    static uint32_t tab[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : c >> 1; tab[i] = c; }
        init = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t r = 0; r < nrows; r++) {
        const uint8_t *p = rows + static_cast<size_t>(r) * row_pitch;
        for (uint32_t i = 0; i < row_bytes; i++) crc = (crc >> 8) ^ tab[(crc ^ p[i]) & 0xFFu];
    }
    return crc;
}

struct ZipCrypto {
    uint32_t k0 = 0x12345678u, k1 = 0x23456789u, k2 = 0x34567890u;
    static uint32_t crc_byte(uint32_t c, uint8_t b) {
        c ^= b;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
        return c;
    }
    void update(uint8_t b) {
        k0 = crc_byte(k0, b);
        k1 = (k1 + (k0 & 0xFFu)) * 134775813u + 1u;
        k2 = crc_byte(k2, static_cast<uint8_t>(k1 >> 24));
    }
    uint8_t decrypt(uint8_t c) {
        uint16_t t = static_cast<uint16_t>(k2 | 2u);
        uint8_t p = static_cast<uint8_t>(c ^ static_cast<uint8_t>((t * (t ^ 1u)) >> 8));
        update(p);
        return p;
    }
};

void load_tpf(const std::string &path) {
    FILE *fp = fopen(path.c_str(), "rb");
    if (!fp) return;
    std::vector<uint8_t> b;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz > 0) { b.resize(static_cast<size_t>(sz)); if (fread(b.data(), 1, b.size(), fp) != b.size()) b.clear(); }
    fclose(fp);
    if (b.size() < 30) return;
    for (size_t i = 0; i + 4 <= b.size(); i += 4) { uint32_t v; memcpy(&v, &b[i], 4); v ^= 0x3FA43FA4u; memcpy(&b[i], &v, 4); }
    for (size_t i = b.size() / 4 * 4; i < b.size(); i++) b[i] ^= 0xA4u;
    static const uint8_t kPw[] = {0x73, 0x2A, 0x63, 0x7D, 0x5F, 0x0A, 0xA6, 0xBD, 0x7D, 0x65, 0x7E, 0x67, 0x61, 0x2A,
                                  0x7F, 0x7F, 0x74, 0x61, 0x67, 0x5B, 0x60, 0x70, 0x45, 0x74, 0x5C, 0x22, 0x74, 0x5D,
                                  0x6E, 0x6A, 0x73, 0x41, 0x77, 0x6E, 0x46, 0x47, 0x77, 0x49, 0x0C, 0x4B, 0x46, 0x6F};
    auto u16 = [&](size_t o) { return static_cast<uint32_t>(b[o] | (b[o + 1] << 8)); };
    auto u32 = [&](size_t o) { return static_cast<uint32_t>(b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<uint32_t>(b[o + 3]) << 24)); };
    std::unordered_map<std::string, std::vector<uint8_t>> files;
    size_t o = 0;
    while (o + 30 <= b.size() && u32(o) == 0x04034B50u) {   // local file headers
        uint32_t flags = u16(o + 6), method = u16(o + 8), csize = u32(o + 18), usize = u32(o + 22);
        uint32_t nlen = u16(o + 26), xlen = u16(o + 28);
        size_t data = o + 30 + nlen + xlen;
        if (data + csize > b.size() || csize == 0u) break;
        std::string name(reinterpret_cast<const char *>(&b[o + 30]), nlen);
        std::vector<uint8_t> enc(b.begin() + static_cast<long>(data), b.begin() + static_cast<long>(data + csize));
        if (flags & 1u) {   // ZipCrypto: 12-byte header, then the data
            ZipCrypto zc;
            for (uint8_t ch : kPw) zc.update(ch);
            for (auto &ch : enc) ch = zc.decrypt(ch);
            enc.erase(enc.begin(), enc.begin() + std::min<size_t>(12, enc.size()));
        }
        std::vector<uint8_t> out;
        if (method == 0) out = std::move(enc);
        else if (method == 8) {
            out.resize(usize);
            size_t n = tinfl_decompress_mem_to_mem(out.data(), out.size(), enc.data(), enc.size(), 0);
            if (n == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) out.clear(); else out.resize(n);
        }
        for (auto &ch : name) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        if (!out.empty()) files[name] = std::move(out);
        o = data + csize;
        if (flags & 8u) {   // data descriptor after the data (sizes were still in the local header)
            if (o + 4 <= b.size() && u32(o) == 0x08074B50u) o += 16; else o += 12;
        }
    }
    auto def = files.find("texmod.def");
    int n = 0;
    if (def != files.end()) {
        std::string s(def->second.begin(), def->second.end());
        size_t p = 0;
        while (p < s.size()) {
            size_t e = s.find_first_of("\r\n", p);
            if (e == std::string::npos) e = s.size();
            std::string ln = s.substr(p, e - p);
            p = e + 1;
            size_t bar = ln.find('|');
            if (bar == std::string::npos) continue;
            unsigned long crc = strtoul(ln.substr(0, bar).c_str(), nullptr, 16);
            std::string file = ln.substr(bar + 1);
            size_t slash = file.find_last_of("\\/");
            if (slash != std::string::npos) file = file.substr(slash + 1);
            for (auto &ch : file) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
            auto it = files.find(file);
            if (it == files.end()) continue;
            if (!g_texmod.count(static_cast<uint32_t>(crc))) { g_texmod[static_cast<uint32_t>(crc)] = it->second; n++; }
        }
    }
    rt_log("HD textures: TexMod package %s: %d texture(s)", path.c_str(), n);
}

void scan_once(void) {
    if (g_scanned) return;
    g_scanned = true;
    char p[512];
    rt_path("remaster\\textures\\", p, sizeof(p));
    g_dir_textures = p;
    rt_path("remaster\\texture_dump\\", p, sizeof(p));
    g_dir_dump = p;
    const char *d = getenv("SH4_TEX_DUMP");
    g_dump = (d && *d && *d != '0') ? 1 : 0;
    if (g_dump) {
        rt_path("remaster", p, sizeof(p));
        CreateDirectoryA(p, nullptr);
        CreateDirectoryA(g_dir_dump.c_str(), nullptr);
    }

    if (getenv("SH4_HD_TEX_OFF")) { rt_log("HD textures: off (SH4_HD_TEX_OFF)"); return; }   // dev: A/B
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((g_dir_textures + "*.png").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            uint64_t id = 0;
            if (sscanf(fd.cFileName, "%16llx", reinterpret_cast<unsigned long long *>(&id)) == 1) g_available.insert(id);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    // <id>.dds: block-compressed (BC1-BC7) or 32-bit, with mips, uploaded as is (no decode).
    h = FindFirstFileA((g_dir_textures + "*.dds").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            uint64_t id = 0;
            if (strlen(fd.cFileName) >= 20 && sscanf(fd.cFileName, "%16llx", reinterpret_cast<unsigned long long *>(&id)) == 1) {
                g_available.insert(id);
                g_dds[id] = {g_dir_textures + fd.cFileName};
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (FILE *mf = fopen((g_dir_textures + "hd_textures.txt").c_str(), "r")) {
        char line[256];
        while (fgets(line, sizeof(line), mf)) {
            unsigned long long id = 0;
            std::array<float, 4> v{1.0f, 1.0f, 1.0f, 1.0f};
            if (sscanf(line, "%16llx %f %f %f %f", &id, &v[0], &v[1], &v[2], &v[3]) == 5) g_scale[id] = v;
        }
        fclose(mf);
    }
    if (const char *m = getenv("SH4_HD_TEX_MAX")) g_max_dim = static_cast<uint32_t>(atoi(m));
    else if (g_sh3_config.hd_texture_max > 0) g_max_dim = static_cast<uint32_t>(g_sh3_config.hd_texture_max);
    // TexMod packages (*.tpf) and loose TexMod-named files (0x1234ABCD.png / .jpg / .bmp / .dds).
    h = FindFirstFileA((g_dir_textures + "*.tpf").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do load_tpf(g_dir_textures + fd.cFileName); while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    h = FindFirstFileA((g_dir_textures + "0x*.*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            unsigned int crc = 0;
            if (strlen(fd.cFileName) >= 10 && sscanf(fd.cFileName + 2, "%8x", &crc) == 1)
                g_texmod_files[crc] = g_dir_textures + fd.cFileName;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    rt_log("HD textures: %u replacement(s) in %s%s", static_cast<unsigned>(g_available.size() + g_texmod.size() + g_texmod_files.size()), g_dir_textures.c_str(),
           g_dump ? " (dumping textures)" : "");
}

// ---- DXT decode (for the dump only) ------------------------------------------------------------
void rgb565(uint16_t c, uint8_t *o) {
    o[0] = static_cast<uint8_t>(((c >> 11) & 31) * 255 / 31);
    o[1] = static_cast<uint8_t>(((c >> 5) & 63) * 255 / 63);
    o[2] = static_cast<uint8_t>((c & 31) * 255 / 31);
}
void decode_color_block(const uint8_t *b, uint8_t out[16][4], bool dxt1) {
    uint16_t c0 = static_cast<uint16_t>(b[0] | (b[1] << 8)), c1 = static_cast<uint16_t>(b[2] | (b[3] << 8));
    uint8_t pal[4][4];
    rgb565(c0, pal[0]); rgb565(c1, pal[1]);
    pal[0][3] = pal[1][3] = 255;
    if (!dxt1 || c0 > c1) {
        for (int k = 0; k < 3; k++) {
            pal[2][k] = static_cast<uint8_t>((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = static_cast<uint8_t>((pal[0][k] + 2 * pal[1][k]) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; k++) { pal[2][k] = static_cast<uint8_t>((pal[0][k] + pal[1][k]) / 2); pal[3][k] = 0; }
        pal[2][3] = 255; pal[3][3] = 0;
    }
    uint32_t idx = static_cast<uint32_t>(b[4] | (b[5] << 8) | (b[6] << 16) | (b[7] << 24));
    for (int i = 0; i < 16; i++) memcpy(out[i], pal[(idx >> (2 * i)) & 3], 4);
}
void decode_dxt(DXGI_FORMAT f, const uint8_t *src, uint32_t row_pitch, uint32_t w, uint32_t h, std::vector<uint8_t> &rgba) {
    rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    size_t bsz = (f == DXGI_FORMAT_BC1_UNORM) ? 8 : 16;
    for (uint32_t by = 0; by < bh; by++) {
        for (uint32_t bx = 0; bx < bw; bx++) {
            const uint8_t *blk = src + by * row_pitch + bx * bsz;
            uint8_t px[16][4];
            if (f == DXGI_FORMAT_BC1_UNORM) {
                decode_color_block(blk, px, true);
            } else {
                decode_color_block(blk + 8, px, false);
                if (f == DXGI_FORMAT_BC2_UNORM) {
                    for (int i = 0; i < 16; i++) px[i][3] = static_cast<uint8_t>(((blk[i / 2] >> (4 * (i & 1))) & 15) * 17);
                } else {   // BC3 alpha
                    uint8_t a[8]; a[0] = blk[0]; a[1] = blk[1];
                    if (a[0] > a[1]) for (int k = 1; k < 7; k++) a[k + 1] = static_cast<uint8_t>(((7 - k) * a[0] + k * a[1]) / 7);
                    else { for (int k = 1; k < 5; k++) a[k + 1] = static_cast<uint8_t>(((5 - k) * a[0] + k * a[1]) / 5); a[6] = 0; a[7] = 255; }
                    uint64_t bits = 0;
                    for (int k = 0; k < 6; k++) bits |= static_cast<uint64_t>(blk[2 + k]) << (8 * k);
                    for (int i = 0; i < 16; i++) px[i][3] = a[(bits >> (3 * i)) & 7];
                }
            }
            for (int i = 0; i < 16; i++) {
                uint32_t x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                if (x < w && y < h) memcpy(&rgba[(static_cast<size_t>(y) * w + x) * 4], px[i], 4);
            }
        }
    }
}

bool write_png(const std::string &path, const uint8_t *rgba, uint32_t w, uint32_t h) {
    std::wstring wp(path.begin(), path.end());
    HRESULT hc = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool inited = SUCCEEDED(hc);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> fac;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) &&
            SUCCEEDED(fac->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(wp.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
            SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->SetSize(w, h))) {
            WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;   // the PNG encoder takes BGRA
            frame->SetPixelFormat(&pf);
            std::vector<uint8_t> bgra(rgba, rgba + static_cast<size_t>(w) * h * 4);
            for (size_t i = 0; i < bgra.size(); i += 4) std::swap(bgra[i], bgra[i + 2]);
            if (pf == GUID_WICPixelFormat32bppBGRA &&
                SUCCEEDED(frame->WritePixels(h, w * 4, w * h * 4, bgra.data())) &&
                SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit())) ok = true;
        }
    }
    if (inited) CoUninitialize();
    if (!ok) { DeleteFileA(path.c_str()); rt_log("HD textures: could not write %s", path.c_str()); }
    return ok;
}

void dump(uint64_t id, DXGI_FORMAT f, const uint8_t *data, uint32_t row_pitch, uint32_t w, uint32_t h) {
    if (w < 16 || h < 16 || g_dumped.count(id) || g_dumped.size() > 40000) return;   // 16+: small decals/signs too
    g_dumped.insert(id);
    std::vector<uint8_t> rgba;
    if (f == DXGI_FORMAT_BC1_UNORM || f == DXGI_FORMAT_BC2_UNORM || f == DXGI_FORMAT_BC3_UNORM) {
        decode_dxt(f, data, row_pitch, w, h, rgba);
    } else if (f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM) {
        rgba.resize(static_cast<size_t>(w) * h * 4);
        for (uint32_t y = 0; y < h; y++) {
            const uint8_t *s = data + static_cast<size_t>(y) * row_pitch;
            uint8_t *d = &rgba[static_cast<size_t>(y) * w * 4];
            for (uint32_t x = 0; x < w; x++) {
                bool bgra = (f == DXGI_FORMAT_B8G8R8A8_UNORM);
                d[4 * x + 0] = s[4 * x + (bgra ? 2 : 0)];
                d[4 * x + 1] = s[4 * x + 1];
                d[4 * x + 2] = s[4 * x + (bgra ? 0 : 2)];
                d[4 * x + 3] = s[4 * x + 3];
            }
        }
    } else {
        return;
    }
    char name[64];
    snprintf(name, sizeof(name), "%016llx.png", static_cast<unsigned long long>(id));
    write_png(g_dir_dump + name, rgba.data(), w, h);
}

// Decode an image (any WIC format: png, jpg, bmp, dds...) from a file, or from memory when mem is set.
bool load_png_rgba(const std::string &path, std::vector<uint8_t> &px, UINT &w, UINT &h,
                   const std::vector<uint8_t> *mem = nullptr) {
    std::wstring wp(path.begin(), path.end());
    HRESULT hc = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool inited = SUCCEEDED(hc);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> fac;
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> fr;
        ComPtr<IWICFormatConverter> conv;
        ComPtr<IWICStream> stream;
        bool opened = false;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) {
            if (mem) {
                opened = SUCCEEDED(fac->CreateStream(&stream)) &&
                         SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE *>(mem->data()), static_cast<DWORD>(mem->size()))) &&
                         SUCCEEDED(fac->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec));
            } else {
                opened = SUCCEEDED(fac->CreateDecoderFromFilename(wp.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec));
            }
        }
        if (opened &&
            SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(fr->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 8192 && h <= 8192 &&
            SUCCEEDED(fac->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(fr.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                       WICBitmapPaletteTypeCustom))) {
            px.resize(static_cast<size_t>(w) * h * 4);
            ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(px.size()), px.data()));
        }
    }
    if (inited) CoUninitialize();
    return ok;
}

// ---- DDS replacements ----------------------------------------------------------------------------
uint32_t dds_block_bytes(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC1_UNORM_SRGB: case DXGI_FORMAT_BC4_UNORM: case DXGI_FORMAT_BC4_SNORM: return 8;
    case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC5_UNORM: case DXGI_FORMAT_BC5_SNORM: case DXGI_FORMAT_BC6H_UF16: case DXGI_FORMAT_BC6H_SF16:
    case DXGI_FORMAT_BC7_UNORM: case DXGI_FORMAT_BC7_UNORM_SRGB: return 16;
    default: return 0;
    }
}

// Reads a DDS (DX10 header or legacy DXT1/3/5 / 32-bit), skips mips above g_max_dim and uploads the rest.
bool load_dds(const std::string &path, HdTex &t, UINT &out_w, UINT &out_h) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> file;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 148 && size < (512L << 20)) {
        file.resize(static_cast<size_t>(size));
        if (fread(file.data(), 1, file.size(), f) != file.size()) file.clear();
    }
    fclose(f);
    if (file.size() < 148 || memcmp(file.data(), "DDS ", 4) != 0) return false;
    auto u32 = [&](size_t o) { uint32_t v; memcpy(&v, file.data() + o, 4); return v; };
    uint32_t h = u32(12), w = u32(16), mips = std::max(1u, u32(28));
    const uint32_t pf_flags = u32(80), fourcc = u32(84), bits = u32(88), rmask = u32(92);
    size_t off = 128;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    if (fourcc == 0x30315844u) { fmt = static_cast<DXGI_FORMAT>(u32(128)); off = 148; }   // 'DX10'
    else if (fourcc == 0x31545844u) fmt = DXGI_FORMAT_BC1_UNORM;                          // 'DXT1'
    else if (fourcc == 0x33545844u) fmt = DXGI_FORMAT_BC2_UNORM;
    else if (fourcc == 0x35545844u) fmt = DXGI_FORMAT_BC3_UNORM;
    else if ((pf_flags & 0x40u) && bits == 32) fmt = rmask == 0xFFu ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
    const uint32_t bb = dds_block_bytes(fmt);
    if (!bb && fmt != DXGI_FORMAT_R8G8B8A8_UNORM && fmt != DXGI_FORMAT_B8G8R8A8_UNORM) return false;
    if (w == 0 || h == 0 || w > 16384 || h > 16384) return false;
    auto level_bytes = [&](uint32_t lw, uint32_t lh, uint32_t *rows, uint32_t *row_bytes) {
        if (bb) { *rows = std::max(1u, (lh + 3) / 4); *row_bytes = std::max(1u, (lw + 3) / 4) * bb; }
        else { *rows = lh; *row_bytes = lw * 4; }
        return static_cast<size_t>(*rows) * *row_bytes;
    };
    // skip mips larger than the size setting
    while (mips > 1 && std::max(w, h) > g_max_dim) {
        uint32_t r, rb;
        off += level_bytes(w, h, &r, &rb);
        w = std::max(1u, w / 2); h = std::max(1u, h / 2); mips--;
    }
    if (bb) {   // BC textures need a 4-aligned top level; drop mips below 4x4 that D3D12 would reject
        if ((w & 3) || (h & 3)) return false;
        uint32_t keep = 1, lw = w, lh = h;
        while (keep < mips && (lw / 2) >= 4 && (lh / 2) >= 4) { lw /= 2; lh /= 2; keep++; }
        mips = keep;
    }
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = w; rd.Height = h; rd.DepthOrArraySize = 1; rd.MipLevels = static_cast<UINT16>(mips);
    rd.Format = fmt;
    rd.SampleDesc.Count = 1;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fps(mips);
    std::vector<UINT> nrows(mips);
    std::vector<UINT64> rowsz(mips);
    UINT64 total = 0;
    g_dx.device->GetCopyableFootprints(&rd, 0, mips, 0, fps.data(), nrows.data(), rowsz.data(), &total);
    {   // the file must hold every level we upload
        size_t need = off;
        uint32_t lw = w, lh = h;
        for (uint32_t m = 0; m < mips; m++) { uint32_t r, rb; need += level_bytes(lw, lh, &r, &rb); lw = std::max(1u, lw / 2); lh = std::max(1u, lh / 2); }
        if (need > file.size()) return false;
    }
    D3D12MA::ALLOCATION_DESC ad{};
    ad.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    if (FAILED(g_dx.allocator->CreateResource(&ad, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, &t.alloc, IID_PPV_ARGS(&t.res)))) return false;
    D3D12_RESOURCE_DESC ud{};
    ud.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    ud.Width = total; ud.Height = 1; ud.DepthOrArraySize = 1; ud.MipLevels = 1;
    ud.SampleDesc.Count = 1; ud.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12MA::ALLOCATION_DESC uad{};
    uad.HeapType = D3D12_HEAP_TYPE_UPLOAD;
    ID3D12Resource *up = nullptr;
    D3D12MA::Allocation *upa = nullptr;
    if (FAILED(g_dx.allocator->CreateResource(&uad, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, &upa, IID_PPV_ARGS(&up)))) {
        t.res->Release(); t.alloc->Release(); t.res = nullptr; t.alloc = nullptr;
        return false;
    }
    uint8_t *m = nullptr;
    if (SUCCEEDED(up->Map(0, nullptr, reinterpret_cast<void **>(&m)))) {
        size_t src = off;
        uint32_t lw = w, lh = h;
        for (uint32_t lv = 0; lv < mips; lv++) {
            uint32_t r, rb;
            level_bytes(lw, lh, &r, &rb);
            for (uint32_t y = 0; y < r; y++)
                memcpy(m + fps[lv].Offset + static_cast<size_t>(y) * fps[lv].Footprint.RowPitch, file.data() + src + static_cast<size_t>(y) * rb, rb);
            src += static_cast<size_t>(r) * rb;
            lw = std::max(1u, lw / 2); lh = std::max(1u, lh / 2);
        }
        up->Unmap(0, nullptr);
    }
    for (uint32_t lv = 0; lv < mips; lv++) {
        D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
        dst.pResource = t.res; dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; dst.SubresourceIndex = lv;
        src.pResource = up; src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; src.PlacedFootprint = fps[lv];
        g_dx.cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }
    D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_COPY_DEST;
    dx_transition(t.res, &st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    dx_defer_release({up, upa, -1, -1, -1});
    t.srv = dx_alloc_srv_cpu_slot();
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = fmt;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = mips;
    g_dx.device->CreateShaderResourceView(t.res, &sd, dx_srv_cpu(t.srv));
    out_w = w; out_h = h;
    return true;
}

void hd_release(uint64_t id) {
    auto it = g_loaded.find(id);
    if (it == g_loaded.end() || it->second.failed) return;
    if (--it->second.users > 0) return;
    HdTex &h = it->second;
    dx_defer_release({h.res, h.alloc, -1, -1, h.srv});
    g_loaded.erase(it);   // loaded again from disk when a room uses it again
}

HdTex *load_hd(uint64_t id) {
    auto it = g_loaded.find(id);
    if (it != g_loaded.end()) return it->second.failed ? nullptr : &it->second;
    HdTex &t = g_loaded[id];
    if (auto d = g_dds.find(id); d != g_dds.end()) {
        UINT w = 0, h = 0;
        const uint64_t t0 = SDL_GetPerformanceCounter();
        if (!load_dds(d->second.path, t, w, h)) {
            t.failed = true;
            rt_log("HD textures: cannot read %s", d->second.path.c_str());
            return nullptr;
        }
        if (auto sc = g_scale.find(id); sc != g_scale.end()) t.scale = sc->second;
        static int logged = 0;
        if (logged++ < 400)
            rt_log("HD textures: using %016llx.dds (%ux%u, x%.2f %.2f %.2f %.2f) in %.1f ms", static_cast<unsigned long long>(id), w, h,
                   t.scale[0], t.scale[1], t.scale[2], t.scale[3],
                   static_cast<double>(SDL_GetPerformanceCounter() - t0) * 1000.0 / static_cast<double>(SDL_GetPerformanceFrequency()));
        return &t;
    }
    char name[64];
    std::vector<uint8_t> px;
    UINT w = 0, h = 0;
    bool ok = false;
    if ((id >> 32) == (kTexModTag >> 32)) {   // TexMod id: package entry or loose 0xCRC file
        const uint32_t crc = static_cast<uint32_t>(id);
        snprintf(name, sizeof(name), "0x%08X (TexMod)", crc);
        auto m = g_texmod.find(crc);
        if (m != g_texmod.end()) ok = load_png_rgba(std::string(), px, w, h, &m->second);
        else if (auto f = g_texmod_files.find(crc); f != g_texmod_files.end()) ok = load_png_rgba(f->second, px, w, h);
    } else {
        snprintf(name, sizeof(name), "%016llx.png", static_cast<unsigned long long>(id));
        ok = load_png_rgba(g_dir_textures + name, px, w, h);
    }
    if (!ok) {
        t.failed = true;
        rt_log("HD textures: cannot read %s", name);
        return nullptr;
    }
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = w; rd.Height = h; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rd.SampleDesc.Count = 1;
    D3D12MA::ALLOCATION_DESC ad{};
    ad.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    if (FAILED(g_dx.allocator->CreateResource(&ad, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, &t.alloc, IID_PPV_ARGS(&t.res)))) {
        t.failed = true;
        return nullptr;
    }
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT nrows = 0;
    UINT64 row_sz = 0, total = 0;
    g_dx.device->GetCopyableFootprints(&rd, 0, 1, 0, &fp, &nrows, &row_sz, &total);
    D3D12_RESOURCE_DESC ud{};
    ud.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    ud.Width = total; ud.Height = 1; ud.DepthOrArraySize = 1; ud.MipLevels = 1;
    ud.SampleDesc.Count = 1; ud.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12MA::ALLOCATION_DESC uad{};
    uad.HeapType = D3D12_HEAP_TYPE_UPLOAD;
    ID3D12Resource *up = nullptr;
    D3D12MA::Allocation *upa = nullptr;
    if (FAILED(g_dx.allocator->CreateResource(&uad, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, &upa, IID_PPV_ARGS(&up)))) {
        t.res->Release(); t.alloc->Release(); t.res = nullptr; t.alloc = nullptr; t.failed = true;
        return nullptr;
    }
    uint8_t *m = nullptr;
    if (SUCCEEDED(up->Map(0, nullptr, reinterpret_cast<void **>(&m)))) {
        for (UINT y = 0; y < h; y++) memcpy(m + fp.Offset + static_cast<size_t>(y) * fp.Footprint.RowPitch, px.data() + static_cast<size_t>(y) * w * 4, w * 4);
        up->Unmap(0, nullptr);
    }
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = t.res; dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; dst.SubresourceIndex = 0;
    src.pResource = up; src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; src.PlacedFootprint = fp;
    g_dx.cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_COPY_DEST;
    dx_transition(t.res, &st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    dx_defer_release({up, upa, -1, -1, -1});   // freed once the GPU has finished this frame
    t.srv = dx_alloc_srv_cpu_slot();
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 1;
    g_dx.device->CreateShaderResourceView(t.res, &sd, dx_srv_cpu(t.srv));
    if (auto sc = g_scale.find(id); sc != g_scale.end()) t.scale = sc->second;
    rt_log("HD textures: using %s (%ux%u)", name, w, h);
    return &t;
}

}  // namespace

// Called by upload_subresource for the top mip of a 2D texture, with the rows exactly as uploaded.
void texrep_on_upload(DxRes *t, DXGI_FORMAT f, const uint8_t *rows, uint32_t row_pitch, uint32_t nrows,
                      uint32_t row_bytes, uint32_t w, uint32_t h, uint32_t d3d_fmt) {
    scan_once();
    static const bool log_crc = getenv("SH4_LOG_TEXCRC") != nullptr;   // dev: TexMod-style ids
    uint32_t tm_crc = 0;
    const bool tm = !g_texmod.empty() || !g_texmod_files.empty();
    if (tm || log_crc) {
        tm_crc = crc32_texmod(rows, row_pitch, nrows, row_bytes);
        if (log_crc) rt_log("TEXCRC %08X %ux%u fmt=%u dxgi=%u", tm_crc, w, h, d3d_fmt, static_cast<unsigned>(f));
        if (tm && (g_texmod.count(tm_crc) || g_texmod_files.count(tm_crc)) && !t->is_rt) {
            if (t->hd_srv >= 0) hd_release(t->tex_hash);
            t->tex_hash = kTexModTag | tm_crc;
            t->hd_srv = -1;
            if (HdTex *hd = load_hd(kTexModTag | tm_crc)) { hd->users++; t->hd_srv = hd->srv; return; }
        }
    }
    static const bool want_ids = getenv("SH4_DRAWTEX_AT") != nullptr;   // dev: ids for the draw log
    if (g_available.empty() && !g_dump && !want_ids) { t->tex_hash = tm ? (kTexModTag | tm_crc) : 0; t->hd_srv = -1; return; }
    if (t->hd_srv >= 0 && t->tex_hash == kHdFontTexHash) hdfont_on_free(t);   // was the glyph sheet, not any more
    if (t->hd_srv >= 0) { hd_release(t->tex_hash); t->hd_srv = -1; }   // re-upload: drop the old reference
    uint64_t id = 0xCBF29CE484222325ull;
    uint32_t hdr[3] = {w, h, d3d_fmt};
    id = fnv1a(id, hdr, sizeof(hdr));
    for (uint32_t r = 0; r < nrows; r++) id = fnv1a(id, rows + static_cast<size_t>(r) * row_pitch, row_bytes);
    t->tex_hash = id;
    t->hd_srv = -1;
    for (int k = 0; k < 4; k++) t->hd_scale[k] = 1.0f;
    if (g_available.count(id)) {
        if (HdTex *hd = load_hd(id)) { hd->users++; t->hd_srv = hd->srv; for (int k = 0; k < 4; k++) t->hd_scale[k] = hd->scale[k]; }
    }
    if (g_dump && !t->is_rt) dump(id, f, rows, row_pitch, w, h);
}

// Called when the game frees a texture: drop its reference to an HD replacement.
void texrep_on_free(DxRes *t) {
    if (!t || t->hd_srv < 0) return;
    if (t->tex_hash == kHdFontTexHash) { hdfont_on_free(t); return; }
    hd_release(t->tex_hash);
    t->hd_srv = -1;
}
