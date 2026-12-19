// Silent Hill 4: The Room - native FMV playback.
//
// SH4 plays its cutscene movies (movie\m_00.pac .. m_13.pac, MPEG-1 program streams with MP2 audio)
// through DirectShow with a custom renderer that writes each frame into one of two 640x480
// A8R8G8B8 textures the game created (0x00ECB190/94). The game's own movie loop (0x00412CA0) asks
// the player which texture holds the newest frame, draws it, reads the playback position, and
// handles skipping and fades. DirectShow is not available here, so this file replaces SH4's small
// player class (object at 0x00ECB1AC) with the same interface backed by pl_mpeg (MIT, phoboslab) for
// demuxing + MPEG-1 video and minimp3 (CC0, lieff) for the MPEG-1 Layer I audio:
//
//   0x00413880 open(player, path)      stdcall  -> HRESULT    (manual override, manual_overrides.c)
//   0x004131C0 set_texture_bits(player, bits*) cdecl (ignored: we Lock/Unlock the textures)
//   0x00413130 set_volume(player, hundredths_dB) cdecl
//   0x00413090 run(player)             stdcall  -> HRESULT
//   0x004130A0 stop(player)            stdcall  -> HRESULT
//   0x00413110 ended(player)           stdcall  -> 1 when the movie finished
//   0x00413170 ready_texture(player, timeout) cdecl -> 0/1, -1 = no frame yet
//   0x00413150 position(player)        cdecl    -> double seconds (x87 ST0)
//   0x00413B10 release(player)         stdcall  (wrapped: our cleanup, then SH4's)
#include <cstdio>
#include <cstdlib>
#include <cstdlib>
#include <cstring>
#define PL_MPEG_IMPLEMENTATION
#include "../third_party/pl_mpeg/pl_mpeg.h"
#define MINIMP3_IMPLEMENTATION
#include "../third_party/minimp3/minimp3.h"   // SH4's movie audio is MPEG-1 Layer I (pl_mpeg only does Layer II)

#include "game_config.h"
#include "../runtime/rt.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

// Dev: SH4_MUTE silences movie audio too (test runs).
static float mv_mute() { static const float m = std::getenv("SH4_MUTE") ? 0.0f : 1.0f; return m; }
extern uint64_t g_dev_present_ns;   // d3d12_device.cpp (dev pacing stats)
extern uint64_t g_dev_peek_ns;      // win32_user.cpp

