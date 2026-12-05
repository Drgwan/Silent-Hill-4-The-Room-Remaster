// Modern lighting - bloom / light glow (Graphics -> Bloom).
//
// SH4's lamps, windows, TV screens and fog-lit areas are just bright pixels: no glow around them, which
// is what makes the image look flat by today's standards. This adds a physically-styled bloom: a soft
// bright-pass, a 6-level downsample chain (13-tap filter, Jimenez 2014 / CoD AW) and a tent-filtered
// upsample that sums the levels, so small lights get a tight halo and big bright areas a wide haze in
// the fog. It runs on the backbuffer right after the 3D world (with / after the in-place AA), so SH4's
// film grain, screen effects and the HUD go on top unchanged, and DLSS / frame generation see the
// finished scene. Nothing runs outside gameplay 3D frames (menus, FMVs, maps).
#include "d3d12_backend.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kLevels = 6;
constexpr DXGI_FORMAT kFmt = DXGI_FORMAT_R11G11B10_FLOAT;

struct Level {
    ID3D12Resource *res = nullptr;
    D3D12MA::Allocation *alloc = nullptr;
    int rtv = -1, srv = -1;
    uint32_t w = 0, h = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
};

Level g_lv[kLevels];   // bloom chain
Level g_sv[5];         // surround: the plain scene down to 1/32 (local average for the threshold)
ComPtr<ID3D12RootSignature> g_rs;
uint32_t g_base_w = 0, g_base_h = 0;
ComPtr<ID3D12PipelineState> g_pso_pre, g_pso_down, g_pso_up, g_pso_comp_rgba, g_pso_comp_bgra;
bool g_init_failed = false;
uint32_t g_done_serial = 0;

