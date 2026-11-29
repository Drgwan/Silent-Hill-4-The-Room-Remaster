# SH4: The Room remaster — porting plan

Fork of Silent Hill 3: Definitive Edition (GPL-3.0, by heather.masonn / kuriimusoftcake).
This project keeps the game-agnostic engine (recompiler pipeline, D3D8→D3D12 renderer,
upscalers, SDL3 input/audio, Win32 shims, installer) and replaces all SH3 game code with
new SH4-specific code. License stays GPL-3.0; original author credited.

## Phases
1. **Boot spike** — recompile SH4 exe with the pipeline, reach the title screen in the D3D12 renderer.
2. **De-SH3 the engine** — resolve every hardcoded SH3 address below (delete, generalise, or remap to SH4).
3. **Frame timing** — locate SH4's 30 Hz tick, decouple from render rate (fix attack-stance / final-boss bugs seen in old 60 FPS patches).
4. **Input** — SDL3 controller layer, live button prompts, fix triggers/right stick.
5. **Rendering** — 4K/widescreen, AA/DLAA, DLSS/FSR/FG, lighting & post.
6. **OTS camera** — exterior worlds + apartment first-person handling.
7. **Modern UI / Classic toggle**, `.ini` config, installer rebrand.
8. **SH4 fixes** — hauntings, stretched menus, PC-port bugs.

## SH3-specific code in the engine layers (78 fixed SH3 addresses)
Generic `MEM()` access through guest pointers is fine; the entries below are fixed SH3 VAs/functions.

