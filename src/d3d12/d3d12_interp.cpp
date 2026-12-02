// Motion smoothing (frame interpolation) for SH4.
//
// SH4's game logic stays at its original 30 Hz - nothing about speeds, timers, physics or AI changes.
// Every D3D8 call of a game frame is recorded (state, draws, buffer writes) instead of being drawn right
// away; at the end of the frame the recording is replayed K times, spread over the 33 ms until the next
// game frame, with each draw's transforms (vertex-shader constants, world/view/projection) blended
// between the previous game frame and this one. The last replay is the game frame itself, so what the
// game shows never changes - only the in-between frames are new. Output: 30 x K frames per second, one
// game frame (33 ms) behind, like any interpolation.
//
// Draws are matched across frames by what they draw (shaders, textures, buffers, ranges) plus their
// occurrence; unmatched draws and camera cuts are drawn as-is. CPU-built geometry (particles, 2D, HUD)
// keeps its 30 Hz motion.
#include "d3d12_backend.h"

#include <algorithm>
#include <array>
#include <utility>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <unordered_map>
#include <vector>

int g_interp_sub = 0;             // 1..K while presenting a replayed frame (0 = normal present)
bool g_interp_present_tick = true;  // false for the extra presents of a game frame (rt_frame counts game frames)
void dx_present_frame(void);
void res_free_deferred(DxRes *r);   // d3d12_resources.cpp
extern uint64_t g_dx_upload_bytes;  // d3d12_draw.cpp
extern bool g_rt_reuse_geometry;      // d3d12_raytracing.cpp

namespace {

using Fn = void (*)(void);
enum Kind : uint8_t { K_NONE = 0, K_STATE, K_DRAW, K_CLEAR, K_COPY, K_DEFER, K_BEGIN_SB, K_END_SB, K_RESET, K_PRESENT };
enum Meth : uint8_t {
    M_OTHER = 0, M_SetRenderTarget, M_Clear, M_SetTransform, M_MultiplyTransform, M_SetViewport, M_SetMaterial,
    M_SetLight, M_SetPaletteEntries, M_DrawPrimitive, M_DrawIndexedPrimitive, M_DrawPrimitiveUP,
    M_DrawIndexedPrimitiveUP, M_SetVertexShaderConstant, M_SetPixelShaderConstant, M_CopyRects,
};
struct Spec { Kind kind = K_NONE; Meth meth = M_OTHER; uint8_t nargs = 0; };

constexpr int kMaxVt = 128;
Fn s_orig[kMaxVt];
Spec s_spec[kMaxVt];
ComEntry s_wrapped[kMaxVt];

struct Op {
    uint16_t m = 0;                 // vtable index; 0xFFFF = buffer write
    uint8_t nargs = 0;
    uint32_t args[9] = {};
    int8_t blob_arg[2] = {-1, -1};
    uint32_t blob_off[2] = {}, blob_len[2] = {};
    int32_t draw = -1;              // index into s_cur
    DxRes *buf = nullptr;           // buffer write: [off, off+len) before (pre) and after (post) the write
    uint32_t off = 0, len = 0, pre = 0, post = 0;
};
struct DrawRec {
    uint64_t key = 0;      // what is drawn: shaders, textures, buffers, ranges, target
    uint64_t key2 = 0;     // the same without textures (animated textures: water, fire, TV noise)
    int32_t match = -1;    // the same object in the previous game frame
    float vsc[96][4];
    float world[16], view[16], proj[16];
};

std::vector<Op> s_ops;
std::vector<uint8_t> s_blobs;
std::vector<DrawRec> s_cur, s_prev, s_prev2;
uint32_t st_jumped = 0;
double st_dt_sum = 0, st_dt_sq = 0, st_dt_max = 0, st_dt_min = 1e9; uint32_t st_dt_n = 0;
int s_dev_mode = 0;   // dev (SH4_INTERP_DEBUG): bits 1 vsc / 2 world / 4 view+proj not blended, 8 no jump test,
                      // 16 no texture-less matching, 32 no camera borrowing, 64 match by draw order (old)
void poll_dev_mode() {
    static const char *dir = getenv("SH3_SHOT");
    static int n = 0;
    if (!dir || (n++ % 30) != 0) return;
    char p[512];
    snprintf(p, sizeof(p), "%s\\interp_mode", dir);
    if (FILE *fp = fopen(p, "rb")) { int v = 0; if (fscanf(fp, "%d", &v) == 1 && v != s_dev_mode) { s_dev_mode = v; rt_log("SH4INTERP dev mode %d", v); } fclose(fp); }
}
std::unordered_map<uint64_t, uint32_t> s_occ;
std::vector<DxRes *> s_deferred_free;
std::vector<Op> s_deferred_calls;
struct LockRange { DxRes *b; uint32_t off, len, pre; };
std::vector<LockRange> s_locks;

constexpr size_t kDevStateBytes = offsetof(D3d8Dev, palette);
alignas(16) uint8_t s_start[kDevStateBytes];
uint32_t s_start_palette = 0;
alignas(16) uint8_t s_end[kDevStateBytes];

bool s_active = false;      // recording game frames (live draws are deferred to the replays)
bool s_recording = false;
bool s_pending = false;     // a finished game frame waits for its replays (end-of-frame hook)
bool s_broken = false;      // something made this frame unreplayable (device reset)
bool s_in_sb = false;       // between BeginStateBlock / EndStateBlock (calls go to the block, not the device)
bool s_replaying = false;
bool s_have_prev = false;
int s_K = 1;
uint64_t s_last_hook_ns = 0;
double s_cost_ns = 2.0e6;   // EMA of one replay + present
double s_replay_ns = 1.0e6;
uint64_t st_ns_draw = 0, st_ns_state = 0, st_ns_buf = 0, st_ns_copy = 0;
uint32_t s_stack = 0, s_scratch = 0, s_scratch_cap = 0;
uint32_t st_presents = 0, st_skipped = 0, st_outside = 0, st_flush = 0;   // stats for the log

uint64_t now_ns() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER n;
    QueryPerformanceCounter(&n);
    return static_cast<uint64_t>((static_cast<double>(n.QuadPart) * 1e9) / static_cast<double>(f.QuadPart));
}
void wait_until(uint64_t t) {
    for (;;) {
        uint64_t n = now_ns();
        if (n >= t) return;
        uint64_t left = t - n;
        if (left > 2000000u) Sleep(static_cast<DWORD>((left - 1500000u) / 1000000u));
        else if (left > 200000u) Sleep(0);
        else YieldProcessor();
    }
}

