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

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

struct HdTex {
    ID3D12Resource *res = nullptr;
    D3D12MA::Allocation *alloc = nullptr;
    int srv = -1;
    bool failed = false;
};

std::unordered_set<uint64_t> g_available;   // ids with a replacement PNG on disk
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

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((g_dir_textures + "*.png").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            uint64_t id = 0;
            if (sscanf(fd.cFileName, "%16llx", reinterpret_cast<unsigned long long *>(&id)) == 1) g_available.insert(id);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    rt_log("HD textures: %u replacement(s) in %s%s", static_cast<unsigned>(g_available.size()), g_dir_textures.c_str(),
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
    if (w < 64 || h < 64 || g_dumped.count(id) || g_dumped.size() > 6000) return;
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

bool load_png_rgba(const std::string &path, std::vector<uint8_t> &px, UINT &w, UINT &h) {
    std::wstring wp(path.begin(), path.end());
    HRESULT hc = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool inited = SUCCEEDED(hc);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> fac;
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> fr;
        ComPtr<IWICFormatConverter> conv;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) &&
            SUCCEEDED(fac->CreateDecoderFromFilename(wp.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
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

HdTex *load_hd(uint64_t id) {
    auto it = g_loaded.find(id);
    if (it != g_loaded.end()) return it->second.failed ? nullptr : &it->second;
    HdTex &t = g_loaded[id];
    char name[64];
    snprintf(name, sizeof(name), "%016llx.png", static_cast<unsigned long long>(id));
    std::vector<uint8_t> px;
    UINT w = 0, h = 0;
    if (!load_png_rgba(g_dir_textures + name, px, w, h)) {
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
    rt_log("HD textures: using %s (%ux%u)", name, w, h);
    return &t;
}

}  // namespace

// Called by upload_subresource for the top mip of a 2D texture, with the rows exactly as uploaded.
void texrep_on_upload(DxRes *t, DXGI_FORMAT f, const uint8_t *rows, uint32_t row_pitch, uint32_t nrows,
                      uint32_t row_bytes, uint32_t w, uint32_t h, uint32_t d3d_fmt) {
    scan_once();
    static const bool want_ids = getenv("SH4_DRAWTEX_AT") != nullptr;   // dev: ids for the draw log
    if (g_available.empty() && !g_dump && !want_ids) { t->tex_hash = 0; t->hd_srv = -1; return; }
    uint64_t id = 0xCBF29CE484222325ull;
    uint32_t hdr[3] = {w, h, d3d_fmt};
    id = fnv1a(id, hdr, sizeof(hdr));
    for (uint32_t r = 0; r < nrows; r++) id = fnv1a(id, rows + static_cast<size_t>(r) * row_pitch, row_bytes);
    t->tex_hash = id;
    t->hd_srv = -1;
    if (g_available.count(id)) {
        if (HdTex *hd = load_hd(id)) t->hd_srv = hd->srv;
    }
    if (g_dump && !t->is_rt) dump(id, f, rows, row_pitch, w, h);
}