const char *kHlsl = R"(
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut vs_main(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}
Texture2D gTex : register(t0);
Texture2D gSurround : register(t1);   // prefilter: the scene blurred down to 1/32 (local average brightness)
SamplerState gSamp : register(s0);
cbuffer P : register(b0) {
    float4 p0;   // xy = source texel size, z = threshold, w = knee
    float4 p1;   // x = weight / intensity
    float4 p2;
};
float3 down13(float2 uv) {
    float2 t = p0.xy;
    float3 a = gTex.Sample(gSamp, uv + t * float2(-2, -2)).rgb;
    float3 b = gTex.Sample(gSamp, uv + t * float2( 0, -2)).rgb;
    float3 c = gTex.Sample(gSamp, uv + t * float2( 2, -2)).rgb;
    float3 d = gTex.Sample(gSamp, uv + t * float2(-2,  0)).rgb;
    float3 e = gTex.Sample(gSamp, uv).rgb;
    float3 f = gTex.Sample(gSamp, uv + t * float2( 2,  0)).rgb;
    float3 g = gTex.Sample(gSamp, uv + t * float2(-2,  2)).rgb;
    float3 h = gTex.Sample(gSamp, uv + t * float2( 0,  2)).rgb;
    float3 i = gTex.Sample(gSamp, uv + t * float2( 2,  2)).rgb;
    float3 j = gTex.Sample(gSamp, uv + t * float2(-1, -1)).rgb;
    float3 k = gTex.Sample(gSamp, uv + t * float2( 1, -1)).rgb;
    float3 l = gTex.Sample(gSamp, uv + t * float2(-1,  1)).rgb;
    float3 m = gTex.Sample(gSamp, uv + t * float2( 1,  1)).rgb;
    return e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
}
float3 prefilter(float3 c, float2 uv) {
    // SH4 has no bright pixels in absolute terms (a lamp is ~0.7, the image is mostly < 0.1), so a fixed
    // threshold blooms nothing - or, if low, hazes everything. Bloom what is much brighter than its
    // surroundings instead (a lamp in a dark corridor, a lit window), like an eye adapted to the room.
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    float s = dot(gSurround.SampleLevel(gSamp, uv, 0).rgb, float3(0.2126, 0.7152, 0.0722));
    float t = max(p0.z, s * p0.w + p0.z * 0.5);     // threshold: absolute floor or k x local average
    float e = max(l - t, 0.0);
    e = e * e / (e + 0.08);                          // soft knee
    return c * (e / max(l, 1e-4)) * p1.y;
}
float4 ps_pre(VSOut inp) : SV_Target {
    // Karis average against fireflies (single bright pixels flickering in the bloom)
    float2 t = p0.xy;
    float2 u0 = inp.uv + t * float2(-1, -1), u1 = inp.uv + t * float2(1, -1), u2 = inp.uv + t * float2(-1, 1), u3 = inp.uv + t * float2(1, 1);
    float3 s0 = prefilter(gTex.Sample(gSamp, u0).rgb, u0);
    float3 s1 = prefilter(gTex.Sample(gSamp, u1).rgb, u1);
    float3 s2 = prefilter(gTex.Sample(gSamp, u2).rgb, u2);
    float3 s3 = prefilter(gTex.Sample(gSamp, u3).rgb, u3);
    float w0 = 1.0 / (1.0 + dot(s0, 0.333)), w1 = 1.0 / (1.0 + dot(s1, 0.333));
    float w2 = 1.0 / (1.0 + dot(s2, 0.333)), w3 = 1.0 / (1.0 + dot(s3, 0.333));
    return float4((s0 * w0 + s1 * w1 + s2 * w2 + s3 * w3) / (w0 + w1 + w2 + w3), 1.0);
}
float4 ps_down(VSOut inp) : SV_Target { return float4(down13(inp.uv), 1.0); }
float3 tent(float2 uv) {
    float2 t = p0.xy;
    float3 s = gTex.Sample(gSamp, uv).rgb * 4.0;
    s += (gTex.Sample(gSamp, uv + t * float2(-1, 0)).rgb + gTex.Sample(gSamp, uv + t * float2(1, 0)).rgb +
          gTex.Sample(gSamp, uv + t * float2(0, -1)).rgb + gTex.Sample(gSamp, uv + t * float2(0, 1)).rgb) * 2.0;
    s += gTex.Sample(gSamp, uv + t * float2(-1, -1)).rgb + gTex.Sample(gSamp, uv + t * float2(1, -1)).rgb +
         gTex.Sample(gSamp, uv + t * float2(-1, 1)).rgb + gTex.Sample(gSamp, uv + t * float2(1, 1)).rgb;
    return s * (1.0 / 16.0);
}
float4 ps_up(VSOut inp) : SV_Target { return float4(tent(inp.uv) * p1.x, 1.0); }
float4 ps_comp(VSOut inp) : SV_Target {
    if (p1.z > 0.5) return float4(saturate(tent(inp.uv) * 40.0) + float3(0.25, 0, 0), 1.0);   // dev: show the bloom buffer
    float3 b = tent(inp.uv) * p1.x;
    b = b / (1.0 + b);   // soft shoulder: halos never clip to flat white
    return float4(b, 1.0);
}
)";