uint32_t prim_verts(uint32_t t, uint32_t n) {
    switch (t) {
    case 1: return n;
    case 2: return n * 2u;
    case 3: return n + 1u;
    case 4: return n * 3u;
    default: return n + 2u;
    }
}

struct NameSpec { const char *name; Kind kind; Meth meth; uint8_t nargs; };
const NameSpec kSpecs[] = {
    {"SetRenderTarget", K_STATE, M_SetRenderTarget, 3}, {"BeginScene", K_STATE, M_OTHER, 1},
    {"EndScene", K_STATE, M_OTHER, 1}, {"Clear", K_CLEAR, M_Clear, 7},
    {"SetTransform", K_STATE, M_SetTransform, 3}, {"MultiplyTransform", K_STATE, M_MultiplyTransform, 3},
    {"SetViewport", K_STATE, M_SetViewport, 2}, {"SetMaterial", K_STATE, M_SetMaterial, 2},
    {"SetLight", K_STATE, M_SetLight, 3}, {"LightEnable", K_STATE, M_OTHER, 3},
    {"SetRenderState", K_STATE, M_OTHER, 3}, {"ApplyStateBlock", K_STATE, M_OTHER, 2},
    {"CaptureStateBlock", K_STATE, M_OTHER, 2}, {"SetTexture", K_STATE, M_OTHER, 3},
    {"SetTextureStageState", K_STATE, M_OTHER, 4}, {"SetPaletteEntries", K_STATE, M_SetPaletteEntries, 3},
    {"SetCurrentTexturePalette", K_STATE, M_OTHER, 2}, {"DrawPrimitive", K_DRAW, M_DrawPrimitive, 4},
    {"DrawIndexedPrimitive", K_DRAW, M_DrawIndexedPrimitive, 6}, {"DrawPrimitiveUP", K_DRAW, M_DrawPrimitiveUP, 5},
    {"DrawIndexedPrimitiveUP", K_DRAW, M_DrawIndexedPrimitiveUP, 9}, {"SetVertexShader", K_STATE, M_OTHER, 2},
    {"SetVertexShaderConstant", K_STATE, M_SetVertexShaderConstant, 4}, {"SetStreamSource", K_STATE, M_OTHER, 4},
    {"SetIndices", K_STATE, M_OTHER, 3}, {"SetPixelShader", K_STATE, M_OTHER, 2},
    {"SetPixelShaderConstant", K_STATE, M_SetPixelShaderConstant, 4}, {"CopyRects", K_COPY, M_CopyRects, 6},
    {"DeleteVertexShader", K_DEFER, M_OTHER, 2}, {"DeletePixelShader", K_DEFER, M_OTHER, 2},
    {"DeleteStateBlock", K_DEFER, M_OTHER, 2}, {"BeginStateBlock", K_BEGIN_SB, M_OTHER, 1},
    {"EndStateBlock", K_END_SB, M_OTHER, 2}, {"Reset", K_RESET, M_OTHER, 2}, {"Present", K_PRESENT, M_OTHER, 5},
};

