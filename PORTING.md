# SH4: The Room remaster — porting plan

Fork of Silent Hill 3: Definitive Edition (GPL-3.0, by heather.masonn / kuriimusoftcake).
This project keeps the game-agnostic engine (recompiler pipeline, D3D8→D3D12 renderer,
upscalers, SDL3 input/audio, Win32 shims, installer) and replaces all SH3 game code with
new SH4-specific code. License stays GPL-3.0; original author credited.

## Phases
1. ✅ **Boot spike** — recompile SH4 exe with the pipeline, reach the title screen in the D3D12 renderer.
2. ✅ **De-SH3 the engine** — resolve every hardcoded SH3 address below (delete, generalise, or remap to SH4).
3. **Frame timing** — locate SH4's 30 Hz tick, decouple from render rate (fix attack-stance / final-boss bugs seen in old 60 FPS patches).
4. **Input** — SDL3 controller layer, live button prompts, fix triggers/right stick.
5. **Rendering** — 4K/widescreen, AA/DLAA, DLSS/FSR/FG, lighting & post.
6. **OTS camera** — exterior worlds + apartment first-person handling.
7. **Modern UI / Classic toggle**, `.ini` config, installer rebrand.
8. **SH4 fixes** — hauntings, stretched menus, PC-port bugs.
9. **Gameplay additions** (each an option, original behaviour kept as the default where it changes the game):
   - **Flashlight** — light cone from Henry's chest, toggle key / button, works in the dark worlds.
   - **Portable radio** — static that rises as enemies get close, like SH1-3.
   - **Classic inventory** — carry every item (no item box trips back to Room 302).
   - **Melee combat** — block, dodge, lock-on, and swinging weapons while walking / strafing.

## Status
- **Boot milestone reached:** `sh4r.exe` loads the GOG `SILENT HILL 4.exe`, plays the Konami/KCET logos and
  the intro movie, and reaches the main menu on the D3D12 renderer. No crashes; save/registry untouched.
- Run (dev): `build\release\sh4r.exe "D:\Silent Hill 4"`. Env: `SH3_WINDOWED=1`, `SH4_RUN_UNFOCUSED=1`
  (keep running without focus), `SH3_SHOT=<dir>` (+`SH3_SHOT_EVERY=N`) frame dumps, `SH4_TRACE=1` (huge log).
  Also `SH3_KEYS="27:S+0.15,29:Return"` scripted keys (seconds:key+hold; the real keyboard is ignored while
  set), `SH4_OPEN_OPTIONS=1` opens the HD options at launch, `SH4_DUMP_FRAMES=600,900` + `SH4_DUMP_DIR`
  dump guest .data/.bss (0x5D5000-0xFDE000) for memory diffing. SH4 menus use W/S, not the arrow keys.
- **HD options menu (SH3:DE style):** `src/game/sh4_hd_options.cpp` is the SH3:DE options screen ported
  verbatim, with every SH3 game-memory access redirected to private storage (no SH4 memory is touched).
  Opens from the title screen's **Options** (wrapper on the title tick `0x00528A50`; cursor `0x00655198`,
  items `0x00655138`, item state 5 = Options) and from the HD pause menu (no hotkey). All rows are live. Rows this PC can't use are shown "Unavailable" with the reason in the footer
  (no DLSS/FSR/Frame Gen/Reflex/DXR support, Windows HDR off, OTS-only camera settings, keybinds in Classic).
  GENERAL → **Original Game Options** (title only) opens SH4's own options screen.
- **FMV playback (native).** SH4 played `movie\m_00..13.pac` (MPEG-1 PS, 640x480 29.97 fps, MPEG-1 **Layer I**
  48 kHz audio) through DirectShow with a renderer writing into two 640x480 textures (`0x00ECB190/94`); the movie
  loop `0x00412CA0` asks for the ready texture, draws it and checks position/skip (SkipDemo = Escape). The player
  class (object `0x00ECB1AC`) is replaced in `src/game/sh4_movie.cpp`: open `0x00413880` (manual override), run
  `0x00413090`, stop `0x004130A0`, ended `0x00413110`, volume `0x00413130`, position `0x00413150` (ST0),
  ready texture `0x00413170` (-1 paces the loop like the original renderer), texture bits `0x004131C0`, release
  `0x00413B10`. Video: pl_mpeg; audio: minimp3 (pl_mpeg only decodes Layer II) through an SDL3 stream.
  **Replacement movies:** `<game>\remaster\movie\m_NN.pac` is played instead of `movie\m_NN.pac` when present
  (same MPEG-1 PS format; Layer I or II audio). The originals are never touched. The current pack is 640x480
  anamorphic 16:9 (no letterbox bars), 30 fps, MP2 audio. Dev: `SH4_LOG_FMV=1` logs FMVSTAT pacing per second,
  `SH4_TEST_MOVIE=<id>:<s>` plays a movie N seconds into gameplay.
  **FMV pacing pitfall:** the HD-texture id hash used to read each movie frame back from the write-combined upload
  ring (~60 ms per frame, movies ran at ~6 FPS). Uploads convert into system memory first, and textures re-filled
  every frame skip the hash.
- Hooks: `scripts/recomp/apply_hooks.py` renames wrapped functions to `sub_X_gen` (last step of the lift).
- **Shader cache keys must have no padding.** `PsKey`/`PsoKey` had implicit padding bytes; the caches hash and
  compare raw bytes, so a garbage padding byte made a pixel shader miss the cache about once a frame - a fresh
  HLSL compile (~5 ms) every frame, in the normal game too, and the main cause of uneven 60 FPS pacing with DLAA.
  Explicit `pad_` members + `static_assert(has_unique_object_representations_v)`. First-time compiles still
  hitch (~50 ms each, a few per new area): a disk shader cache would remove that.