bool make_pso(ID3DBlob *vs, const char *entry, DXGI_FORMAT rtv, bool additive, ComPtr<ID3D12PipelineState> &out) {
    ComPtr<ID3DBlob> ps, err;
    if (FAILED(D3DCompile(kHlsl, strlen(kHlsl), "bloom.hlsl", nullptr, nullptr, entry, "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &ps, &err))) {
        rt_log("Bloom: %s compile failed: %s", entry, err ? static_cast<const char *>(err->GetBufferPointer()) : "");
        return false;
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = g_rs.Get();
    d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    auto &rb = d.BlendState.RenderTarget[0];
    rb.RenderTargetWriteMask = additive ? (D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE)
                                        : D3D12_COLOR_WRITE_ENABLE_ALL;
    if (additive) {
        rb.BlendEnable = TRUE;
        rb.SrcBlend = D3D12_BLEND_ONE;
        rb.DestBlend = D3D12_BLEND_ONE;
        rb.BlendOp = D3D12_BLEND_OP_ADD;
        rb.SrcBlendAlpha = D3D12_BLEND_ZERO;
        rb.DestBlendAlpha = D3D12_BLEND_ONE;
        rb.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    }
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = rtv;
    d.SampleDesc.Count = 1;
    if (FAILED(g_dx.device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&out)))) {
        rt_log("Bloom: PSO %s failed", entry);
        return false;
    }
    return true;
}

bool init_rs() {
    D3D12_DESCRIPTOR_RANGE r{};
    r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    r.NumDescriptors = 2;
    D3D12_ROOT_PARAMETER p[2] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[0].DescriptorTable.NumDescriptorRanges = 1;
    p[0].DescriptorTable.pDescriptorRanges = &r;
    p[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[1].Constants.Num32BitValues = 12;
    p[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC s{};
    s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    s.MaxLOD = D3D12_FLOAT32_MAX;
    s.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC d{};
    d.NumParameters = 2; d.pParameters = p; d.NumStaticSamplers = 1; d.pStaticSamplers = &s;
    ComPtr<ID3DBlob> sig, err;
    return SUCCEEDED(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)) &&
           SUCCEEDED(g_dx.device->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&g_rs)));
}

bool init_psos() {
    if (g_pso_comp_rgba) return true;
    if (g_init_failed) return false;
    if (!g_rs && !init_rs()) { g_init_failed = true; return false; }
    ComPtr<ID3DBlob> vs, err;
    if (FAILED(D3DCompile(kHlsl, strlen(kHlsl), "bloom.hlsl", nullptr, nullptr, "vs_main", "vs_5_0", 0, 0, &vs, &err))) {
        g_init_failed = true;
        return false;
    }
    bool ok = make_pso(vs.Get(), "ps_pre", kFmt, false, g_pso_pre) && make_pso(vs.Get(), "ps_down", kFmt, false, g_pso_down) &&
              make_pso(vs.Get(), "ps_up", kFmt, true, g_pso_up) &&
              make_pso(vs.Get(), "ps_comp", DXGI_FORMAT_R8G8B8A8_UNORM, true, g_pso_comp_rgba) &&
              make_pso(vs.Get(), "ps_comp", DXGI_FORMAT_B8G8R8A8_UNORM, true, g_pso_comp_bgra);
    if (!ok) { g_init_failed = true; g_pso_comp_rgba.Reset(); }
    else rt_log("Bloom: ready");
    return ok;
}

bool make_level(Level &l, uint32_t lw, uint32_t lh) {
    l.w = lw; l.h = lh;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = lw; rd.Height = lh; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = kFmt; rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12MA::ALLOCATION_DESC ad{};
    ad.HeapType = D3D12_HEAP_TYPE_DEFAULT;
    if (FAILED(g_dx.allocator->CreateResource(&ad, &rd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, &l.alloc, IID_PPV_ARGS(&l.res))))
        return false;
    l.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    l.rtv = dx_alloc_rtv_slot();
    g_dx.device->CreateRenderTargetView(l.res, nullptr, dx_rtv_cpu(l.rtv));
    l.srv = dx_alloc_srv_cpu_slot();
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = kFmt;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 1;
    g_dx.device->CreateShaderResourceView(l.res, &sd, dx_srv_cpu(l.srv));
    return true;
}

void free_levels() {
    for (Level &l : g_lv) { if (l.res) dx_defer_release({l.res, l.alloc, l.rtv, -1, l.srv}); l = Level{}; }
    for (Level &l : g_sv) { if (l.res) dx_defer_release({l.res, l.alloc, l.rtv, -1, l.srv}); l = Level{}; }
    g_base_w = g_base_h = 0;
}