namespace {

struct Movie {
    uint32_t player = 0;          // SH4 player object this movie belongs to
    plm_t *plm = nullptr;
    SDL_AudioStream *audio = nullptr;
    uint32_t lock_va = 0;         // guest scratch for D3DLOCKED_RECT
    int cur = 1;                  // texture holding the newest frame
    bool have_frame = false, new_frame = false;
    bool running = false, ended = false, audio_failed = false;
    Uint64 start_ns = 0, paused_ns = 0;
    double last_time = 0.0;
    float gain = 1.0f;
    int w = 0, h = 0;
    plm_demux_t *ademux = nullptr;   // second demuxer over the same file: audio packets only
    std::vector<uint8_t> abuf;       // undecoded audio bytes
    mp3dec_t mp3{};
    bool audio_eof = false;
    double audio_lead_silence = 0.0;
    int a_hz = 0, a_ch = 0;
    std::vector<uint8_t> bgra;    // last decoded frame
} g_mv;

void on_video(plm_t *, plm_frame_t *frame, void *) {
    int w = static_cast<int>(frame->width), h = static_cast<int>(frame->height);
    g_mv.w = w; g_mv.h = h;
    g_mv.bgra.resize(static_cast<size_t>(w) * h * 4);
    plm_frame_to_bgra(frame, g_mv.bgra.data(), w * 4);
    for (size_t i = 3; i < g_mv.bgra.size(); i += 4) g_mv.bgra[i] = 0xFF;
    g_mv.new_frame = true;
}

// Keep ~0.4 s of decoded audio queued on the SDL stream.
void feed_audio(void) {
    if (!g_mv.ademux || g_mv.audio_failed) return;
    for (int guard = 0; guard < 256; guard++) {
        if (g_mv.audio && g_mv.a_hz > 0) {
            int ahead = static_cast<int>(0.4 * g_mv.a_hz) * g_mv.a_ch * 2;
            if (SDL_GetAudioStreamQueued(g_mv.audio) >= ahead) return;
        }
        // Decode every complete frame we have.
        bool produced = false;
        while (!g_mv.abuf.empty()) {
            short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
            mp3dec_frame_info_t info{};
            int n = mp3dec_decode_frame(&g_mv.mp3, g_mv.abuf.data(), static_cast<int>(g_mv.abuf.size()), pcm, &info);
            if (!info.frame_bytes) break;
            g_mv.abuf.erase(g_mv.abuf.begin(), g_mv.abuf.begin() + info.frame_bytes);
            if (n <= 0) continue;
            if (!g_mv.audio) {
                SDL_InitSubSystem(SDL_INIT_AUDIO);
                SDL_AudioSpec spec{SDL_AUDIO_S16, info.channels, info.hz};
                g_mv.audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
                if (!g_mv.audio) { g_mv.audio_failed = true; rt_log("FMV: no audio device (%s)", SDL_GetError()); return; }
                g_mv.a_hz = info.hz; g_mv.a_ch = info.channels;
                SDL_SetAudioStreamGain(g_mv.audio, mv_mute() * g_mv.gain * std::clamp(g_sh3_config.master_volume, 0.0f, 1.0f));
                // Audio starts a little after the first video frame: pad with silence.
                size_t pad = static_cast<size_t>(g_mv.audio_lead_silence * info.hz) * info.channels;
                if (pad) { std::vector<short> z(pad, 0); SDL_PutAudioStreamData(g_mv.audio, z.data(), static_cast<int>(pad * 2)); }
                if (g_mv.running) SDL_ResumeAudioStreamDevice(g_mv.audio);
                else SDL_PauseAudioStreamDevice(g_mv.audio);
                rt_log("FMV: audio MPEG-1 layer %d, %d Hz, %d ch, starts +%.2f s", info.layer, info.hz, info.channels,
                       g_mv.audio_lead_silence);
            }
            SDL_PutAudioStreamData(g_mv.audio, pcm, n * info.channels * 2);
            produced = true;
            if (g_mv.a_hz > 0 && SDL_GetAudioStreamQueued(g_mv.audio) >= static_cast<int>(0.4 * g_mv.a_hz) * g_mv.a_ch * 2) return;
        }
        if (g_mv.audio_eof) return;
        // Need more bytes: pull audio packets.
        plm_packet_t *pk = plm_demux_decode(g_mv.ademux);
        if (!pk) { g_mv.audio_eof = true; return; }
        if (pk->type == PLM_DEMUX_PACKET_AUDIO_1) g_mv.abuf.insert(g_mv.abuf.end(), pk->data, pk->data + pk->length);
        (void)produced;
    }
}

void close_movie(void) {
    if (g_mv.audio) { SDL_DestroyAudioStream(g_mv.audio); g_mv.audio = nullptr; }
    if (g_mv.plm) { plm_destroy(g_mv.plm); g_mv.plm = nullptr; }
    if (g_mv.ademux) { plm_demux_destroy(g_mv.ademux); g_mv.ademux = nullptr; }
    if (g_mv.lock_va) { gfree(g_mv.lock_va); g_mv.lock_va = 0; }
    uint32_t keep_player = 0;
    g_mv = Movie{};
    g_mv.player = keep_player;
}

double elapsed_s(void) {
    if (!g_mv.running) return g_mv.paused_ns * 1e-9;
    return static_cast<double>(SDL_GetTicksNS() - g_mv.start_ns) * 1e-9;
}

Uint64 g_fmv_lock_ns = 0, g_fmv_unlock_ns = 0, g_fmv_ended_ns = 0;   // dev pacing stats (SH4_LOG_FMV)
// Copy the newest decoded frame into SH4's texture `idx` (scaled to the texture size).
bool upload(int idx) {
    uint32_t tex = MEM32(0x00ECB190u + 4u * static_cast<uint32_t>(idx));   // SH4's two movie textures
    if (!tex || g_mv.bgra.empty()) return false;
    if (!g_mv.lock_va) g_mv.lock_va = galloc(16);
    uint32_t vtbl = MEM32(tex);
    uint32_t lock_args[5] = {tex, 0u, g_mv.lock_va, 0u, 0u};
    const Uint64 tl0 = SDL_GetTicksNS();
    if (static_cast<int32_t>(guest_call(MEM32(vtbl + 0x40u), 5, lock_args, 1)) < 0) return false;
    g_fmv_lock_ns += SDL_GetTicksNS() - tl0;
    int32_t pitch = static_cast<int32_t>(MEM32(g_mv.lock_va));
    uint32_t bits = MEM32(g_mv.lock_va + 4u);
    const int tw = 640, th = 480;
    if (bits && pitch >= tw * 4) {
        uint8_t *dst = static_cast<uint8_t *>(GPTR(bits));
        for (int y = 0; y < th; y++) {
            int sy = std::min(g_mv.h - 1, y * g_mv.h / th);
            uint32_t *row = reinterpret_cast<uint32_t *>(dst + static_cast<size_t>(pitch) * y);
            const uint32_t *src = reinterpret_cast<const uint32_t *>(g_mv.bgra.data() + static_cast<size_t>(sy) * g_mv.w * 4);
            if (g_mv.w == tw) memcpy(row, src, tw * 4);
            else for (int x = 0; x < tw; x++) row[x] = src[std::min(g_mv.w - 1, x * g_mv.w / tw)];
        }
    }
    uint32_t unlock_args[2] = {tex, 0u};
    const Uint64 tu0 = SDL_GetTicksNS();
    guest_call(MEM32(vtbl + 0x44u), 2, unlock_args, 1);
    g_fmv_unlock_ns += SDL_GetTicksNS() - tu0;
    return true;
}

void pump(void) {
    if (!g_mv.plm || !g_mv.running || g_mv.ended) return;
    double t = elapsed_s();
    double dt = t - g_mv.last_time;
    if (dt > 0.0) {
        plm_decode(g_mv.plm, std::min(dt, 0.25));
        g_mv.last_time = t;
    }
    feed_audio();
    if (plm_has_ended(g_mv.plm)) {
        bool audio_done = !g_mv.ademux || g_mv.audio_failed ||
                          (g_mv.audio_eof && (!g_mv.audio || SDL_GetAudioStreamQueued(g_mv.audio) <= 0));
        if (audio_done) g_mv.ended = true;
    }
}

struct Guard {   // keep the interrupted guest state intact around our guest calls
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, seh_ebp, fp_top, fp_cc;
    double fp[8];
    int fp_cmp, df;
    Guard() {
        eax = g_eax; ebx = g_ebx; ecx = g_ecx; edx = g_edx; esi = g_esi; edi = g_edi; ebp = g_ebp;
        seh_ebp = g_seh_ebp; memcpy(fp, g_fp_stack, sizeof(fp));
        fp_top = g_fp_top; fp_cmp = g_fp_cmp; fp_cc = g_fp_cc; df = g_df;
    }
    ~Guard() {
        g_eax = eax; g_ebx = ebx; g_ecx = ecx; g_edx = edx; g_esi = esi; g_edi = edi; g_ebp = ebp;
        g_seh_ebp = seh_ebp; memcpy(g_fp_stack, fp, sizeof(fp));
        g_fp_top = fp_top; g_fp_cmp = fp_cmp; g_fp_cc = fp_cc; g_df = df;
    }
};

inline uint32_t arg(int i) { return MEM32(g_esp + 4u + 4u * static_cast<uint32_t>(i)); }
inline void ret_stdcall(int nargs) { g_esp += 4u + 4u * static_cast<uint32_t>(nargs); }
inline void ret_cdecl(void) { g_esp += 4u; }
inline bool ours(uint32_t player) { return g_mv.plm && player && player == g_mv.player; }

}  // namespace