// Pointer arguments whose data must be kept with the call.
void blob_specs(Meth m, const uint32_t *a, int8_t arg[2], uint32_t len[2]) {
    arg[0] = arg[1] = -1;
    len[0] = len[1] = 0;
    switch (m) {
    case M_Clear: if (a[1] && a[2]) { arg[0] = 2; len[0] = 16u * a[1]; } break;
    case M_SetTransform: case M_MultiplyTransform: arg[0] = 2; len[0] = 64; break;
    case M_SetViewport: arg[0] = 1; len[0] = 24; break;
    case M_SetMaterial: arg[0] = 1; len[0] = 68; break;
    case M_SetLight: arg[0] = 2; len[0] = 104; break;
    case M_SetPaletteEntries: arg[0] = 2; len[0] = 1024; break;
    case M_SetVertexShaderConstant: case M_SetPixelShaderConstant: arg[0] = 2; len[0] = 16u * a[3]; break;
    case M_DrawPrimitiveUP: arg[0] = 3; len[0] = prim_verts(a[1], a[2]) * a[4]; break;
    case M_DrawIndexedPrimitiveUP:
        arg[0] = 5; len[0] = prim_verts(a[1], a[4]) * (a[6] == 101u ? 2u : 4u);
        arg[1] = 7; len[1] = (a[2] + a[3]) * a[8];
        break;
    case M_CopyRects:
        if (a[2] && a[3]) { arg[0] = 2; len[0] = 16u * a[3]; }
        if (a[5] && a[3]) { arg[1] = 5; len[1] = 8u * a[3]; }
        break;
    default: break;
    }
    for (int i = 0; i < 2; i++)
        if (arg[i] >= 0 && (!a[arg[i]] || len[i] == 0 || len[i] > (64u << 20))) { arg[i] = -1; len[i] = 0; }
}

uint32_t push_blob(const void *p, uint32_t n) {
    uint32_t off = static_cast<uint32_t>(s_blobs.size());
    s_blobs.resize(off + ((n + 15u) & ~15u));
    memcpy(s_blobs.data() + off, p, n);
    return off;
}

uint64_t fnv(uint64_t h, uint32_t v) {
    for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFFu; h *= 1099511628211ull; }
    return h;
}

void record_draw(Op &op, Meth m) {
    uint64_t h = 1469598103934665603ull;
    h = fnv(h, m);
    for (int i = 1; i < op.nargs; i++)
        if (i != op.blob_arg[0] && i != op.blob_arg[1]) h = fnv(h, op.args[i]);
    h = fnv(h, g_dev->vs); h = fnv(h, g_dev->ps);
    h = fnv(h, g_dev->stream[0]); h = fnv(h, g_dev->stride[0]); h = fnv(h, g_dev->ib); h = fnv(h, g_dev->base_vertex);
    h = fnv(h, g_dev->rt);
    DrawRec &d = s_cur.emplace_back();
    d.key2 = h;
    d.key = fnv(fnv(h, g_dev->tex[0]), g_dev->tex[1]);
    memcpy(d.vsc, g_dev->vsc, sizeof(d.vsc));
    memcpy(d.world, g_dev->world[0], 64);
    memcpy(d.view, g_dev->view, 64);
    memcpy(d.proj, g_dev->proj, 64);
    op.draw = static_cast<int32_t>(s_cur.size() - 1);
}

void start_recording() {
    s_ops.clear();
    s_blobs.clear();
    s_cur.clear();
    s_occ.clear();
    s_locks.clear();
    s_broken = false;
    memcpy(s_start, g_dev, kDevStateBytes);
    s_start_palette = g_dev->cur_palette;
    s_recording = true;
}

void call_method(int m, const uint32_t *args, int nargs) {
    if (!s_stack) s_stack = galloc(64u * 1024u) + 60u * 1024u;
    uint32_t se = g_esp, sa = g_eax;
    uint32_t sp = (s_stack - 4u * static_cast<uint32_t>(nargs + 1)) & ~15u;
    MEM32(sp) = 0;
    for (int i = 0; i < nargs; i++) MEM32(sp + 4u + 4u * static_cast<uint32_t>(i)) = args[i];
    g_esp = sp;
    s_orig[m]();
    g_esp = se;
    g_eax = sa;
}

void run_deferred() {
    for (Op &op : s_deferred_calls) call_method(op.m, op.args, op.nargs);
    s_deferred_calls.clear();
    for (DxRes *r : s_deferred_free) res_free_deferred(r);
    s_deferred_free.clear();
}