bool ensure_levels(uint32_t w, uint32_t h) {
    if (g_base_w == w && g_base_h == h && g_lv[0].res) return true;
    free_levels();
    uint32_t lw = std::max(1u, w / 2), lh = std::max(1u, h / 2);
    for (int i = 0; i < kLevels; i++) {
        if (!make_level(g_lv[i], lw, lh) || (i < 5 && !make_level(g_sv[i], lw, lh))) { free_levels(); return false; }
        lw = std::max(1u, lw / 2); lh = std::max(1u, lh / 2);
    }
    g_base_w = w; g_base_h = h;
    return true;
}

void pass(ID3D12PipelineState *pso, int src_cpu_srv, uint32_t src_w, uint32_t src_h, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
          uint32_t dst_w, uint32_t dst_h, const float c[12], int src2_cpu_srv = -1) {
    g_dx.cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(dst_w), static_cast<float>(dst_h), 0.0f, 1.0f};
    D3D12_RECT sc{0, 0, static_cast<LONG>(dst_w), static_cast<LONG>(dst_h)};
    g_dx.cmd->RSSetViewports(1, &vp);
    g_dx.cmd->RSSetScissorRects(1, &sc);
    const uint32_t slot = dx_alloc_frame_srv_block(2);
    g_dx.device->CopyDescriptorsSimple(1, dx_srv_gpu_cpu(slot), dx_srv_cpu(src_cpu_srv), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    g_dx.device->CopyDescriptorsSimple(1, dx_srv_gpu_cpu(slot + 1), dx_srv_cpu(src2_cpu_srv >= 0 ? src2_cpu_srv : src_cpu_srv),
                                       D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    g_dx.cmd->SetPipelineState(pso);
    g_dx.cmd->SetGraphicsRootDescriptorTable(0, dx_srv_gpu_gpu(slot));
    float cc[12];
    memcpy(cc, c, sizeof(cc));
    cc[0] = 1.0f / static_cast<float>(std::max(1u, src_w));
    cc[1] = 1.0f / static_cast<float>(std::max(1u, src_h));
    g_dx.cmd->SetGraphicsRoot32BitConstants(1, 12, cc, 0);
    g_dx.cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_dx.cmd->DrawInstanced(3, 1, 0, 0);
}

}  // namespace

