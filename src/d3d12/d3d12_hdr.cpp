// HDR output (Display -> HDR).
//
// SH4 is an 8-bit SDR game: everything (3D world, film grain, bloom, the game's 2D screens) is drawn into the
// SDR backbuffer and our HD UI is drawn on top by ImGui. With HDR on, the swapchain becomes HDR10 (10-bit PQ,
// BT.2020) and the game keeps drawing into SDR images of the same size; one last pass converts the finished
// SDR frame to HDR10:
//   * everything is shown at "paper white" brightness (the SDR picture, unchanged) - dark rooms stay dark,
//   * only what is bright AND brighter than its surroundings (lamps, fire, lit windows, TV screens) is
//     expanded toward the display's peak brightness (inverse tone mapping),
//   * our HD UI (menus, subtitles, prompts) is never expanded: a copy of the frame taken right before the UI
//     is drawn tells the pass which pixels the UI covered.
// Frame generation gets the HUD-less image converted the same way, in the swapchain's format.
#include "d3d12_backend.h"

#include <dxgi1_6.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {

constexpr DXGI_FORMAT kHdrFmt = DXGI_FORMAT_R10G10B10A2_UNORM;
constexpr DXGI_FORMAT kSdrFmt = DXGI_FORMAT_R8G8B8A8_UNORM;

struct Tex {
    ID3D12Resource *res = nullptr;
    D3D12MA::Allocation *alloc = nullptr;
    int rtv = -1, srv = -1;
    uint32_t w = 0, h = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
};

struct HdrState {
    bool on = false;             // swapchain is HDR10 now
    bool failed = false;         // the driver refused the HDR10 swapchain: don't retry every frame
    ComPtr<ID3D12Resource> real[DX12_FRAMES];   // the swapchain's own buffers (HDR10)
    int real_rtv[DX12_FRAMES];
    HdrState() { for (int &r : real_rtv) r = -1; }
    Tex sdr[DX12_FRAMES];        // what the game and the UI draw into (handed out as g_dx.sc_buffers)
    Tex scene;                   // the frame right before the HD UI (UI mask + highlight source)
    Tex hudless;                 // HDR10 copy of the HUD-less image for frame generation
    ComPtr<ID3D12RootSignature> rs;
    ComPtr<ID3D12PipelineState> pso;
    bool init_failed = false;
    Uint64 last_query = 0;
    bool logged_cs = false;
} g_hdr;

const char *kHlsl = R"(
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut vs_main(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}
Texture2D gFinal : register(t0);   // finished SDR frame (with the HD UI)
Texture2D gScene : register(t1);   // the same frame before the HD UI
SamplerState gSamp : register(s0);
cbuffer P : register(b0) {
    float4 p0;   // x = paper white nits, y = peak nits, z = highlight strength, w = 1: use the UI mask
    float4 p1;   // xy = local-average radius in uv, z = knee (SDR value where expansion starts), w = debug
};
float bright(float3 c) {
    // fire and coloured lamps are bright in one channel; plain luminance would miss them
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    return lerp(l, max(c.r, max(c.g, c.b)), 0.6);
}
float3 pq(float3 nits) {
    float3 y = saturate(nits / 10000.0);
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float3 ym = pow(y, m1);
    return pow((c1 + c2 * ym) / (1.0 + c3 * ym), m2);
}
float4 ps_main(VSOut inp) : SV_Target {
    int2 xy = int2(inp.pos.xy);
    float3 f = gFinal.Load(int3(xy, 0)).rgb;
    float3 s = gScene.Load(int3(xy, 0)).rgb;
    // UI drawn over this pixel: show it at paper white, never expanded
    float3 d = abs(f - s);
    float ui = p0.w > 0.5 ? saturate(max(d.r, max(d.g, d.b)) * 24.0) : 0.0;

    // highlight: bright in absolute terms (above the knee) ...
    float e = bright(s);
    float t = saturate((e - p1.z) / (1.0 - p1.z));
    t = t * sqrt(t);
    // ... and brighter than its surroundings (a lamp in a dark room, not a whole foggy white street)
    float avg = 0.0;
    [unroll] for (int i = 0; i < 8; i++) {
        float a = i * 0.785398;
        float2 o = float2(cos(a), sin(a)) * p1.xy;
        avg += bright(gScene.SampleLevel(gSamp, inp.uv + o, 0).rgb);
        avg += bright(gScene.SampleLevel(gSamp, inp.uv + o * 2.5, 0).rgb);
    }
    avg *= 1.0 / 16.0;
    float rel = saturate((e - avg * 1.15 - 0.04) / 0.25);
    t *= lerp(0.35, 1.0, rel) * p0.z;
    float gain = 1.0 + (max(p0.y / p0.x, 1.0) - 1.0) * saturate(t);
    gain = lerp(gain, 1.0, ui);
    if (p1.w > 0.5) {   // dev: show the expansion (red) and the UI mask (green) over a dim picture
        return float4(pq(float3(saturate(t) * 0.8 + f.r * 0.15, ui * 0.8 + f.g * 0.15, f.b * 0.15) * p0.x), 1.0);
    }
    float3 lin = pow(max(f, 0.0), 2.2) * gain;
    float3 nits = lin * p0.x;
    // BT.709 -> BT.2020 primaries
    const float3x3 m = float3x3(0.6274040, 0.3292820, 0.0433136,
                                0.0690970, 0.9195400, 0.0113612,
                                0.0163916, 0.0880132, 0.8955950);
    nits = mul(m, nits);
    return float4(pq(min(nits, p0.y)), 1.0);
}
)";