void lerp16(float *dst, const float *a, const float *b, float t) {
    for (int i = 0; i < 16; i++) dst[i] = a[i] + (b[i] - a[i]) * t;
}

// Draws the recorded frame again, blended `alpha` of the way from the previous game frame.
void replay(float alpha, bool blend) {
    memcpy(s_end, g_dev, kDevStateBytes);
    const uint32_t end_palette = g_dev->cur_palette;
    for (size_t i = s_ops.size(); i-- > 0;) {   // buffers as they were when the frame started
        const Op &op = s_ops[i];
        if (op.m != 0xFFFFu) continue;
        memcpy(GPTR(op.buf->mem + op.off), s_blobs.data() + op.pre, op.len);
        op.buf->dirty = true;
        op.buf->dirty_gen++;
        if (op.buf->parent) op.buf->parent->dirty = true;
    }
    memcpy(g_dev, s_start, kDevStateBytes);
    g_dev->cur_palette = s_start_palette;
    g_dx.rt_dirty = true;
    s_replaying = true;
    static float save_vsc[96][4], save_w[16], save_v[16], save_p[16];
    static const bool prof = getenv("SH4_LOG_INTERP") != nullptr;
    uint64_t tp = prof ? now_ns() : 0;
    auto lap = [&](uint64_t &acc) { if (prof) { uint64_t n = now_ns(); acc += n - tp; tp = n; } };
    for (const Op &op : s_ops) {
        if (op.m == 0xFFFFu) {
            memcpy(GPTR(op.buf->mem + op.off), s_blobs.data() + op.post, op.len);
            op.buf->dirty = true;
            op.buf->dirty_gen++;
            if (op.buf->parent) op.buf->parent->dirty = true;
            lap(st_ns_buf);
            continue;
        }
        uint32_t args[9];
        memcpy(args, op.args, sizeof(args));
        uint32_t need = op.blob_len[0] + op.blob_len[1] + 32u;
        if (need > s_scratch_cap) {
            if (s_scratch) gfree(s_scratch);
            s_scratch_cap = std::max<uint32_t>(need * 2u, 1u << 20);
            s_scratch = galloc(s_scratch_cap);
        }
        uint32_t at = s_scratch;
        for (int b = 0; b < 2; b++) {
            if (op.blob_arg[b] < 0) continue;
            memcpy(GPTR(at), s_blobs.data() + op.blob_off[b], op.blob_len[b]);
            args[op.blob_arg[b]] = at;
            at += (op.blob_len[b] + 15u) & ~15u;
        }
        const DrawRec *cur = op.draw >= 0 ? &s_cur[static_cast<size_t>(op.draw)] : nullptr;
        if (blend && cur && cur->match >= 0 && alpha < 0.999f) {
            const DrawRec &pr = s_prev[static_cast<size_t>(cur->match)];
            memcpy(save_vsc, g_dev->vsc, sizeof(save_vsc));
            memcpy(save_w, g_dev->world[0], 64); memcpy(save_v, g_dev->view, 64); memcpy(save_p, g_dev->proj, 64);
            const int nob = s_dev_mode;
            if (!(nob & 1))
                for (int r = 0; r < 96; r++)
                    for (int c = 0; c < 4; c++) g_dev->vsc[r][c] = pr.vsc[r][c] + (cur->vsc[r][c] - pr.vsc[r][c]) * alpha;
            if (!(nob & 2)) lerp16(g_dev->world[0], pr.world, cur->world, alpha);
            if (!(nob & 4)) { lerp16(g_dev->view, pr.view, cur->view, alpha); lerp16(g_dev->proj, pr.proj, cur->proj, alpha); }
            call_method(op.m, args, op.nargs);
            memcpy(g_dev->vsc, save_vsc, sizeof(save_vsc));
            memcpy(g_dev->world[0], save_w, 64); memcpy(g_dev->view, save_v, 64); memcpy(g_dev->proj, save_p, 64);
        } else {
            call_method(op.m, args, op.nargs);
        }
        const Kind kd = s_spec[op.m].kind;
        lap(kd == K_DRAW ? st_ns_draw : (kd == K_COPY || kd == K_CLEAR) ? st_ns_copy : st_ns_state);
    }
    s_replaying = false;
    memcpy(g_dev, s_end, kDevStateBytes);
    g_dev->cur_palette = end_palette;
}