// Called from the manual override of 0x00413880. Returns an HRESULT.
extern "C" uint32_t sh4_movie_open(uint32_t player, uint32_t path_va) {
    char host[1024];
    const char *gpath = path_va ? static_cast<const char *>(GPTR(path_va)) : "";
    rt_path(gpath, host, sizeof(host));
    // Replacement movies: <game>\remaster\movie\m_NN.pac is played instead of movie\m_NN.pac when present
    // (same MPEG-1 program-stream format; the original files stay untouched).
    {
        const char *base = gpath;
        for (const char *p = gpath; *p; p++)
            if (*p == '\\' || *p == '/') base = p + 1;
        char rel[300], alt[1024];
        snprintf(rel, sizeof(rel), "remaster\\movie\\%s", base);
        rt_path(rel, alt, sizeof(alt));
        if (*base && GetFileAttributesA(alt) != INVALID_FILE_ATTRIBUTES) {
            rt_log("FMV: using replacement %s", alt);
            snprintf(host, sizeof(host), "%s", alt);
        }
    }
    close_movie();
    plm_t *plm = plm_create_with_filename(host);
    if (!plm || !plm_probe(plm, 5000 * 1024)) {
        rt_log("FMV: cannot open %s (%s)", gpath, host);
        if (plm) plm_destroy(plm);
        return 0x80004005u;   // E_FAIL: SH4 then skips the movie
    }
    g_mv.player = player;
    g_mv.plm = plm;
    plm_set_loop(plm, 0);
    plm_set_video_decode_callback(plm, on_video, nullptr);
    plm_set_audio_enabled(plm, 0);
    if (plm_get_num_audio_streams(plm) > 0) {
        plm_buffer_t *ab = plm_buffer_create_with_filename(host);
        if (ab) {
            g_mv.ademux = plm_demux_create(ab, 1);
            double vstart = plm_demux_get_start_time(g_mv.ademux, PLM_DEMUX_PACKET_VIDEO_1);
            double astart = plm_demux_get_start_time(g_mv.ademux, PLM_DEMUX_PACKET_AUDIO_1);
            plm_demux_rewind(g_mv.ademux);
            if (vstart >= 0.0 && astart >= 0.0) g_mv.audio_lead_silence = std::clamp(astart - vstart, 0.0, 2.0);
            mp3dec_init(&g_mv.mp3);
            feed_audio();   // decode ahead now so sound starts together with the picture
        }
    }
    rt_log("FMV: playing %s (%dx%d, %.2f fps, %.1f s, %d audio stream(s))", gpath, plm_get_width(plm), plm_get_height(plm),
           plm_get_framerate(plm), plm_get_duration(plm), plm_get_num_audio_streams(plm));
    return 0;
}