bool init_pipeline() {
    if (g_hdr.pso) return true;
    if (g_hdr.init_failed) return false;
    D3D12_DESCRIPTOR_RANGE r{};
    r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    r.NumDescriptors = 2;
    D3D12_ROOT_PARAMETER p[2] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[0].DescriptorTable.NumDescriptorRanges = 1;
    p[0].DescriptorTable.pDescriptorRanges = &r;
    p[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[1].Constants.Num32BitValues = 8;
    p[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC s{};
    s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    s.MaxLOD = D3D12_FLOAT32_MAX;
    s.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC d{};
    d.NumParameters = 2; d.pParameters = p; d.NumStaticSamplers = 1; d.pStaticSamplers = &s;
    ComPtr<ID3DBlob> sig, err, vs, ps;
    if (FAILED(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)) ||
        FAILED(g_dx.device->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&g_hdr.rs)))) {
        rt_log("HDR: root signature failed");
        g_hdr.init_failed = true;
        return false;
    }
    if (FAILED(D3DCompile(kHlsl, strlen(kHlsl), "hdr.hlsl", nullptr, nullptr, "vs_main", "vs_5_0", 0, 0, &vs, &err)) ||
        FAILED(D3DCompile(kHlsl, strlen(kHlsl), "hdr.hlsl", nullptr, nullptr, "ps_main", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &ps, &err))) {
        rt_log("HDR: shader compile failed: %s", err ? static_cast<const char *>(err->GetBufferPointer()) : "");
        g_hdr.init_failed = true;
        return false;
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = g_hdr.rs.Get();
    pd.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pd.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = UINT_MAX;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1;
    pd.RTVFormats[0] = kHdrFmt;
    pd.SampleDesc.Count = 1;
    if (FAILED(g_dx.device->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&g_hdr.pso)))) {
        rt_log("HDR: PSO failed");
        g_hdr.init_failed = true;
        return false;
    }
    rt_log("HDR: output pass ready");
    return true;
}

void free_tex(Tex &t) {
    if (!t.res) return;
    dx_defer_release({t.res, t.alloc, t.rtv, -1, t.srv});
    t = Tex{};
}

bool make_tex(Tex &t, uint32_t w, uint32_t h, DXGI_FORMAT fmt, bool rt, D3D12_RESOURCE_STATES init) {
    if (t.res && t.w == w && t.h == h) return true;
    free_tex(t);
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = w; rd.Height = h; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = fmt;
    rd.SampleDesc.Count = 1;
    rd.Flags = rt ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE;
    D3D12MA::ALLOCATION_DESC ad{};
    ad.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    if (FAILED(g_dx.allocator->CreateResource(&ad, &rd, init, nullptr, &t.alloc, IID_PPV_ARGS(&t.res)))) {
        rt_log("HDR: texture %ux%u alloc failed", w, h);
        t = Tex{};
        return false;
    }
    t.w = w; t.h = h; t.state = init;
    if (rt) {
        t.rtv = dx_alloc_rtv_slot();
        g_dx.device->CreateRenderTargetView(t.res, nullptr, dx_rtv_cpu(t.rtv));
    }
    t.srv = dx_alloc_srv_cpu_slot();
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = fmt;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 1;
    g_dx.device->CreateShaderResourceView(t.res, &sd, dx_srv_cpu(t.srv));
    return true;
}

float paper_nits() { return std::clamp(g_sh3_config.hdr_paper_white, 80.0f, 500.0f); }
float peak_nits() {
    float p = g_sh3_config.hdr_peak_nits;
    if (p < 1.0f) p = g_sh3_config.stats.hdr_display_peak > 1.0f ? g_sh3_config.stats.hdr_display_peak : 1000.0f;
    return std::clamp(p, paper_nits(), 10000.0f);
}