// True when an object jumped back between the previous game frame (a) and this one (b) while it had been
// moving the other way (z = the frame before a): a wrapping texture scroll or escalator step, an object
// recycled to its start. Blending would sweep it through everything in between, so it is drawn unblended.
bool comp_jumped(float z, float a, float b, float mag) {
    const float d1 = a - z, d2 = b - a;
    return d1 * d2 < 0.0f && fabsf(d1) > 1e-4f * mag + 1e-6f && fabsf(d2) > 4.0f * fabsf(d1) + 0.25f * mag + 1e-3f;
}
int s_jump_logs = 0;
bool draw_jumped(const DrawRec &b, const DrawRec &a, const DrawRec &z) {
    for (int r = 0; r < 96; r++) {
        float mag = 0.0f;
        for (int c = 0; c < 4; c++) mag = std::max(mag, std::max(fabsf(a.vsc[r][c]), fabsf(b.vsc[r][c])));
        for (int c = 0; c < 4; c++)
            if (comp_jumped(z.vsc[r][c], a.vsc[r][c], b.vsc[r][c], mag)) {
                if (s_jump_logs > 0) {
                    s_jump_logs--;
                    rt_log("SH4INTERPJUMP c%d.%d z=%.4f a=%.4f b=%.4f mag=%.4f row b=(%.3f %.3f %.3f %.3f) a=(%.3f %.3f %.3f %.3f)", r, c,
                           z.vsc[r][c], a.vsc[r][c], b.vsc[r][c], mag, b.vsc[r][0], b.vsc[r][1], b.vsc[r][2], b.vsc[r][3],
                           a.vsc[r][0], a.vsc[r][1], a.vsc[r][2], a.vsc[r][3]);
                }
                return true;
            }
    }
    for (int i = 12; i < 15; i++)   // world position
        if (comp_jumped(z.world[i], a.world[i], b.world[i], 0.0f) && fabsf(b.world[i] - a.world[i]) > 30.0f) return true;
    return false;
}

// Pairs each draw with the same object in the previous game frame. Several draws can share a key (one
// mesh drawn for several objects, escalator steps, sorted transparent pieces whose order changes): take the
// unclaimed one whose transforms are closest - pairing by draw order blended between two different objects,
// which made things jump, pop in and out, or sweep across the screen in the in-between frames.
float draw_distance(const DrawRec &a, const DrawRec &b) {
    float s = 0.0f;
    for (int r = 0; r < 96; r++)
        for (int c = 0; c < 4; c++) s += fabsf(a.vsc[r][c] - b.vsc[r][c]);
    for (int i = 0; i < 16; i++) s += fabsf(a.world[i] - b.world[i]);
    return s;
}
void match_pass(bool by_key2) {
    std::unordered_map<uint64_t, std::vector<int32_t>> prev;
    prev.reserve(s_prev.size() * 2);
    std::vector<uint8_t> taken(s_prev.size(), 0);
    for (const DrawRec &d : s_cur)
        if (d.match >= 0) taken[static_cast<size_t>(d.match)] = 1;
    for (size_t i = 0; i < s_prev.size(); i++)
        if (!taken[i]) prev[by_key2 ? s_prev[i].key2 : s_prev[i].key].push_back(static_cast<int32_t>(i));
    for (DrawRec &d : s_cur) {
        if (d.match >= 0) continue;
        auto it = prev.find(by_key2 ? d.key2 : d.key);
        if (it == prev.end()) continue;
        float best = 1e30f;
        int32_t bi = -1;
        for (int32_t pi : it->second) {
            if (taken[static_cast<size_t>(pi)]) continue;
            const float s = draw_distance(d, s_prev[static_cast<size_t>(pi)]);
            if (s < best) { best = s; bi = pi; }
        }
        if (bi >= 0) { d.match = bi; taken[static_cast<size_t>(bi)] = 1; }
    }
}
void match_draws() {
    poll_dev_mode();
    static const bool jdbg = getenv("SH4_INTERP_DEBUG") != nullptr;
    if (jdbg && (rt_frame % 10) == 0) s_jump_logs = 2;
    for (DrawRec &d : s_cur) d.match = -1;
    if (s_dev_mode & 64) {
        std::unordered_map<uint64_t, std::vector<int32_t>> prev;
        for (size_t i = 0; i < s_prev.size(); i++) prev[s_prev[i].key].push_back(static_cast<int32_t>(i));
        std::unordered_map<uint64_t, uint32_t> occ;
        for (DrawRec &d : s_cur) {
            uint32_t o = occ[d.key]++;
            auto it = prev.find(d.key);
            if (it != prev.end() && o < it->second.size()) d.match = it->second[o];
        }
    } else {
        match_pass(false);
        if (!(s_dev_mode & 16)) match_pass(true);
    }
    for (DrawRec &d : s_cur) {
        if (d.match < 0 || (s_dev_mode & 8)) continue;
        const DrawRec &pr = s_prev[static_cast<size_t>(d.match)];
        if (pr.match >= 0 && static_cast<size_t>(pr.match) < s_prev2.size() && draw_jumped(d, pr, s_prev2[static_cast<size_t>(pr.match)])) {
            d.match = -1;
            st_jumped++;
        }
    }
    static const bool dbg = getenv("SH4_INTERP_DEBUG") != nullptr;   // dev: one line per game frame
    if (dbg) {
        size_t mt = 0;
        for (const DrawRec &d : s_cur) mt += d.match >= 0;
        rt_log("SH4INTERPFR f=%d ops=%zu draws=%zu prev=%zu matched=%zu", rt_frame, s_ops.size(), s_cur.size(), s_prev.size(), mt);
    }
}