// 0x004131C0 set_texture_bits(player, void *bits[2])  cdecl
extern "C" void sub_004131C0(void) {
    // SH4 passes the locked pixel pointers of its two textures (its DirectShow renderer wrote into
    // them directly). We upload through Lock/Unlock on the textures instead, so nothing to store.
    ret_cdecl();
}

// 0x00413130 set_volume(player, hundredths of a dB; -10000 = silent)  cdecl
extern "C" void sub_00413130(void) {
    uint32_t player = arg(0);
    int32_t vol = static_cast<int32_t>(arg(1));
    if (ours(player) && g_mv.audio) {
        float g = (vol <= -10000) ? 0.0f : powf(10.0f, static_cast<float>(vol) / 2000.0f);
        g_mv.gain = g;
        SDL_SetAudioStreamGain(g_mv.audio, mv_mute() * g * std::clamp(g_sh3_config.master_volume, 0.0f, 1.0f));
    }
    ret_cdecl();
}

// 0x00413090 run(player)  stdcall
extern "C" void sub_00413090(void) {
    uint32_t player = arg(0);
    if (ours(player) && !g_mv.running) {
        g_mv.start_ns = SDL_GetTicksNS() - g_mv.paused_ns;
        g_mv.running = true;
        if (g_mv.audio) SDL_ResumeAudioStreamDevice(g_mv.audio);
    }
    g_eax = 0;
    ret_stdcall(1);
}

// 0x004130A0 stop(player)  stdcall
extern "C" void sub_004130A0(void) {
    uint32_t player = arg(0);
    if (ours(player)) {
        if (g_mv.running) g_mv.paused_ns = SDL_GetTicksNS() - g_mv.start_ns;
        g_mv.running = false;
        if (g_mv.audio) { SDL_PauseAudioStreamDevice(g_mv.audio); SDL_ClearAudioStream(g_mv.audio); }
    }
    g_eax = 0;
    ret_stdcall(1);
}