// One full-screen pass: SDR `final_srv` (+ `scene_srv` for the UI mask) -> HDR10 into `rtv`.
void draw_pass(D3D12_CPU_DESCRIPTOR_HANDLE rtv, int final_srv, int scene_srv, bool ui_mask, uint32_t w, uint32_t h) {
    g_dx.cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    ID3D12DescriptorHeap *heaps[2] = {g_dx.srv_gpu_heap.Get(), g_dx.sampler_heap.Get()};
    g_dx.cmd->SetDescriptorHeaps(2, heaps);
    uint32_t slot = dx_alloc_frame_srv_block(2);
    g_dx.device->CopyDescriptorsSimple(1, dx_srv_gpu_cpu(slot), dx_srv_cpu(final_srv), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    g_dx.device->CopyDescriptorsSimple(1, dx_srv_gpu_cpu(slot + 1), dx_srv_cpu(scene_srv), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    D3D12_RECT sc{0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
    g_dx.cmd->RSSetViewports(1, &vp);
    g_dx.cmd->RSSetScissorRects(1, &sc);
    g_dx.cmd->SetGraphicsRootSignature(g_hdr.rs.Get());
    g_dx.cmd->SetPipelineState(g_hdr.pso.Get());
    g_dx.cmd->SetGraphicsRootDescriptorTable(0, dx_srv_gpu_gpu(slot));
    static const bool dbg = getenv("SH4_HDR_DEBUG") != nullptr;
    const float aspect = h ? static_cast<float>(w) / static_cast<float>(h) : 1.0f;
    float c[8] = {paper_nits(), peak_nits(), std::clamp(g_sh3_config.hdr_highlights, 0.0f, 2.0f), ui_mask ? 1.0f : 0.0f,
                  0.03f / aspect, 0.03f, 0.55f, dbg ? 1.0f : 0.0f};
    g_dx.cmd->SetGraphicsRoot32BitConstants(1, 8, c, 0);
    g_dx.cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_dx.cmd->DrawInstanced(3, 1, 0, 0);
}

}  // namespace

bool dx_hdr_on(void) { return g_hdr.on; }
DXGI_FORMAT dx_sc_format(void) { return g_hdr.on ? kHdrFmt : kSdrFmt; }

// The display the window is on: HDR mode and peak brightness (cheap; re-checked every 2 s for window moves).
void dx_hdr_query_display(bool force) {
    Uint64 now = SDL_GetTicks();
    if (!force && now - g_hdr.last_query < 2000) return;
    g_hdr.last_query = now;
    if (!g_dx.swapchain) return;
    ComPtr<IDXGIOutput> out;
    ComPtr<IDXGIOutput6> out6;
    DXGI_OUTPUT_DESC1 d{};
    bool hdr = false;
    float peak = 0.0f;
    if (SUCCEEDED(g_dx.swapchain->GetContainingOutput(&out)) && SUCCEEDED(out.As(&out6)) && SUCCEEDED(out6->GetDesc1(&d))) {
        hdr = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        peak = d.MaxLuminance;
    }
    if (hdr != g_sh3_config.stats.hdr_display || fabsf(peak - g_sh3_config.stats.hdr_display_peak) > 0.5f)
        rt_log("HDR: display %s, peak %.0f nits", hdr ? "in HDR mode" : "SDR", peak);
    g_sh3_config.stats.hdr_display = hdr;
    g_sh3_config.stats.hdr_display_peak = peak;
}

bool dx_hdr_wanted(void) {
    static const bool force = getenv("SH4_HDR_FORCE") != nullptr;   // dev: HDR10 output on an SDR display
    return g_sh3_config.hdr_output && !g_hdr.failed && (g_sh3_config.stats.hdr_display || force);
}

void dx_hdr_set_on(bool on) { g_hdr.on = on; g_sh3_config.stats.hdr_active = on; }
void dx_hdr_mark_failed(void) { g_hdr.failed = true; }

void dx_hdr_set_color_space(void) {
    ComPtr<IDXGISwapChain3> sc = g_dx.swapchain;
    if (!sc) return;
    DXGI_COLOR_SPACE_TYPE cs = g_hdr.on ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    UINT support = 0;
    HRESULT hr = sc->CheckColorSpaceSupport(cs, &support);
    if (SUCCEEDED(hr) && (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) {
        hr = sc->SetColorSpace1(cs);
        rt_log("HDR: swapchain colour space %s (hr=0x%08X)", g_hdr.on ? "HDR10 (PQ, BT.2020)" : "SDR (sRGB)", static_cast<unsigned>(hr));
    } else {
        rt_log("HDR: colour space %s not supported by this output (hr=0x%08X support=%u)",
               g_hdr.on ? "HDR10" : "SDR", static_cast<unsigned>(hr), support);
    }
}

// Called for each swapchain buffer: returns what the renderer draws into (the buffer itself in SDR mode, an
// SDR stand-in of the same size in HDR mode).
ComPtr<ID3D12Resource> dx_hdr_wrap_buffer(uint32_t i, const ComPtr<ID3D12Resource> &real, uint32_t w, uint32_t h) {
    if (!g_hdr.on) return real;
    g_hdr.real[i] = real;
    if (g_hdr.real_rtv[i] < 0) g_hdr.real_rtv[i] = dx_alloc_rtv_slot();
    g_dx.device->CreateRenderTargetView(real.Get(), nullptr, dx_rtv_cpu(g_hdr.real_rtv[i]));
    // same convention as a swapchain buffer: starts and ends the frame in PRESENT (= COMMON)
    if (!make_tex(g_hdr.sdr[i], w, h, kSdrFmt, true, D3D12_RESOURCE_STATE_COMMON)) {
        dx_hdr_mark_failed();
        return real;
    }
    g_hdr.sdr[i].state = D3D12_RESOURCE_STATE_COMMON;
    return ComPtr<ID3D12Resource>(g_hdr.sdr[i].res);
}

void dx_hdr_release_buffers(void) {
    for (uint32_t i = 0; i < DX12_FRAMES; i++) g_hdr.real[i].Reset();
}

// Copy of the frame right before the HD UI is drawn.
void dx_hdr_snapshot_scene(ID3D12Resource *sdr, D3D12_RESOURCE_STATES *st) {
    if (!g_hdr.on) return;
    D3D12_RESOURCE_DESC rd = sdr->GetDesc();
    if (!make_tex(g_hdr.scene, static_cast<uint32_t>(rd.Width), rd.Height, kSdrFmt, false, D3D12_RESOURCE_STATE_COPY_DEST)) return;
    D3D12_RESOURCE_STATES prev = *st;
    dx_transition(sdr, st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    dx_transition(g_hdr.scene.res, &g_hdr.scene.state, D3D12_RESOURCE_STATE_COPY_DEST);
    g_dx.cmd->CopyResource(g_hdr.scene.res, sdr);
    dx_transition(sdr, st, prev);
}

// Converts the finished SDR frame into the swapchain's HDR10 buffer; returns that buffer (or null when off).
ID3D12Resource *dx_hdr_compose(ID3D12Resource *sdr, D3D12_RESOURCE_STATES *sdr_st, D3D12_RESOURCE_STATES *real_st) {
    if (!g_hdr.on) return nullptr;
    uint32_t i = g_dx.frame_idx;
    ID3D12Resource *real = g_hdr.real[i].Get();
    if (!real || !g_hdr.scene.res || !init_pipeline()) return nullptr;
    int sdr_srv = -1;
    for (uint32_t k = 0; k < DX12_FRAMES; k++) if (g_hdr.sdr[k].res == sdr) sdr_srv = g_hdr.sdr[k].srv;
    if (sdr_srv < 0) return nullptr;
    dx_transition(sdr, sdr_st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    dx_transition(g_hdr.scene.res, &g_hdr.scene.state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    *real_st = D3D12_RESOURCE_STATE_PRESENT;
    dx_transition(real, real_st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_RESOURCE_DESC rd = real->GetDesc();
    draw_pass(dx_rtv_cpu(g_hdr.real_rtv[i]), sdr_srv, g_hdr.scene.srv, true, static_cast<uint32_t>(rd.Width), rd.Height);
    static int logged = 0;
    if (!logged++) rt_log("HDR: first HDR10 frame (paper %.0f nits, peak %.0f nits, highlights %.2f)", paper_nits(), peak_nits(),
                          g_sh3_config.hdr_highlights);
    return real;
}

// Frame generation's HUD-less image, converted like the frame (no UI on it, so no mask).
ID3D12Resource *dx_hdr_convert_hudless(int sdr_srv, uint32_t w, uint32_t h, D3D12_RESOURCE_STATES **out_state) {
    if (!g_hdr.on || sdr_srv < 0 || !init_pipeline()) return nullptr;
    if (!make_tex(g_hdr.hudless, w, h, kHdrFmt, true, D3D12_RESOURCE_STATE_RENDER_TARGET)) return nullptr;
    dx_transition(g_hdr.hudless.res, &g_hdr.hudless.state, D3D12_RESOURCE_STATE_RENDER_TARGET);
    draw_pass(dx_rtv_cpu(g_hdr.hudless.rtv), sdr_srv, sdr_srv, false, w, h);
    *out_state = &g_hdr.hudless.state;
    return g_hdr.hudless.res;
}