- **Game frame rate: real 60 FPS logic (option 30 / 60; frame generation gives 120).** SH4 reads its
  rate from `0x005D5248` (set to 30 by device init; `0x0055AE50` rate, `0x0055AE60` frame time) and paces the
  main loop with QPC period `0x00610DDC` = freq (`0x013DC398`) / rate; both are set in the end-of-frame wrapper
  `0x0055ABF0`. Most systems (walking, cutscenes, fades) already scale with the rate; the 30-only per-frame steps
  (turning, controller, boot splash) are scaled via `sh4_frame_step_scale` (apply_hooks FRAME_STEP_PATCHES).
  **Fades:** 63 callers of the fade start `0x00565CB0(target, step)` pass step = `0x80 / rate`, which is 0 above
  128 FPS, so the fade update `0x00565CD0` (value `0x0137F98C` -> target `0x0137F990` by step `0x0137F988`) never
  finished and the world stayed black behind the text. The wrappers apply the exact `128 / rate` through a
  fractional accumulator. Verified at 144 and 240: opening text over the room, Room 302 gameplay visible;
  movement/turning/story timing match 30. With VSync the rate is capped to the monitor refresh.
  **Item pickups (frozen Henry):** four player-action functions compare Henry's animation frame with a target
  computed from the rate, `rate == 30 ? 28 : round(rate * 0.9333 - 0.49)` (`0x005306E0`, `0x00537C30`,
  `0x00540110`; `0x0053C250` uses `rate * 0.7`). The animation clock keeps the original speed, so at 60 the
  target became frame 56, which the pickup animation (action 79 at player `+0x214`) never reaches: picking up
  ammo left Henry standing with no control (`0x00537C30` waits forever). The rate wrapper `0x0055AE50` returns
  30 to these call sites; the floor pickup `0x00540110` grabs on `frame == 28`, which lasts two game frames at
  60, so it is edge-triggered (only the frame that enters 28, read with the game's `0x00417F50`). Found by a
  recomp scan for bodies calling both the rate getter and the anim-frame getter: those four are all of them.
  Hidden repro (world 2 room 7 ammo, `scratch/ammo_stat.sh`): stuck 2/4 with `SH4_ANIMRATE_ORIG=1` (old
  behaviour), 0/15 with the fix.
  **Objects on 30 Hz ticks:** the object dispatcher `0x00553850` runs handlers that step per frame with
  per-frame constants (street pedestrians `0x0054CD90`, enemies `0x00492C00` / `0x0049BAE0`: ~2x fast at 60
  when run every frame) only on 30 Hz ticks. Between ticks the drawn node is moved ahead along its last
  motion: models via `+0x408`; characters via their root transform node `[obj+0x30]` (draw object inside the
  object, no parent; bone 0 hangs off it). An enemy's root node is written later in the tick frame, not
  inside its handler, so its motion is sampled on the next frame. The true position is restored before the
  next tick (game logic never sees the drawn one). Characters are drawn ahead only by the part of the last
  tick's motion the tick before shared (projection, 0..1): at starts, turns and reversals (dog lunges) a full
  step threw the body past where the next tick put it and snapped back. Subway dogs (`0x00492C00`, room 2:5,
  hidden runs): drawn/logic path 0.69 at 30, 0.94 with the full step at 60, 0.84 now; logic lunges equal at
  30 and 60. Dev: `SH4_NO_CHAR_SMOOTH`, `SH4_T30_FULL_AHEAD`, `SH4_LOG_T30`.
  **All enemies (and bosses) as in the 30 FPS game:** every enemy type spawns through one table,
  `0x00615348 + type * 16` = {update, init, draw, free} (`0x00470050`, spawn `0x0045C280`). The enemy code is
  mixed: most of it steps by the enemy frame step `0x00614FF0` (= 1 / rate, set by `0x0045E830`), some of it
  per frame. So every update handler in the table runs on 30 Hz ticks, and during a tick (and at spawn) the
  rate `0x005D5248` and the enemy step `0x00614FEC/FF0/FF4` read their 30 FPS values. Ticking alone halved the
  dt-driven ones (subway ghost flight 90 -> 45 per 1/30 s). Verified per type, one room each (16 types found by
  a room sweep of worlds 2-8), 30 vs 60, 3 runs each: animation x1.6 -> x0.93, steps x4.6 -> x0.87, bursts
  x1.9 -> x1.07; the rest within run-to-run noise. Bosses (world 9) are in the same table but were not
  reachable from a hidden test. Dev: `SH4_TICK30_ENEMIES=0` (off); scratch `roomsweep.sh`, `typesweep.sh`.
  **Character animation clocks:** the motion tree (`0x0055B530`) steps its anims with `0x004184D0`
  (time += speed), `0x00418480` (time += delta, synchronized walk/run blends) and fades with `0x00419620`,
  once per frame with no rate check: Henry's walk/run cycle played 2x at 60 (sliding feet). Wrappers scale
  the steps by 30 / rate (full step inside 30 Hz tick handlers). Props via sgAnime `0x004192A0` (subway
  escalators) likewise. Verified: walk 1.15 Hz / run 1.56 Hz and attack 1.8 s at 30 and 60, enemy speed
  equal at 30 and 60. Cutscenes (`0x00560860`, step 30 / rate) were already correct.
  Bosses verified at 60 (final boss: same walk speed, attack rate and pistol hits as at 30).
- **DLSS / DLAA size check.** NGX only accepts DLAA when render size == output size (DLSS: render <= output);
  otherwise it reports success but writes nothing (black screen). The upscaler now skips DLSS/DLAA in those
  cases (e.g. a windowed 1280x720 test window with a 2560x1440 game). Dev: `SH4_SL_VERBOSE=1` puts NGX's own
  reasons in `sl.log`.
- **Ray tracing (Graphics -> Ray Tracing: AO / Reflections / Path Tracing).** SH4 draws the world straight into the
  backbuffer, so the inherited scene-composite hook never fires; the RT pass now also runs at present time on the
  backbuffer before the upscaler (`d3d12_device.cpp`). Geometry capture already works for SH4's vertex shaders
  (CPU evaluation of the VS position + inverse view-projection): Room 302 gives ~31k triangles from ~21 draws.
  Two SH4 fixes: reversed-Z depth (flag bit 0x1000, shaders linearize `1 - d`) and world scale (`kWS = 0.1` in
  `rt_trace_cs.hlsl`, `0.01` per unit in `rt_composite_cs.hlsl`: SH4 is ~100 units/m, SH3 ~1000). Verified with
  `dx12_rt_debug=2` (AO view shows the room geometry correctly) and A/B frames. Flashlight Shadows stays locked
  (no flashlight in SH4). Dev: `SH4_LOG_RT=1` logs why a frame skipped RT and per-pass triangle counts.
- **Languages (Options -> Language, ini `sh4_language`).** SH4's text language is option byte `0x01091AE1`
  (1 English, 2 French, 3 German, 4 Italian, 5 Spanish; the config loader `0x00524630` resets other values to 1).
  `data\message_*_<b|f|g|i|s>.bin` are picked by it; `message_common_eu`, `item_msg`, `memo_msg` load at boot,
  area files on area load, so a change needs a restart for all text. Applied in the `0x00524320` wrapper (the
  remaster's value wins when a save loads; a change in SH4's own screen is adopted). Verified FR/DE/IT/ES intro.
  **Arabic** (`sh4_language=9`) = English + the Al-Hulm Al-Mutajaddid translation files: `open_guest_file`
  asks `sh4_redirect_data_path`, which serves any `data\X` that exists under `languages\arabic\data\X`
  (13 files: the `_b` messages, `message_common_eu`, `fontdata_kr`). Their patched exe only carries unrelated
  gameplay tweaks (mouse invert, default gamma), so it is not needed. Verified: intro text in Arabic, joined
  letters, right-to-left. `scripts/install_arabic.ps1` downloads their official archive into that folder.
  Removed SH3:DE leftovers that wrote SH3 addresses into SH4 memory (`0x00BCC098..A0` gamma,
  `0x00BCC1AA`, the boot-time SH3 option push).
- **HD texture replacement (`d3d12_texreplace.cpp`).** When the top mip of a 2D texture is uploaded
  (`upload_subresource`), its rows are hashed (FNV-1a 64 over the converted/BC rows + size + D3D format) into
  `DxRes::tex_hash`. If `<game>\remaster\textures\<id>.png` exists it is loaded once (WIC -> RGBA8 texture)
  and drawn instead (`DxRes::hd_srv`, used by `prepare_draw`); UVs are normalised, so any resolution works.
  `SH4_TEX_DUMP=1` writes every texture >= 64x64 to `remaster\texture_dump\<id>.png` (BC1/2/3 decoded).
  Verified: a 1024x1024 replacement for the memo background (`5d8962f8856ddc5c`) shows in game.
  Screen textures found so far: memo screen background `5d8962f8856ddc5c` (one 512x512 image stretched to the
  screen); map: per-area floor-plan sheet (Subway: `70a0be44ba4f5fc1`, white + lines, tinted paper-coloured when
  drawn), symbols `a90f15ed9836b883`, font `f80bc0feaddf646c`, film grain `85e7a89a215b2c8c` (post effect).
  The map is drawn once into a render target and re-presented, so there are no draws while it is open.
  Dev: `SH4_TEX_LOG=1` logs uploads; `SH4_DRAWTEX_AT=0` logs the textures of every draw for 90 frames after
  the Map key (M) is pressed.
- **HD font (`d3d12_hdfont.cpp`, `scripts/font/`).** SH4 draws all its own text (intro text, subtitles, messages,
  memos, item names) from one 512x512 glyph sheet filled at run time: each letter is decoded from
  `data\fontdata_kr.bin` (European fonts 0/1, 32/26 px; Arabic translation replaces the file) by `0x00556BC0` into
  a 26x34 slot of a 4-bit image at `0x01237208` (19x15 slots, slot cache `0x0125BBC8`, lookup `0x00556F40`), then
  converted through the font palette and uploaded as A8R8G8B8. The sheet changes with every new letter, so it is
  recognised on upload (every pixel's alpha = palette alpha of its 4-bit value) and each slot is hashed (FNV-1a
  over the 26x34 nibbles); changed slots are redrawn into a 2048x2048 sheet from `remaster\font\hd_font.bin`
  (every glyph of both font files, 4x with Real-ESRGAN `realesr-general-x4v3` via the upscale MCP). Unknown slots
  fall back to bilinear; never-written slots are value 15 (font init fills 0xFF). The HD sheet is always sampled
  linear + mips. Setting `hd_font=0` or env `SH4_HD_FONT_OFF=1` uses the game's own sheet.
  Rebuild the data: `python scripts/font/font_sheets.py <work>` (decodes, de-duplicates, writes 1024px sheets +
  glyphs.json), upscale `<work>\sheets` to `<work>\up_general`, then `build_hd_font.py <work> general
  "<game>\remaster\font\hd_font.bin"`. The file is derived from Konami's font: it stays in the game folder, not
  the repo. Decoder pitfall: the code->offset table ends where the first glyph's data starts (0x1D9C codes in
  the original file, 0x1BD8 in the Arabic one); reading past it decodes glyph data as offsets (noise glyphs).
  Verified: New Game intro text pixel-identical in layout and smoother, Arabic intro joined and clean.