// Replays the recorded frame and shows it at present_at (0 = right away). The replay starts early enough to
// be done by then (estimate per kind: in-between frames reuse the RT geometry and cost less than the real one),
// and the present itself waits for its time, so the shown frames stay evenly spaced even when a replay is
// slower or faster than usual.
double s_replay_sub[2] = {3.0e6, 3.0e6}, s_presentfn_ns = 1.0e6;
void present_replay(int sub, float alpha, bool blend, bool tick, uint64_t present_at = 0) {
    const int kind = (sub > 0 && sub < s_K) ? 0 : 1;
    if (present_at) {
        const double lead = s_replay_sub[kind] * 1.25 + 500000.0;
        if (static_cast<double>(present_at) > lead) wait_until(present_at - static_cast<uint64_t>(lead));
    }
    uint64_t t0 = now_ns();
    g_rt_reuse_geometry = sub > 0 && sub < s_K && !(s_dev_mode & 128);   // in-between frame: keep the real frame's RT geometry
    replay(alpha, blend);
    const uint64_t t1 = now_ns();
    s_replay_ns = s_replay_ns * 0.9 + static_cast<double>(t1 - t0) * 0.1;
    s_replay_sub[kind] = std::min(s_replay_sub[kind] * 0.8 + static_cast<double>(t1 - t0) * 0.2, 12.0e6);
    if (present_at) wait_until(present_at);
    g_interp_sub = sub;
    g_interp_present_tick = tick;
    const uint64_t tp = now_ns();
    {   // pacing: time between presents
        static uint64_t last = 0;
        if (last) {
            const double dt = static_cast<double>(tp - last) * 1e-6;
            st_dt_sum += dt; st_dt_sq += dt * dt; st_dt_n++;
            st_dt_max = std::max(st_dt_max, dt); st_dt_min = std::min(st_dt_min, dt);
        }
        last = tp;
    }
    dx_present_frame();
    s_presentfn_ns = std::min(s_presentfn_ns * 0.9 + static_cast<double>(now_ns() - tp) * 0.1, 4.0e6);
    g_rt_reuse_geometry = false;
    st_presents++;
    g_interp_sub = 0;
    g_interp_present_tick = true;
    double c = static_cast<double>(now_ns() - t0);
    s_cost_ns = s_cost_ns * 0.9 + c * 0.1;
}

void finish_frame() {   // after the replays: this frame becomes "previous", deferred deletes run
    s_prev2.swap(s_prev);
    s_prev.swap(s_cur);
    s_have_prev = true;
    s_recording = false;
    run_deferred();
}

void dispatch(int i) {
    const Spec &sp = s_spec[i];
    if (s_replaying || !s_active || sp.kind == K_NONE) { s_orig[i](); return; }
    if (sp.kind == K_PRESENT) {
        if (!s_recording || s_broken) {   // nothing recorded (or unreplayable): show the frame as drawn
            // (a second present before the end-of-frame step: the calls since the first one were drawn
            // directly, so drop the waiting frame and show this one)
            if (s_recording || s_pending) { s_pending = false; finish_frame(); }
            s_orig[i]();
            start_recording();
            return;
        }
        match_draws();
        s_recording = false;
        const bool hook_alive = s_last_hook_ns && now_ns() - s_last_hook_ns < 250000000ull;
        if (!hook_alive) {   // not in the main loop (boot / loading): present right away
            present_replay(0, 1.0f, false, true);
            finish_frame();
            start_recording();
        } else {
            s_pending = true;
        }
        g_eax = 0;
        g_esp += 4u + 4u * sp.nargs;
        return;
    }
    if (!s_recording) { st_outside += sp.kind == K_DRAW; s_orig[i](); return; }
    if (sp.kind == K_BEGIN_SB) { s_in_sb = true; s_orig[i](); return; }
    if (sp.kind == K_END_SB) { s_in_sb = false; s_orig[i](); return; }
    if (sp.kind == K_RESET) { s_broken = true; s_orig[i](); return; }
    if (s_in_sb || s_broken) { s_orig[i](); return; }

    Op op;
    op.m = static_cast<uint16_t>(i);
    op.nargs = sp.nargs;
    for (int a = 0; a < sp.nargs && a < 9; a++) op.args[a] = ARG(a);
    if (sp.kind == K_DEFER) {   // deleting something the recording may still use: after the replays
        s_deferred_calls.push_back(op);
        g_eax = 0;
        g_esp += 4u + 4u * sp.nargs;
        return;
    }
    uint32_t len[2];
    blob_specs(sp.meth, op.args, op.blob_arg, len);
    for (int b = 0; b < 2; b++) {
        if (op.blob_arg[b] < 0) continue;
        op.blob_len[b] = len[b];
        op.blob_off[b] = push_blob(GPTR(op.args[op.blob_arg[b]]), len[b]);
    }
    if (sp.kind == K_DRAW) record_draw(op, sp.meth);
    s_ops.push_back(op);
    if (sp.kind == K_DRAW || sp.kind == K_CLEAR || sp.kind == K_COPY) {   // drawn by the replays
        g_eax = 0;
        g_esp += 4u + 4u * sp.nargs;
        return;
    }
    s_orig[i]();
}