- [ ] `src/d3d12/d3d12_device.cpp:386` — `uint32_t prev_flag = MEM32(0x0072BFD8u);`
- [ ] `src/d3d12/d3d12_device.cpp:435` — `uint32_t rt_tex[3] = {MEM32(0x0072BFC0u), MEM32(0x0072BFC4u), MEM32(0x0072BFC8u)};`
- [ ] `src/d3d12/d3d12_device.cpp:458` — `MEM32(0x0072BFD8u) = 0u;`
- [ ] `src/d3d12/d3d12_device.cpp:1076` — `uint32_t s0 = MEM32(0x0072BFC0u);`
- [ ] `src/d3d12/d3d12_device.cpp:1077` — `uint32_t s1 = MEM32(0x0072BFC4u);`
- [ ] `src/d3d12/d3d12_device.cpp:1079` — `if (MEM32(0x0072BFD8u) == 0u) return false;`
- [ ] `src/d3d12/d3d12_device.cpp:1081` — `uint32_t idx = MEM32(0x0072BFBCu) & 1u;`
- [ ] `src/d3d12/d3d12_device.cpp:1082` — `uint32_t scene_tex = MEM32(0x0072BFC0u + idx * 4u);`
- [ ] `src/d3d12/d3d12_device.cpp:1349` — `uint32_t h = MEM32(0x0712C100u);`
- [ ] `src/d3d12/d3d12_device.cpp:1352` — `if (h >= 0x00400000u && h < 0xF0000000u) {`
- [ ] `src/d3d12/d3d12_device.cpp:1356` — `if (model_va >= 0x00400000u && model_va < 0xF0000000u &&`
- [ ] `src/d3d12/d3d12_device.cpp:1357` — `work_va  >= 0x00400000u && work_va  < 0xF0000000u &&`
- [ ] `src/d3d12/d3d12_device.cpp:1358` — `bones_va >= 0x00400000u && bones_va < 0xF0000000u) {`
- [ ] `src/d3d12/d3d12_device.cpp:1401` — `memcpy(sv_cam_proj,  GPTR(0x0072C360u), 64);`
- [ ] `src/d3d12/d3d12_device.cpp:1402` — `memcpy(sv_cam_view,  GPTR(0x0072C3A0u), 64);`
- [ ] `src/d3d12/d3d12_device.cpp:1403` — `memcpy(sv_cam_view2, GPTR(0x0072C3E0u), 64);`
- [ ] `src/d3d12/d3d12_device.cpp:1404` — `memcpy(sv_cam_vp,    GPTR(0x0072C460u), 64);`
- [ ] `src/d3d12/d3d12_device.cpp:1405` — `uint8_t sv_vp_dirty = MEM8(0x0072C5B2u);`
- [ ] `src/d3d12/d3d12_device.cpp:1406` — `uint32_t sv_870818 = MEM32(0x00870818u), sv_87081C = MEM32(0x0087081Cu);`
- [ ] `src/d3d12/d3d12_device.cpp:1407` — `uint32_t sv_742944 = MEM32(0x00742944u);`
- [ ] `src/d3d12/d3d12_device.cpp:1408` — `uint32_t sv_dd0 = MEM32(0x07119DD0u), sv_dd4 = MEM32(0x07119DD4u), sv_dd8 = MEM32(0x07119DD8u);`
- [ ] `src/d3d12/d3d12_device.cpp:1410` — `MEM32(0x0086E6ECu), MEM32(0x0086E6F0u), MEM32(0x0086E6F4u), MEM32(0x0086E6F8u)`
- [ ] `src/d3d12/d3d12_device.cpp:1413` — `memcpy(sv_char_rctx, GPTR(0x00845660u), sizeof(sv_char_rctx));`
- [ ] `src/d3d12/d3d12_device.cpp:1419` — `if (rctx_va >= 0x00400000u && rctx_va < 0xF0000000u) {`
- [ ] `src/d3d12/d3d12_device.cpp:1420` — `memcpy(GPTR(0x00845660u), GPTR(rctx_va), sizeof(sv_char_rctx));`
- [ ] `src/d3d12/d3d12_device.cpp:1447` — `if (dst_bones >= 0x00400000u && dst_bones < 0xF0000000u && bone_cnt > 0u) {`
- [ ] `src/d3d12/d3d12_device.cpp:1453` — `for (uint32_t i = 0; i < bone_cnt && node >= 0x00400000u && node < 0xF0000000u; i++) {`
- [ ] `src/d3d12/d3d12_device.cpp:1498` — `uint32_t args[3] = {mat_va, 0x006C9980u, vec_va};`
- [ ] `src/d3d12/d3d12_device.cpp:1499` — `guest_call(0x0060BF50u, 3, args, 0);`
- [ ] `src/d3d12/d3d12_device.cpp:1649` — `memcpy(GPTR(0x0072C360u), P,  64);`
- [ ] `src/d3d12/d3d12_device.cpp:1650` — `memcpy(GPTR(0x0072C3A0u), V,  64);`
- [ ] `src/d3d12/d3d12_device.cpp:1651` — `memcpy(GPTR(0x0072C3E0u), V,  64);`
- [ ] `src/d3d12/d3d12_device.cpp:1652` — `memcpy(GPTR(0x0072C460u), VP, 64);`
- [ ] `src/d3d12/d3d12_device.cpp:1653` — `MEM8(0x0072C5B2u) = 0u;`
- [ ] `src/d3d12/d3d12_device.cpp:1696` — `guest_call(0x00439670u, 3, lt_args, 0);`
- [ ] `src/d3d12/d3d12_device.cpp:1699` — `guest_call(0x0045F5D0u, 4, dr_args, 0);`
- [ ] `src/d3d12/d3d12_device.cpp:1707` — `memcpy(GPTR(0x00845660u), sv_char_rctx, sizeof(sv_char_rctx));`
- [ ] `src/d3d12/d3d12_device.cpp:1708` — `memcpy(GPTR(0x0072C360u), sv_cam_proj,  64);`
- [ ] `src/d3d12/d3d12_device.cpp:1709` — `memcpy(GPTR(0x0072C3A0u), sv_cam_view,  64);`
- [ ] `src/d3d12/d3d12_device.cpp:1710` — `memcpy(GPTR(0x0072C3E0u), sv_cam_view2, 64);`
- [ ] `src/d3d12/d3d12_device.cpp:1711` — `memcpy(GPTR(0x0072C460u), sv_cam_vp,    64);`
- [ ] `src/d3d12/d3d12_device.cpp:1712` — `MEM8(0x0072C5B2u) = sv_vp_dirty;`
- [ ] `src/d3d12/d3d12_device.cpp:1713` — `MEM32(0x00870818u) = sv_870818;`
- [ ] `src/d3d12/d3d12_device.cpp:1714` — `MEM32(0x0087081Cu) = sv_87081C;`
- [ ] `src/d3d12/d3d12_device.cpp:1715` — `MEM32(0x00742944u) = sv_742944;`
- [ ] `src/d3d12/d3d12_device.cpp:1716` — `MEM32(0x07119DD0u) = sv_dd0;`
- [ ] `src/d3d12/d3d12_device.cpp:1717` — `MEM32(0x07119DD4u) = sv_dd4;`
- [ ] `src/d3d12/d3d12_device.cpp:1718` — `MEM32(0x07119DD8u) = sv_dd8;`
- [ ] `src/d3d12/d3d12_device.cpp:1719` — `MEM32(0x0086E6ECu) = sv_86e6[0];`
- [ ] `src/d3d12/d3d12_device.cpp:1720` — `MEM32(0x0086E6F0u) = sv_86e6[1];`
- [ ] `src/d3d12/d3d12_device.cpp:1721` — `MEM32(0x0086E6F4u) = sv_86e6[2];`
- [ ] `src/d3d12/d3d12_device.cpp:1722` — `MEM32(0x0086E6F8u) = sv_86e6[3];`
- [ ] `src/d3d12/d3d12_draw.cpp:136` — `uint32_t scene_a = g_xbox_mem_offset ? MEM32(0x0072BFC0u) : 0u;`
- [ ] `src/d3d12/d3d12_draw.cpp:137` — `uint32_t scene_b = g_xbox_mem_offset ? MEM32(0x0072BFC4u) : 0u;`
- [ ] `src/d3d12/d3d12_raytracing.cpp:450` — `uint32_t fl_ptr = MEM32(0x00848AF4u);`
- [ ] `src/d3d12/d3d12_raytracing.cpp:451` — `if (fl_ptr < 0x00400000u || fl_ptr >= 0xF0000000u) {`
- [ ] `src/d3d12/d3d12_raytracing.cpp:452` — `fl_ptr = MEM32(0x00848AF0u);`
- [ ] `src/d3d12/d3d12_raytracing.cpp:454` — `if (fl_ptr < 0x00400000u || fl_ptr >= 0xF0000000u) return;`
- [ ] `src/d3d12/d3d12_raytracing.cpp:471` — `px = MEMF(0x008983E0u); py = MEMF(0x008983E4u); pz = MEMF(0x008983E8u);`
- [ ] `src/d3d12/d3d12_raytracing.cpp:472` — `dx = MEMF(0x008983D0u); dy = MEMF(0x008983D4u); dz = MEMF(0x008983D8u);`
- [ ] `src/d3d12/d3d12_shader.cpp:1539` — `if ((MEM32(0x070E66A0u) & ((1u << 2) | (1u << 6))) != 0u) m |= 256u;`
- [ ] `src/d3d12/d3d12_shader.cpp:1547` — `uint8_t ftype = MEM8(0x00897E38u);`
- [ ] `src/d3d12/d3d12_shader.cpp:1548` — `float fcurt = MEMF(0x00897E2Cu);`
- [ ] `src/d3d12/d3d12_shader.cpp:1561` — `if ((MEM32(0x070E66A0u) & ((1u << 2) | (1u << 6))) != 0u) return false;`
- [ ] `src/d3d12/d3d12_shader.cpp:1616` — `uint32_t cur_room = g_xbox_mem_offset ? MEM32(0x00897E48u) : 0u;`
- [ ] `src/d3d12/d3d12_shader.cpp:1617` — `uint8_t cur_stage = g_xbox_mem_offset ? MEM8(0x070E66D9u) : 0u;`
- [ ] `src/d3d12/d3d12_shader.cpp:1620` — `uint32_t cur_cam_type = g_xbox_mem_offset ? MEM32(0x0712C750u) : 0u;`
- [ ] `src/d3d12/d3d12_shader.cpp:1641` — `memcpy(cur_p, GPTR(0x0072C360u), 64);`
- [ ] `src/d3d12/d3d12_shader.cpp:1643` — `memcpy(cur_v, GPTR(0x0072C3E0u), 64);`
- [ ] `src/d3d12/d3d12_shader.cpp:1646` — `memcpy(cur_v, GPTR(0x0072C3A0u), 64);`
- [ ] `src/d3d12/d3d12_upscaler.cpp:1509` — `uint32_t scene_a = MEM32(0x0072BFC0u);`
- [ ] `src/d3d12/d3d12_upscaler.cpp:1510` — `uint32_t scene_b = MEM32(0x0072BFC4u);`
- [ ] `src/d3d12/d3d12_upscaler.cpp:1536` — `uint32_t scene_a = MEM32(0x0072BFC0u);`
- [ ] `src/d3d12/d3d12_upscaler.cpp:1537` — `uint32_t scene_b = MEM32(0x0072BFC4u);`
- [ ] `src/runtime/rt_core.cpp:831` — `rt_log("Starting Silent Hill 3 guest WinMainCRTStartup (0x00662A6E)...");`
- [ ] `src/runtime/win32_kernel.cpp:1060` — `SH3_WINAPI(k32_GetModuleHandleA, "GetModuleHandleA", 1) { return ARG(0) ? 0x0F000000u : 0x00400000u; }`
- [ ] `src/runtime/win32_user.cpp:685` — `uint32_t bb_w = MEM32(0x0072C780u);`
- [ ] `src/runtime/win32_user.cpp:686` — `uint32_t bb_h = MEM32(0x0072C784u);`