- **HDR output (`src/d3d12/d3d12_hdr.cpp`, Display -> HDR, off by default).** HDR10 swapchain (R10G10B10A2, PQ,
  BT.2020). Everything keeps drawing SDR into stand-in buffers handed out as `g_dx.sc_buffers`; after the HD UI one
  pass converts to the real buffer: SDR picture at paper white (default 200 nits), highlight expansion only where
  a pixel is bright (knee 0.55, max(luma, colour) blend) AND brighter than its surroundings (16-tap ring average),
  up to the peak (display's MaxLuminance by default). A copy taken right before ImGui marks UI pixels (never
  expanded). Frame generation: DLSS-G/FSR-FG get the swapchain format and an HDR10 HUD-less copy. Switching =
  ResizeBuffers with the new format + SetColorSpace1 (also when the window moves to an SDR monitor). Verified
  hidden: mapping matches SDR exactly below the knee (mean 5.3 vs 5.3 nits), lamps/tubes boosted, HD title UI
  untouched, HUD-less == presented frame with DLSS-G on, on/off toggles live. Dev: `SH4_HDR_FORCE=1`,
  `SH4_SHOT_HDR=1` (raw hdr_*.r10, decode with hdrdec.py), `SH4_HDR_DEBUG=1` (expansion/UI mask view),
  `SH4_HDR_FLIP_FRAMES=a,b`. Not seen on a real HDR screen by me - user check.