// Bloom on the backbuffer (the 3D world just drawn). Once per frame; returns true if it ran.
bool dx_bloom_apply(DxRes *bb) {
    static const bool env_off = getenv("SH4_NO_BLOOM") != nullptr;   // dev: A/B
    const float strength = g_sh3_config.dx12_bloom;
    if (env_off || strength <= 0.001f || !bb || g_done_serial == g_dx.frame_serial) return false;
    if (!(dx_is_scene_3d_eligible() && g_dx.scene_color_res == bb && g_dx.scene_color_serial == g_dx.frame_serial)) {
        static uint32_t last = 0;
        if (getenv("SH4_LOG_BLOOM") && g_dx.frame_serial - last > 120) {
            last = g_dx.frame_serial;
            rt_log("Bloom skip: elig=%d scene=%d ser=%d", dx_is_scene_3d_eligible() ? 1 : 0, g_dx.scene_color_res == bb ? 1 : 0,
                   g_dx.scene_color_serial == g_dx.frame_serial ? 1 : 0);
        }
        return false;
    }
    if (bb->w < 64 || bb->h < 64) return false;
    if (!init_psos() || !ensure_levels(bb->w, bb->h)) return false;
    res_ensure_gpu(bb);
    D3D12_RESOURCE_STATES *bb_st = nullptr;
    ID3D12Resource *bb_gpu = res_gpu_resource(bb, &bb_st);
    if (!bb_gpu || bb->srv_cpu_slot < 0) return false;
    g_done_serial = g_dx.frame_serial;

    ID3D12DescriptorHeap *heaps[2] = {g_dx.srv_gpu_heap.Get(), g_dx.sampler_heap.Get()};
    g_dx.cmd->SetDescriptorHeaps(2, heaps);
    g_dx.cmd->SetGraphicsRootSignature(g_rs.Get());
    dx_transition(bb_gpu, bb_st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    // p0.z = absolute floor, p0.w = k x local average, p1.y = prefilter gain
    float c[12] = {0, 0, 0.16f, 2.4f, 1.0f, 1.0f, 0, 0, 0, 0, 0, 0};
    auto to_rt = [](Level &l) { dx_transition(l.res, &l.state, D3D12_RESOURCE_STATE_RENDER_TARGET); };
    auto to_sr = [](Level &l) { dx_transition(l.res, &l.state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); };

    // surround: plain downsample of the scene to 1/32
    to_rt(g_sv[0]);
    pass(g_pso_down.Get(), bb->srv_cpu_slot, bb->w, bb->h, dx_rtv_cpu(g_sv[0].rtv), g_sv[0].w, g_sv[0].h, c);
    to_sr(g_sv[0]);
    for (int i = 1; i < 5; i++) {
        to_rt(g_sv[i]);
        pass(g_pso_down.Get(), g_sv[i - 1].srv, g_sv[i - 1].w, g_sv[i - 1].h, dx_rtv_cpu(g_sv[i].rtv), g_sv[i].w, g_sv[i].h, c);
        to_sr(g_sv[i]);
    }
    to_rt(g_lv[0]);
    pass(g_pso_pre.Get(), bb->srv_cpu_slot, bb->w, bb->h, dx_rtv_cpu(g_lv[0].rtv), g_lv[0].w, g_lv[0].h, c, g_sv[4].srv);
    to_sr(g_lv[0]);
    for (int i = 1; i < kLevels; i++) {
        to_rt(g_lv[i]);
        pass(g_pso_down.Get(), g_lv[i - 1].srv, g_lv[i - 1].w, g_lv[i - 1].h, dx_rtv_cpu(g_lv[i].rtv), g_lv[i].w, g_lv[i].h, c);
        to_sr(g_lv[i]);
    }
    // upsample: each level += blurred smaller level (wide levels weighted a little more: fog haze)
    for (int i = kLevels - 2; i >= 0; i--) {
        c[4] = (i >= 3) ? 1.0f : 0.85f;
        to_rt(g_lv[i]);
        pass(g_pso_up.Get(), g_lv[i + 1].srv, g_lv[i + 1].w, g_lv[i + 1].h, dx_rtv_cpu(g_lv[i].rtv), g_lv[i].w, g_lv[i].h, c);
        to_sr(g_lv[i]);
    }
    // composite onto the backbuffer (additive, soft-shouldered)
    dx_transition(bb_gpu, bb_st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    c[4] = 9.0f * std::clamp(strength, 0.0f, 2.0f);   // the prefiltered energy is small (SH4 is dark, LDR)
    if (const char *g = getenv("SH4_BLOOM_GAIN")) c[4] *= static_cast<float>(atof(g));   // dev
    c[6] = getenv("SH4_BLOOM_DEBUG") ? 1.0f : 0.0f;
    pass(bb->dxgi_fmt == DXGI_FORMAT_B8G8R8A8_UNORM ? g_pso_comp_bgra.Get() : g_pso_comp_rgba.Get(), g_lv[0].srv, g_lv[0].w, g_lv[0].h,
         res_get_rtv(bb), bb->w, bb->h, c);

    g_dx.cmd->SetGraphicsRootSignature(g_dx.game_rs.Get());
    g_dx.rt_dirty = true;
    static uint32_t logged = 0;
    if (getenv("SH4_LOG_BLOOM") && logged++ % 300 == 0) rt_log("Bloom ran (frame %u, %ux%u)", g_dx.frame_serial, bb->w, bb->h);
    return true;
}