template <int I> void thunk(void) { dispatch(I); }
template <int... Is> constexpr std::array<Fn, sizeof...(Is)> make_thunks(std::integer_sequence<int, Is...>) {
    return {&thunk<Is>...};
}

}  // namespace

static const auto kThunks = make_thunks(std::make_integer_sequence<int, kMaxVt>{});

const ComEntry *dx_interp_wrap_vtable(const ComEntry *src, int n) {
    if (n > kMaxVt) return src;
    for (int i = 0; i < n; i++) {
        s_orig[i] = src[i].fn;
        s_wrapped[i] = src[i];
        const char *nm = src[i].name ? strstr(src[i].name, "::") : nullptr;
        nm = nm ? nm + 2 : "";
        for (const NameSpec &ns : kSpecs)
            if (!strcmp(nm, ns.name)) { s_spec[i] = {ns.kind, ns.meth, ns.nargs}; break; }
        if (src[i].fn && s_spec[i].kind != K_NONE) s_wrapped[i].fn = kThunks[static_cast<size_t>(i)];
    }
    return s_wrapped;
}

bool dx_interp_replaying(void) { return s_replaying; }
// The game reads back a render target mid-frame (CPU lock): the draws so far must really be on it.
// Draw the recording now and let the rest of this game frame draw directly (no in-betweens for it).
void dx_interp_flush_direct(void) {
    if (!s_active || !s_recording || s_broken || s_replaying || s_in_sb) return;
    replay(1.0f, false);
    s_broken = true;
    s_have_prev = false;
    st_flush++;
}
// A resource whose last reference goes away while a frame is recorded is freed after its replays.
bool dx_interp_defer_free(DxRes *r) {
    if (!s_active || (!s_recording && !s_pending)) return false;
    s_deferred_free.push_back(r);
    return true;
}
void dx_interp_buffer_lock(DxRes *b, uint32_t off, uint32_t len) {
    if (!s_active || !s_recording || s_in_sb || !b || !b->mem) return;
    if (off >= b->size) off = 0;
    if (!len || off + len > b->size) len = b->size - off;
    s_locks.push_back({b, off, len, push_blob(GPTR(b->mem + off), len)});
}
void dx_interp_buffer_unlock(DxRes *b) {
    if (!s_active || !s_recording || s_in_sb || !b || !b->mem) return;
    Op op;
    op.m = 0xFFFFu;
    op.buf = b;
    auto it = std::find_if(s_locks.rbegin(), s_locks.rend(), [b](const LockRange &l) { return l.b == b; });
    if (it != s_locks.rend()) {
        op.off = it->off; op.len = it->len; op.pre = it->pre;
        s_locks.erase(std::next(it).base());
    } else {
        op.off = 0; op.len = b->size; op.pre = push_blob(GPTR(b->mem), b->size);
    }
    op.post = push_blob(GPTR(b->mem + op.off), op.len);
    s_ops.push_back(op);
}