- **PS2 comparison (PCSX2, user's own disc + BIOS).** Harness: `Tools\sh4dev\work\ps2drv.py` runs a portable
  PCSX2 2.8.2 (`Tools\pcsx2`, software renderer, muted) on an invisible Windows desktop and takes keys/screenshot
  commands from a file (`ps2step.py` = one step + brightened preview). Save states: title, nightmare start, Room 302
  wake-up. PAL disc: Cross = K confirm, Circle = L back. PS2 brightness option (default 5) adds +16 to the picture;
  at default the PS2 nightmare matches the plain PC render (percentiles within a few levels).
- **Film grain at PS2 strength (wrapper `sub_00567040`).** Screen effects per world come from table `0x00611F90`
  (12 bytes: grain, dust, flicker, wave, blur; alt table `0x00612030`; world 10 forces all), eased into
  `0x00FCA120..128` by `0x00432FE0` and drawn by `0x00432F60`: grain/dust `0x00567040(mode, a)` (mode 1 halves a:
  world 1 = 0x20 -> 0x10), flicker `0x00565A00`, blur `0x00565C30` (colour 0x808080, a <= 0x80), wave `0x00568080`
  (0x80808080 colours). The values are on the PS2 0x80 = 1.0 alpha scale and the PC port feeds them to D3D as
  /255, so the grain (a black RGB / noise-alpha 128x128 texture, 40x30 cells) was half as strong as on the PS2.
  Measured in the nightmare bedroom: grain-only frame-to-frame change PS2 0.64, PC 0.42, doubled 0.73. The wrapper
  doubles `a` (`SH4_GRAIN_PC=1` = old strength). Flicker/blur/wave use the same scale but only run in scripted
  events and world 10 - not compared against the PS2 yet, left unchanged. `SH4_LOG_GRAIN=1` logs the draw.
- PS2 reference positions: PS2 player struct at EE `0x0045CDC0` (same layout as PC: +0x40 x, +0x48 z, +0x84 yaw;
  Room 302 coordinates are identical to PC). `Tools\sh4dev\work\ps2nav.py pos|face|goto` reads it from a fresh
  slot-1 save state (zip, eeMemory.bin zstd) and steers Henry. Bathroom (room 3) is a fixed look-around spot at
  (0, -19.6, 15.5) on both versions - the cleanest A/B view. Room 302 colours at PS2 default brightness: blacks
  lifted (5th percentile 16 vs 8) and highlights softer (99th 97 vs 117) than the plain PC render.
- Full-game PS2 tour: `Tools\sh4dev\work\ps2warp.py` writes the PC-identical warp request into a PCSX2 save state
  (EE 0x0045D680 = PC 0x00FD5A90: +0x10 requested world, +0x14 entry; entry 0 does nothing on both), `ps2tour.py`
  loads them in turn, `pctour.sh` does the same warps on PC, `tourmatch.py` pairs the shots. Results across worlds 2-7
  (20 well-matched views): PS2 = 7.5 + 0.93 x PC (0..255) - a raised black level, no missing lights or fog; the water
  prison fall streak blur is drawn at the same strength. Option `ps2_black_level` (default off) applies the fit.
- Screen effects 0x00432F60: strengths come from the per-world table 0x00611F90 (PS2 0x00362CF0, identical
  values: only grain is set; dust/flicker/wave/blur are 0 in every world) or from event setters 0x00432EE0 (ghost
  damage 0x0053A1C0, 0x00538E90 ...) and the unused world 10. PS2 targets EE 0x006E59B8, current +0x10;
  `ps2fx.py` forces them in a save state, dev keyfile `fx g d f w b` on PC. Measured: flicker 0x00565A00 is half
  strength on PC (alpha on the 0x80 scale, no conversion in its quad draw 0x00566240) -> doubled like the grain;
  blur 0x00565C30 is already converted by 0x005637A0 (the port's PS2->D3D colour helper, x2 clamp) - unchanged;
  wave shows no visible change on either version.
- SH4's Brightness setting (0x005212E0, value 0x01091AEC: one byte per channel = gamma x10, default 0x0F0F0F = 1.5)
  only fed IDirect3DDevice8::SetGammaRamp, which the remaster ignored. `sh4_game_brightness` (default on) recovers g
  from the ramp and applies g/1.5 in the final pass, so the default picture is unchanged and the slider works.
- The original PC brightness option (`0x01091AEC`, per-channel gamma byte/10, applied by `0x005212E0` through
  SetGammaRamp) does nothing in the remaster (`dev_SetGammaRamp` is a stub); brightness is the HD Gamma option.
- **Photo mode (`src/game/sh4_photo.cpp`, pause menu item).** Wraps the per-frame step runner `0x004EF980`: in
  photo mode it applies our camera through SH4's own view setters (`0x0055BE90` matrix at `0x00FD5AC0`,
  `0x0055BE50` FOV, `0x0055BDF0`) and runs only the DRAW steps of the play table `0x0062BC78`: `0x004F0990,
  0x004EF640, 0x004EF660, 0x004EF670, 0x004EF900` (Henry), `0x004EF6D0` (room + monsters), `0x004EF6F0,
  0x0052AF60, 0x004EF760, 0x004F09E0, 0x004EF940`; skipped: camera `0x004EF7C0`, player/input `0x004EF870/880`,
  `0x004F81B0`, menus `0x004F9110`. Two frames 1 s apart are identical (nothing moves); found with the dev
  `SH4_PHOTO_STEPSETS` bisection. The exit key reaches SH4 as "pause": the HD pause resumes at once within 30
  frames of leaving. PNG via WIC from the frame before the HD UI. Dev: `SH4_PHOTO_TEST`, `SH4_PHOTO_EYE`,
  `SH4_LOG_PHOTO`.
- **Anisotropic filtering:** already in (Graphics -> Anisotropic Filtering, 16x, on by default) - A/B in Room 302
  differs in ~4,000 px at 1366x768 (walls at an angle).
- **Audio mixer (`src/audio/dsound8_sdl3.cpp`).** SH4 plays its sound through a few DirectSound buffers: per-scene
  48 kHz stereo streams (`demo\*.sh4`, compressed: scene music, ambience and the DIALOGUE mixed together), 22050 Hz
  mono effect/ambience buffers (`sound\sound.pac`, plain WAVs; flags 0x2C0), 32000 / 14962 / 16374 Hz menu sounds and
  11025 Hz stereo scripted clips (`sound\seq*.pac`). The mixer used to output 44.1 kHz with nearest-sample
  stepping (the 48 kHz dialogue streams lost/duplicated samples) and hard clipping. Now: 48 kHz output (scene
  streams play 1:1), 16-tap windowed-sinc resampling for the other rates, peak limiter (0.92, 150 ms release) +
  soft knee. Cynthia scene (2:1, hidden A/B): same loudness, energy above 16 kHz 3x lower. Dev: `SH4_AUDIO_NEAREST=1`
  (old mixer), `SH4_AUDIO_DUMP=<file>` (final mix, raw f32), `SH4_DSB_DUMP=<dir>` (per buffer), `SH4_LOG_DSB=1`.
  Voices are not on their own channel, so a voice-only volume needs dialogue separation.
- **HD maps.** The game folder gets 14 map sheets (every floor of worlds 2-8, found by a hidden run that opens
  the map in every room with `SH4_TEX_DUMP=1`; map sheets = white RGB with the drawing in alpha). The 4K PS2
  pack's map sheets turned out to be soft 4x upscales (grey, blurry pencil lines when zoomed in), so the line
  art is the original PC alpha upscaled x8 with RealESRGAN anime6b (x4 then x2, 4096 px, max alpha kept); the
  paper (`a90f15ed`) and symbols sheet stay from the pack. The zoom hint's wide letter spacing is the game's
  own layout (same with `SH4_HD_FONT_OFF=1`).
- **Texture text (`remaster\textures\<id>.png`).** OCR (PaddleOCR MCP) over the 201 dumped textures the HD pack
  does not cover found 5 with real writing: subway signage sheet `10d905733c0be807`, CAUTION tape
  `2c025ed44c76ef6a`, newspaper stand `44a632b81d8ddf61`, the "Don't go Out!!" note `6b5068d30e6178ce`, a small
  card `c390c01d42e00c04`; upscaled 4x (alpha clamped to the original range) and installed.
- **HD boot warning.** Boot splash `0x00518E30` (wrapped): slide `0x0108FA90` (0 Konami, 1 KCET, 2 warning), sub-states
  1 fade-in / 2 hold / 3 fade-out, fade `0x0108F990` (0..128). Slide 2 is drawn as `assets/warning_bg.png` + the
  warning text (SH3:DE disclaimer style) under SH4's own fade; skipping still works natively.
- **HD Save/Load screen.** SH4 still runs the screen; the HD layer draws it (Draco's `save_bg`, slot list,
  details pane, prompts, Yes/No modal, status messages) from the same data and feeds mouse input back:
  - Slot list input `0x00570F30` (mode in EAX): 30 slots, cursor `*(0x013D1AB0 + mode*4)`, first visible row
    `*(0x013D1A5C + mode*4)`. Records at `0x0107C1A0 + mode*0x5E4 + 0x10 + slot*0x30` (`+0x10` status 7 = used,
    `+0x12` location, `+0x14` play time in 1/30 s, `+0x24` difficulty, `+0x2C` number of saves).
  - In-game save task `0x00571130` (sub-state = word at task+0x410): 7 list, 149/150 overwrite prompt, 120-122/300
    saving, 153/154 saved, 200 delete prompt, 201/202/302 deleting, 203/204 deleted. Yes/No input `0x00570590`
    (cursor `0x013D1A00`, 0 Yes / 1 No; call sites: `0x00571619` overwrite, `0x005717D8` delete).
  - Title load (state 4, sub 2, `0x00571B40`): 1-7 list, 100-300 loading, 301-998 loaded.
  - SH4's own menu-mouse flags (`0x005FF270/74`, rect hit tests `0x00405760`) are muted around the list/prompt input
    while the HD screen is up; clicks are sent as Return/Escape taps. Saves live in `save\sh4.sav` (encrypted).
  - Dev: `SH4_DEV_SAVE=<seconds>` runs the Room 302 notebook save event (`0x004CCDC0`), `SH4_LOG_SAVE=1` logs phases.
- **Rebindable controls (Modern Controls = On).** Keyboard/mouse: the 15 SH3:DE binding slots carry SH4
  actions (forward, back, strafe L/R, turn L/R, attack/action, action, ready weapon, run, evade, items, map,
  look behind, memos); `sh4_controls_remap_keyboard` translates them to SH4's own `input.ini` KB_* keys each
  poll (the ini key `sh4_keybinds=1` marks SH4 defaults; older inis get them once). Controller: the 11 pad
  slots map to SH4's DirectInput buttons (`input.ini` Pad_* = 0x3n80 -> button n) in `sh4_controls_remap_pad`;
  in first person the left stick strafes (SH4 MoveLeft/Right buttons) and the right stick turns/looks through
  the same path as the mouse; Run is click-to-toggle. Modern Controls = Off restores SH4's original input.
- **PC port fixes** (research credit: ThirteenAG's SH4 FusionFix):
  - Hardware class: this GOG build jumps over the CheckSpec code (`0x0041464B`), leaving CPU class `0x00ED4F40`
    and video memory `0x00ED4F58` at 0 (weakest PC: Realtime Shadow defaulted off in `0x00524470`, reduced
    paths in `0x00409A30` / `0x00412360`, short resolution list in `0x004025B0`). `game_init` sets 4 / 256 MB.
  - Stereo: sound init `0x0056E010` seeds the applied-mode cache `0x013D6658` with 1, so `0x0056C420(mode)`
    never applied a saved Stereo setting; the wrapper resets the cache to -1 after init.
  - Cutscene Borders option: `0x004F4870` draws the bar sprites when `0x01079C24` / `0x01079B8C` are set; with
    the option off they are cleared for that call.
  - Safe mode (crash marker in the registry) is already neutralised by the runtime's registry layer.
  - Proportional sticks: `0x00407480(turn*, move*, camX*, camY*)` returns SH4's analog action words already
    thresholded (on/off), so Henry only stood or ran. With Modern Controls its wrapper writes the left stick's
    real deflection (radial deadzone) during gameplay; first person keeps the stick X for strafing.
- **SH4 settings in the HD menu.** SH4's options live at `0x01091AD0` (system data of `sh4.sav`, loaded by
  `0x00524470`, applied by `0x00524320`): BGM `0x01091ADD` / SE `0x01091ADE` (0..10, applied with
  `0x0056D3A0` / `0x0056C470`(vol*0.1)), Sound `0x01091ADF`, language `0x01091AE1` (1 = English), subtitles
  `0x01091AE2` (read live via `0x00525480`). Music/SFX/Subtitles rows write these; the ini copy is re-applied
  whenever SH4 reloads its settings, and changes made in SH4's own options screen (`0x00526BE0`) are adopted.
  Vibration is a remaster rumble scale (Off/Soft/Normal/Hard) in `do_rumble`.
- **HD title screen.** Title state `0x0052A760` (sub-state 2 fade-in, 3 menu, 4 leaving, 100/101 fade-out; next
  state `0x00655280`, fade `0x0109289C` 0..128) calls menu tick `0x00528A50` (sub-state 0 build, 1 main list from
  `0x00655138`, 2 New Game difficulty Easy/Normal/Hard). Both wrapped. With UI Style = Definitive the HD title
  (`assets/title_bg.png`, logo, "press any key", glow menu, prompts) draws over SH4's title and drives SH4's own
  menu: cursor via `0x00552490(menu 0x01092920, idx)`, confirm/cancel as synthesized presses; like SH4 on any key,
  a background animation is skipped first (`0x00528A10` idle check, `0x005288B0` skip). Continue is greyed when no save exists (`0x013D1A30`).
- **HD pause menu (Escape / Start in game).** SH4's in-game menu dispatcher `0x004F9110` runs screen 2 (pause)
  as tick `0x004F8E90` + draw `0x004F8A30` (wrapped). Cursor `0x0107BF68` (0 Resume, 1 Options, 2 Map,
  3 Scrap Book, 4 Quit To Title), screen `0x0107BF54`, play mode `0x00FD5C20` (2 = paused). With UI Style =
  Definitive the native text isn't drawn; the HD pause (SH3:DE look) takes input and runs the chosen item through
  SH4's own tick with a synthesized confirm (`0x005FF28C/2BC`). Quit uses the native dialog result
  (`0x0108CF60`=4, `0x0108CF90`=0). UI Style = Classic keeps SH4's original pause. Options opens the HD options.
- Recompiler coverage: `0x004F0FC0` (return-to-title callback) and `0x004C1EC0` were only reachable through
  pointers; seeded in `observed_seeds.txt`. `scripts/recomp/find_missing_callbacks.py` lists such candidates.
- **DLSS / DLAA / FSR / Frame Generation / Reflex: working in-game.** Pieces:
  - Game state: SH4 state stack depth `0x01236D48`, states `0x01236D4C[15]`; level 0 = 1 boot, 3 title, 6 game
    (`ga::kGameState`, in-game value 6).
  - Camera: view `0x00F4E720`, GPU projection `0x00F4E760` (written by `0x004272E0`). SH4 is vertex-shader only
    (never calls SetTransform). Projection is **reversed-Z** (near 50 → depth 1, far 40000 → depth 0, ZFUNC
    GREATEREQUAL); the engine now detects that (`temporal.depth_reversed`) and tells DLSS/FSR/FSR-FG.
  - SH4 draws the 3D world straight into the backbuffer (unlike SH3's off-screen scene RT), so DLSS/FSR runs at
    present time on the backbuffer + depth + motion vectors (`dx_upscaler_on_scene_composite_out`), output at the
    displayed viewport size. `0x012E7C40` is a post-effect copy, not the scene.
  - Resolution: game presets (640x480 … 3840x2160) — requested index `0x00610DD4`, applied `0x00610DD8`, size
    `0x005D524C/50`; the per-frame loop `0x004148E0` resets the device when they differ (verified: Reset to
    2560x1440, game renders natively and is presented to the window). SH4 also keeps the preset in its option
    byte `0x01091AF0` (applied by `0x005242A0` from `0x00524320`), so the HD row writes both and the ini
    (`sh4_res_preset`) wins when SH4 reloads its settings. First run picks the largest preset that fits the desktop.
  - Widescreen Hor+: projection `0x0041CB60` from the camera object (+0x40 FOV, +0x44 zoom, +0x48 vertical/
    horizontal extent ratio, +0x4C/+0x50 near/far, dirty bit 0 of +0x280), built per frame by `0x00429DF0`.
    For wide presets SH4 sets zoom = (4/3)/aspect (zooms out both ways); the `0x00429DF0` wrapper scales
    +0x48 by the same factor so the vertical view matches 4:3 and only the sides widen (measured: equal
    object height at 4:3 and 16:9; 1366x768/1920x1080/2560x1440 frame identically). Dev log `SH4_LOG_PROJ=1`.
  - Picture proportions (`aspect_fix`, Display -> Picture Proportions, default Correct): SH4's camera setup
    `0x0041D600` returns the view ratio +0x48 = 0.78125 (4:3, same as the PS2 camera) or 0.5825 when its resolution
    byte `0x01091AF0` >= 2. Since the preset is stored in that byte (all 16:9 presets are >= 2), the Hor+ wrapper
    scaled the already-wide 0.5825 a second time: the whole 3D view was ~1.34x too tall (PS2 bathroom tiles
    45x49 px vs ours 48x63; 48x48 after the fix). The wrapper now starts from 0.78125. Shoulder camera keeps its
    on-screen height (it solves the vertical FOV from P[5]); its horizontal view is now the true slider angle.
    Stretched = old look. PS2 camera object found in PCSX2 RAM: fov 0.9599, zoom 1, ratio 0.7812, near 50.
  - Dev logging: `SH4_LOG_STATE=1`, `SH4_LOG_STATS=N`, `SH4_LOG_XF=N` (D3D calls during frame N).
  - Not yet: MSAA, ray tracing (shaders assume standard depth), HUD-less input for DLSS (HUD is in the same buffer).

- **Modern mouse & keyboard + OTS camera** (`src/game/sh4_controls.cpp`, option Camera Mode, on by default).
  - Room 302 (world `0x00FD5A90` = 1, first person): mouse yaw/pitch go into the player rotation (`[player+0x84]`
    yaw, `[player+0x80]` pitch; player `0x00FD5BA0`) inside SH4's own turn step, pitch clamped against the view
    pitch `0x01083510`. A/D strafe, Q/E turn, LMB = action, RMB = ready weapon.
  - Third-person worlds: every camera publishes through `0x004F7080(mat)` -> camera world matrix `0x00FD5B00`
    (rows right / up (Y down) / forward / eye); the render camera is built from it later, so the OTS matrix is
    written right after each publish. Collision uses SH4's segment cast `0x00561CD0(seg, out)` (returns the hit
    plane n.xyz + w). Movement is natively relative to the render camera (2D-type input `0x0052F260` returns the
    heading struct read by the turn steps `0x00534590/0x00534620`); WASD sets an 8-way heading there, with smooth
    body turning, and readying the weapon turns Henry to the camera direction. Right stick turns the camera.
  - Dev: `SH4_LOG_CTRL=1`, `SH4_TEST_MOUSE="t0:dur:dx/s:dy/s;..."`, `SH4_WARP=world,entry` (2 = subway).
  - **Fight stance + free aim** (shoulder camera). Player struct is static at `0x010A0F20` (HP float +0x08,
    attack multiplier? +0x0C, action state +0x214 = `0x010A1134`: 1 raise, 2 aimed, 3 shot, 10 empty, lock-on
    target +0x23C = `0x010A115C`, its kind +0x240 (`0x00537AA0(target)`), weapon item id +0x244 =
    `0x010A1164`: 0x10 pistol, 0x11 revolver, 0x12 steel pipe; equip = `0x00544DF0` (eax = character
    index, arg = id), menu path `0x005450E0`; stance facing +0xA4, copied into the body yaw +0x84 every frame).
    - Stance keys: SH4's own stance walks with forward/back and SIDE-STEPS with its TURN keys (its side keys
      are the quick dodge), so A/D press the turn keys while the weapon is readied. The OTS heading override
      (`0x0052F260`) is skipped in the stance - steering it to the camera turned S into "walk forward".
    - Facing: `sh4_free_aim_frame` turns +0xA4/+0x84 toward the camera yaw (gun always; melee when nothing is
      locked).
    - Targets: characters from `[0x00FCEFC0]`, next `[c+0x408]+0x2C`, pos +0x10, type +0x20 (10 = dog), state
      +0x3C. SH4's search `0x005415E0(mode)` picks the NEAREST valid enemy (range² 2.56e6 gun / 6.4e5 melee,
      validity `0x00541250(eax=char, range², mode)`; mode 2/3 skip its facing cone; line of sight inside).
      Wrapped: gun = the enemy the camera ray passes through (vertical cylinder, ~2° assist), else none;
      melee = nearest valid enemy within 50° of the camera. Every frame with a gun the lock follows the
      crosshair; with melee the lock is re-picked when it leaves the cone. All re-acquisitions (aim
      `0x0053CDA0`, shot `0x0053CF60`, others) call `0x005415E0`, so nothing bypasses it.
    - Crosshair: `sh4_options.cpp` (ImGui HUD pass), option Aim Crosshair (`modern_hud`), gun + aiming only.
    - Framing matched to Silent Hill 2 remake footage (`s_rig` in `sh4_controls.cpp`; dev keyfile `rig d s p ad as ap`):
      walking / melee / empty hands: boom 290, shoulder 110, pivot 315 - Henry left of centre, waist up; gun aim:
      boom 230, shoulder 170, pivot 330 - head and shoulder at the left edge, target centre. Defined at 75/62 deg
      FOV; the boom dollies with the FOV slider so Henry keeps his size. Follow lag capped at 12 units (a longer
      trail made him shrink while walking). Melee ready stance +12 % distance.
    - Facing converges on the crosshair point (the locked enemy, else where the camera ray hits a wall, max
      3000 units), not parallel to the camera - the camera sits right of Henry, so the gun pointed left of
      the target.
  - **SH4 frame mode** `0x00FD5C20` picks the per-frame step table `0x0062BD00[mode]` (run by `0x004EF980`):
    0 = normal play (room camera `0x004EF7C0`), 1 = scripted moment (event camera `0x004EF7F0`: item
    close-ups, ghost attacks; real cutscenes also set the letterbox flags), 2 = a message waiting for a button
    (no camera step; closed with SH4's KB_Enter, so E / LMB press Enter in mode 2). The shoulder camera keeps
    its view through modes 1 and 2 without the letterbox (republished on the event view `0x0055BE90` calls),
    and the "8 s without control" hand-over counts from the end of the message / moment (refreshed in the
    end-of-frame hook - no camera step runs in mode 2). First-person detection also requires the game camera
    to look the way Henry faces (a fixed camera 90 units from his head flicked the OTS off for a frame).
    - Verified (hidden runs, user's save, subway room 5 dogs): lock only when the ray is on a dog, shots fire
      with or without a target, Henry's yaw tracks the camera, W/S/A/D in the stance = forward/back/left/right
      for pipe and pistol. Not verified: damage only to the crosshair enemy (enemy HP field unknown), pad.
  - Dev: `SH4_LOG_AIM=1` (per-candidate ray test + search callers), `SH4_KEYFILE=<path>` (append "L+2",
    "mouse 0.5 400 0", "equip 10" (weapon id only, model stays), "warp 2 5", "chars" while the game runs;
    used with SH3_KEYS).
- **Modern lighting** (Graphics -> MODERN LIGHTING):
  - Per-pixel lighting: SH4's lit vertex shaders (skinned world pos in r0, normal in r1, point lights c22-24 /
    c25-27, directional c14-16 / c18-20, material c8 / c9) also output P / N to oT6 / oT7 and the pixel shader
    re-evaluates the same lighting per pixel. Detection must ignore the generic `oT6 = oT7 = float4(0,0,0,1)`
    init line (checking for any "oT6" silently disabled it). Log: `SH4PPL lit vertex shader #n`. Dev A/B `SH4_NO_PPL`.
  - Bloom (`d3d12_bloom.cpp`, ini `dx12_bloom` 0 / 0.5 / 1 / 2): runs at the first 2D draw after the 3D world
    (same point as the in-place AA, so under SH4's grain / effects / HUD). SH4 is dark LDR, so the bright pass is
    relative: luma above k x the 1/32-scale local average (plus a floor), 6-level 13-tap down / tent up chain,
    soft-shouldered additive composite. Dev: `SH4_NO_BLOOM`, `SH4_BLOOM_GAIN`, `SH4_BLOOM_DEBUG` (shows the buffer).
  - RT room-light shadows: SH4's point light c22 (world space, c24 = falloff, range = -x/y) is collected per frame
    from the lit draws; the light used by the most draws (sticky while still used) goes to RT light slot 3 for soft
    shadows (RT Light Shadows / Path Tracing) and path-traced bounce. Dev `SH4_LOG_RT`.
  - Film Grain toggle (ini `dx12_film_grain`): SH4's grain = the first 2D draw into the backbuffer after the 3D
    world (FVF 0x144, triangle list, 128x128 texture, alpha blend). Off removes what frame generation smears.
    Dev `SH4_LOG_POST2D` lists the post-3D backbuffer draws.

## Engine ↔ game addresses
All 85 SH3 memory references in the engine (renderer, upscaler, RT, input, Win32 layer) now go through
`src/game/game_addrs.h`. Every slot is 0 (= unknown) for SH4, which disables the dependent feature and uses
the engine's generic path. Filling a slot with the SH4 address re-enables that feature. Next to identify:
game state, scene render targets, camera matrices, fade, room/stage id.

## Win32 / registry emulation for SH4
- Registry: `HKLM\SOFTWARE\Konami\SILENT HILL 4\1.00.000` served virtually (`Movie Install`=C:\SH4,
  `Install Language`=English). `SafeMode` (crash marker) reported absent; writes/deletes are no-ops.
- Virtual game root `C:\SH4\` → game folder. Added GetVersion, GetClientRect, GetWindowPlacement,
  GetDesktopWindow, DestroyWindow, UnregisterClassA, RegSetValueExA, RegDeleteValueA, ImmAssociateContextEx.

## SH3 game layer
Replaced by `src/game/sh4_game.cpp` (all modern features report inactive for now) and
`src/game/input_names.cpp` (generic key/pad names, moved verbatim). The SH3 originals —
`game_hooks.cpp`, `definitive_edition.cpp`, `definitive_ui.cpp`, `apply_hooks_sh3.py` — live in
`reference/sh3_game/` as the blueprint for porting each feature.

## UI / installer art
All SH3 artwork (Konami renders, SH3 screenshots, SH3 logo/icon) was removed and replaced with original
SH4-themed art at the same resolutions, generated by `assets/src/make_ui_art.py` (README art: `make_art.py`):

| Slot | File | Size |
| --- | --- | --- |
| Title screen | `assets/title_bg.png` (artwork by Draco) | 1920x1080 |
| Options menu | `assets/options_bg.png` (artwork by Draco) | 1920x1080 |
| Save/Load background | `assets/save_bg.jpg` (artwork by Draco) | 1920x1080 |
| Save/Load overlay | `assets/save_overlay.png` (21-spoke ritual circle, RGBA) | 1920x1080 |
| Warning screen | `assets/warning_bg.png` (artwork by Draco) | 1920x1080 |
| Boot splash | `assets/sh4r_splash_4k.png` | 3840x2160 |
| In-game logo | `assets/sh4r_logo.png` (RGBA) | 1400x361 |
| Installer | `installer/assets/installer_bg.jpg`, `sh4r_logo.png`, `sh4r.ico` | 1080x565 / 256 |

`konami_4k.png` / `kcet_4k.png` boot splashes stay gitignored (local-only), as upstream.

## Installer: HD extras + community mods (hdbuild/, installer/main.cpp)
Nothing derived from Konami's files may ship, but the remaster's look depends on such files. So the installer
ships a builder and rebuilds them on the player's PC from the player's own copy, always (not an option):
- `SH4R_HDBuild.exe` (`hdbuild/main.cpp`, ncnn + Vulkan, CPU fallback; payload: exe + `vcomp140.dll` in the
  game folder, `sh4r_tools\` = 7-Zip, `hd_textures.txt`, Real-ESRGAN models). Progress protocol on stdout
  (`@STEP i n label`, `@PROG f`, `@MSG`, `@WARN`, `@DONE ok|fail`), parsed by `run_hd_build()` in the
  installer (step 5 of 6, 40-96 % of the bar). Never fatal: warnings go to the completion page and
  `sh4r_hdbuild.log`. Every file it creates is listed in `remaster\sh4r_hd_files.txt`; the uninstaller deletes
  exactly those (paths under `remaster\` / `languages\arabic\` only) - files the player already had are never
  listed.
- HD font: port of `scripts/font/*.py` (same decoder, FNV cell hashes, 1024 px sheets with 8 px gaps,
  `realesr-general-x4v3` 4x, PIL "L" luma, < 6 -> 0). Arabic glyphs are included when the translation is
  installed (mods are imported first). Same 3436 glyphs as the hand-made file, 0.11/255 mean difference.
- Maps (14) and signs (5): DXT records read straight from `data\*.bin` (record = `<w><h><fourcc>`, mip0 at
  `+0x30`, relative to record-0x20), checked by FNV-1a of the DXT data (GOG 1.0). Maps: 255-alpha as grey ->
  `realesrgan-x4plus-anime` 4x -> 4x -> PIL Lanczos 1/2 (= 8x) -> alpha = (255-L)*max_alpha/255 truncated
  (rounding leaves alpha 1 haze on ~40 % of the empty paper); the one painted sheet (`9278479638c2fb45`) gets
  its colour through the same chain. Signs: colour general 4x, alpha PIL bicubic 4x clamped to the original
  range. 96-99 % of map pixels identical to the hand-made files.
- `realesr-general-x4v3` has no official ncnn file: `hdbuild/models/convert_general_x4v3.py` writes the
  official weights in the exact layout of the official `realesr-animevideov3` files (fp16 weights). Verified
  against PyTorch (max error 0.0015). The 2022 `realesrgan-ncnn-vulkan.exe` produced garbage for any model not
  named like its built-ins; current ncnn (20261020) is fine - don't ship that exe.
- Mods (page "Your mod downloads"): auto-found in Downloads / Desktop / next to the game by name, or Browse;
  archive (`.zip/.7z/.rar` via 7-Zip: `l -slt` to list, `x @list` extracts only the needed entries into
  `.sh4r_stage\` on the game drive, then moved) or folder (any file inside it; the pack's `map\`/`menu\`
  sub-folders resolve to the pack root). FMV: `m_NN.pac` -> `remaster\movie\`. HD menus: `*.tpf` ->
  `remaster\textures\`. 4K pack: each `hd_textures.txt` line with a pack source is placed as `<id>.<ext>`
  (hard link when the folder is on the same drive; one source used by several ids is linked). Arabic: the
  folder holding `message_common_eu.bin` -> `languages\arabic\data\`.
- Silent: `SH4R_Setup.exe /silent /dir=<game> [/fmv=..] [/menus=..] [/pack=..] [/arabic=..] [/automods]`.
  Dev: `SH4R_SETUP_SHOT=<png> SH4R_SETUP_PAGE=setup|mods|installing|complete` renders a page without showing
  the window and saves it.
- Verified (clean hard-linked GOG copy): install with all four mods 853+54 textures, 14 movies, 13 Arabic
  files, font/maps/signs (~3 min on an RTX 4070); fresh boot loads `hd_font.bin`, the tpf, 926 replacements
  and plays `remaster\movie\m_00.pac`; uninstall leaves exactly the original GOG files + the save.



## Silent Hill 2-style inventory (sh4_inventory.cpp + sh4_hd_options.cpp)

Opened with **I** in gameplay, **Pause > Inventory**, or the **Room 302 item box**. Option: General > Inventory Menu
(`sh4_inventory_menu`, default On; Off = the original box, no I key, no pause entry). Needs the HD pause style.

- Data (identical on PS2): carried slots `0x013D7B60` (10 x 8), box `0x013D7BB0` (136 x 8, count u16 `0x013D7FF0`);
  slot = {float durability, u16 count, u8 item id, u8 flags}. A save/restore copy lives at `0x0107CF30`
  (`0x004FC0E0` / `0x004FC5B0` copy 0x148 dwords). Box ammo limit 999, per-slot caps from `0x004F5530` (difficulty).
- Moves use SH4's own code: deposit `0x004F6DF0(slot)`, withdraw `0x004F6D70(index)` (both cdecl, 0 = done); they keep
  the game's sort / compaction / caps. Data-only changes are safe while the item bar is closed (it rebuilds its 3D
  models when it opens).
- Text: item table `0x005BFA80` {u32 id, u16 name msg, u16 desc msg} x 0x79, messages from
  `data\message_item_msg_<lang>.bin` (read from disk): header 16 bytes, u16 word offsets from word 9, 2-byte message
  header, every byte inverted (`~b + 1` = Windows-1252, `~b == 0xFF` space, `~b == 0` + code = control: 0 end, 2 new line).
  Arabic (the Al-Hulm Al-Mutajaddid translation): its `message_item_msg_b.bin` holds glyph codes for its own
  `fontdata_kr.bin`, already shaped and in screen order (byte = glyph 0xE0-b, 0x00 space, 0xE0+u16 wide glyph,
  0xE1..0xFF+byte control: 0xFFFF end, 0xFFFD new line), so `sh4_artext.cpp` draws those glyphs itself with the
  game's widths / kerning (font +0x10 / +0xF0 nibbles, spacing 0), from the 4x HD glyphs in `hd_font.bin`
  (area-resampled into one atlas at 0.75/1/1.5/2x at startup). Item names and descriptions are therefore the
  team's own Arabic; nothing of theirs is shipped (read from `languages\arabic\data`).
- Use / Equip: after the menu closes and Henry has control, `native_use()` runs SH4's item-use handler `0x00530130`
  for that slot without its button checks (heal `0x0052D1D0/0x0052D210/0x0052D290` + consume `0x00516E30`, equip
  `0x005440B0/0x005450D0` + state 0x62 + `0x00516B10`, reload `0x0053DED0`, Saint Medallion / Holy Candle / Sword /
  Eileen weapons). Weapons can't be readied in Room 302 (as in the original).
- Room 302 box: task def `0x006182F4` (created by `0x004DA0B0` -> `0x004CEC50`), frame handler `0x004CE1A0`, screen task
  `0x00513840` (hooked; state `0x0108EAE4`: 0 open, 1 browse, 6 withdraw, 7 deposit, 8 close). The hook lets SH4 open the
  box, replaces state 1 with the inventory, and sends SH4 to state 8 on Back. Box usable flag `0x013D815D` bit 0.
- Item bar cursor `0x0108EC84` (u16). Henry HP `0x010A0F28` (max `0x010A0F4C`), weapon id `0x010A1164`.
- Item pictures: `data\item_l.bin` = five 512x512 DXT3 atlases (records {w, h, 'DXT3', mips, ...}, mip 0 at
  record - 0x40 + [record + 0x30]), 96x96 cells, 5 per row; decoded at start-up (`load_item_atlases`,
  d3d12_device.cpp). SH4's icon table at `0x005C0125` (0x78 x {u8 id, u8 cell, u8 atlas, u8 atlas, u8}, cell 0xFF =
  none) maps item -> cell; the bar's draw code is `0x00514320`.
- Item bar: number keys 1 / 2 press SH4's Left / Right (0xCB / 0xCD) in first and third person (sh4_controls.cpp);
  the bar is on screen while `0x0108EC8C != 3` and `0x0108ECA8 == 0` (it hides ~5 s after the last press).
- Native choice boxes (Yes / No): input routine `0x0050B6E0` (hooked; state `0x0108CF60` 3 = choosing, choice
  `0x0108CF90`). While it runs, the player's move keys also press SH4's arrow keys and Interact (E) presses
  Enter once released inside the box (sh4_controls.cpp) - before, A/D only worked when the modern remap was off.
- Controller: pad buttons reach SH4 as injected keyboard keys (dinput8_sdl3.cpp; the DI pad device is
  always neutral). `sh4_controls_pad_item_keys` maps Inventory (Y) to SH4's Item key and, while the bar is up,
  Interact (A) picks the item. Dev: `SH4_TEST_PAD=1` + keyfile `pad <button> <secs>` = virtual test pad;
  `SH4_LOG_PAD=1` logs SH4's pad state.
- Dev: keyfile `devcall <va> [a0] [a1]` calls a guest function in the game frame; `devcall 4CEC50 6182F4 0` opens the
  Room 302 box anywhere in Room 302 (test without walking to it).