## SH3 game layer (replaced entirely, kept only as reference)
- `src/game/game_hooks.cpp`, `definitive_edition.cpp`, `definitive_ui.cpp`, `game_config.h`
- `scripts/recomp/observed_seeds.txt`, `seeds.py`, `fix_functions.py`, `apply_hooks.py`, `scripts/ghidra/ExportSh3Info.java`

## UI / installer art
All SH3 artwork (Konami renders, SH3 screenshots, SH3 logo/icon) was removed and replaced with original
SH4-themed art at the same resolutions, generated by `assets/src/make_ui_art.py` (README art: `make_art.py`):

| Slot | File | Size |
| --- | --- | --- |
| Title screen | `assets/title_bg.png` (chained 302 door) | 1920x1080 |
| Options menu | `assets/options_bg.png` (peephole view) | 1920x1080 |
| Save/Load background | `assets/save_bg.jpg` (blurred red diary) | 1920x1080 |
| Save/Load overlay | `assets/save_overlay.png` (21-spoke ritual circle, RGBA) | 1920x1080 |
| Warning screen | `assets/warning_bg.png` (hole in the wall) | 1920x1080 |
| Boot splash | `assets/sh4r_splash_4k.png` | 3840x2160 |
| In-game logo | `assets/sh4r_logo.png` (RGBA) | 1400x361 |
| Installer | `installer/assets/installer_bg.jpg`, `sh4r_logo.png`, `sh4r.ico` | 1080x565 / 256 |

`konami_4k.png` / `kcet_4k.png` boot splashes stay gitignored (local-only), as upstream.