// 0x00413110 ended(player) -> 1 when playback completed  stdcall
extern "C" void sub_00413110(void) {
    uint32_t player = arg(0);
    const Uint64 te0 = SDL_GetTicksNS();
    if (ours(player)) pump();
    g_fmv_ended_ns += SDL_GetTicksNS() - te0;
    g_eax = (ours(player) && g_mv.ended) ? 1u : 0u;
    ret_stdcall(1);
}

// 0x00413170 ready_texture(player, timeout) -> texture index with the newest frame, -1 = none yet  cdecl
extern "C" void sub_00413170(void) {
    uint32_t player = arg(0);
    int32_t result = -1;
    if (ours(player)) {
        Guard guard;
        pump();
        static const bool log_fmv = getenv("SH4_LOG_FMV") != nullptr;   // dev: playback pacing per second
        static uint32_t st_calls = 0, st_up = 0;
        static Uint64 st_t0 = 0, st_in = 0, st_last = 0, st_gap_max = 0;
        const Uint64 tin = SDL_GetTicksNS();
        if (st_last && tin - st_last > st_gap_max) st_gap_max = tin - st_last;
        st_calls++;
        if (g_mv.new_frame) {
            int next = g_mv.cur ^ 1;
            if (upload(next)) { g_mv.cur = next; g_mv.have_frame = true; result = next; st_up++; }
            g_mv.new_frame = false;
        }
        st_in += SDL_GetTicksNS() - tin;
        st_last = SDL_GetTicksNS();
        if (log_fmv) {
            const Uint64 now = SDL_GetTicks();
            if (!st_t0) st_t0 = now;
            if (now - st_t0 >= 1000u) {
                rt_log("FMVSTAT t=%.1f video=%.2f uploads=%u ready_calls=%u lock=%.1f unlock=%.1f in_ready=%.1f present=%.1f ms max_gap=%.1f ms ended=%.1f peek=%.1f ms",
                       elapsed_s(), plm_get_time(g_mv.plm), st_up, st_calls, g_fmv_lock_ns * 1e-6, g_fmv_unlock_ns * 1e-6, st_in * 1e-6,
                       g_dev_present_ns * 1e-6, st_gap_max * 1e-6, g_fmv_ended_ns * 1e-6, g_dev_peek_ns * 1e-6);
                st_up = st_calls = 0; st_t0 = now; g_fmv_lock_ns = g_fmv_unlock_ns = 0; st_in = 0; g_dev_present_ns = 0; st_gap_max = 0; g_fmv_ended_ns = 0; g_dev_peek_ns = 0;
            }
        }
        else if (g_mv.ended || static_cast<int32_t>(arg(1)) > 0) result = g_mv.cur;   // like SH4's renderer:
        // -1 = "no new frame yet" (SH4 sleeps 2 ms and asks again, which paces the movie); once
        // its retry count runs out (timeout > 0) the current texture is drawn again.
    }
    g_eax = static_cast<uint32_t>(result);
    ret_cdecl();
}

// 0x00413150 position(player) -> double seconds in ST0  cdecl
extern "C" void sub_00413150(void) {
    uint32_t player = arg(0);
    double pos = 0.0;
    if (ours(player)) {
        pos = g_mv.ended ? 1.0e6 : std::min(elapsed_s(), plm_get_time(g_mv.plm) + 0.05);
    }
    g_fp_top = (g_fp_top + 7) & 7;
    g_fp_stack[g_fp_top] = pos;
    ret_cdecl();
}

// 0x00413B10 release(player)  stdcall: drop our decoder, then SH4's own cleanup (its COM slots are null).
extern "C" void sub_00413B10_gen(void);
extern "C" void sub_00413B10(void) {
    uint32_t player = arg(0);
    if (ours(player)) {
        rt_log("FMV: closed (t=%.1f s)", elapsed_s());
        close_movie();
    }
    sub_00413B10_gen();
}