// End of a game frame (SH4's end-of-frame step, before it schedules the next frame).
// deadline = when this frame started (guest QPC ns), period = until the next one starts.
// k = frames to show per game frame (1 = off); cut = the camera jumped (don't blend).
double st_x_sum = 0, st_x_max = 0, st_p1_sum = 0, st_p2_sum = 0; uint32_t st_x_n = 0;
void dx_interp_tick_end(uint64_t deadline, uint64_t period, int k, bool cut) {
    s_last_hook_ns = now_ns();
    if (s_pending) {
        const double x = (static_cast<double>(s_last_hook_ns) - static_cast<double>(deadline)) * 1e-6;
        st_x_sum += x; st_x_max = std::max(st_x_max, x); st_x_n++;
    }
    k = std::clamp(k, 1, 8);
    if (s_pending) {
        s_pending = false;
        const int K = s_K;
        const bool blend = s_have_prev && !cut;
        bool ticked = false;
        for (int j = 1; j <= K; j++) {
            // shown at even steps through the frame period (finishing by the next game frame's start)
            const uint64_t at = deadline + period * static_cast<uint64_t>(j) / static_cast<uint64_t>(K) -
                                static_cast<uint64_t>(s_presentfn_ns);
            if (j < K && now_ns() + static_cast<uint64_t>(s_replay_sub[0]) > at + period / (2u * static_cast<uint64_t>(K))) {
                st_skipped++;   // too late for this in-between frame: show the real one on time instead
                s_replay_sub[0] *= 0.85;   // (no new measurement while skipping: one slow replay must not stick)
                continue;
            }
            present_replay(j, static_cast<float>(j) / static_cast<float>(K), blend, !ticked, at);
            (j == 1 ? st_p1_sum : st_p2_sum) += (static_cast<double>(now_ns()) - static_cast<double>(deadline)) * 1e-6;
            ticked = true;
        }
        finish_frame();
        if (getenv("SH4_LOG_INTERP") && (rt_frame % 30) == 0) {
            size_t matched = 0;
            for (const DrawRec &d : s_prev) matched += d.match >= 0;
            rt_log("SH4INTERP f=%d K=%d ops=%zu draws=%zu matched=%zu jumped=%u blob=%zuKB cost=%.2fms (replay %.2f) cut=%d presents=%u skipped=%u "
                   "outside=%u flush=%u upload=%lluKB/present per-present ms: draw %.2f state %.2f buf %.2f copy/clear %.2f", rt_frame, K, s_ops.size(), s_prev.size(), matched, st_jumped, s_blobs.size() >> 10,
                   s_cost_ns * 1e-6, s_replay_ns * 1e-6, cut ? 1 : 0, st_presents, st_skipped, st_outside, st_flush,
                   static_cast<unsigned long long>(st_presents ? (g_dx_upload_bytes >> 10) / st_presents : 0),
                   st_presents ? st_ns_draw * 1e-6 / st_presents : 0.0, st_presents ? st_ns_state * 1e-6 / st_presents : 0.0,
                   st_presents ? st_ns_buf * 1e-6 / st_presents : 0.0, st_presents ? st_ns_copy * 1e-6 / st_presents : 0.0);
            st_ns_draw = st_ns_state = st_ns_buf = st_ns_copy = 0;
            g_dx_upload_bytes = 0;
            {
                extern uint32_t g_dx_shader_compiles;
                if (g_dx_shader_compiles) rt_log("SH4INTERP shader compiles (ps*1000+vs) %u", g_dx_shader_compiles);
                g_dx_shader_compiles = 0;
            }
            if (st_dt_n) {
                const double m = st_dt_sum / st_dt_n;
                rt_log("SH4INTERP pacing ms: mean %.2f sd %.2f min %.2f max %.2f | hook at +%.2f (max %.2f) shown at +%.2f / +%.2f period %.2f est replay %.2f/%.2f present %.2f", m,
                       sqrt(std::max(0.0, st_dt_sq / st_dt_n - m * m)), st_dt_min, st_dt_max, st_x_n ? st_x_sum / st_x_n : 0.0, st_x_max,
                       st_x_n ? st_p1_sum / st_x_n : 0.0, st_x_n ? st_p2_sum / st_x_n : 0.0, static_cast<double>(period) * 1e-6,
                       s_replay_sub[0] * 1e-6, s_replay_sub[1] * 1e-6, s_presentfn_ns * 1e-6);
                st_x_sum = st_x_max = st_p1_sum = st_p2_sum = 0; st_x_n = 0;
            }
            st_dt_sum = st_dt_sq = st_dt_max = 0; st_dt_min = 1e9; st_dt_n = 0;
            st_presents = st_skipped = st_outside = st_flush = st_jumped = 0;
        }
    }
    // Turn on / off between frames only.
    const bool want = k > 1;
    if (want && !s_active) {
        s_active = true;
        s_have_prev = false;
        start_recording();
        rt_log("SH4INTERP on: %d frames per game frame", k);
    } else if (!want && s_active) {
        if (s_recording) {   // draws of a frame in progress were deferred: draw them now
            present_replay(0, 1.0f, false, true);
            finish_frame();
        }
        s_active = false;
        s_recording = false;
        s_prev.clear();
        s_prev2.clear();
        rt_log("SH4INTERP off");
        return;
    } else if (s_active && !s_recording) {
        start_recording();
    }
    s_K = k;
}
