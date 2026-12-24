"""Rename lifted SH4 functions that the game layer wraps (sub_X -> sub_X_gen).

The wrapper with the original name lives in src/game/*.cpp and calls sub_X_gen.
Direct calls and the dispatch table keep using sub_X, so every call path reaches
the wrapper. Run automatically as the last step of run_recomp.py.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
GEN_DIR = ROOT / "src" / "recomp" / "gen"

# Keep in sync with the wrappers in src/game/ (search for "_gen(void)").
HOOKED_FUNCS = [
    "sub_00528A50",  # title main-menu tick -> HD title input; "Options" opens the HD options menu
    "sub_0055ABF0",  # end of frame -> game frame rate (30 / 60)
    "sub_004F7080",  # camera matrix publish (OTS camera)
    "sub_0055BE90",  # render view from matrix (OTS held through attack / examine cameras)
    "sub_0055BE50",  # projection FOV (OTS FOV kept through those cameras)
    "sub_004EF980",  # per-frame gameplay steps (photo mode: draw only, free camera)
    "sub_00567040",  # film grain / dust overlay (PS2 strength: alpha was left on the PS2 0x80 = 1.0 scale)
    "sub_00565A00",  # screen flicker (PS2 strength)
    "sub_00566240",  # flat screen quad (flicker draw)
    "sub_00561A20",  # room collision mesh set (OTS camera only casts against a loaded mesh)
    "sub_005415E0",  # weapon target search (free aim: the enemy under the crosshair)
    "sub_00536BA0",  # Henry's sound pan / volume (shoulder camera: from Henry, so footsteps are centred)
    "sub_0056C860",  # sound pan angle (shoulder camera: pan from Henry, not the camera beside him)
    "sub_00571130",  # in-game save task (HD save/load)
    "sub_00570F30",  # save/load slot list input (HD save/load)
    "sub_00570590",  # save Yes/No prompt input (HD save/load)
    "sub_00524320",  # SH4 apply options (HD Music/SFX volume)
    "sub_00526BE0",  # SH4 original options screen tick
    "sub_00429DF0",  # camera projection build (widescreen Hor+)
    "sub_004F4870",  # cutscene border sprites (Cutscene Borders option)
    "sub_0056E010",  # sound init (Stereo fix)
    "sub_00407480",  # analog stick words (proportional sticks)
    "sub_0042CCD0",  # boot state (Skip Intro)
    "sub_0055AE50",  # frame-rate getter (fade steps see 30)
    "sub_00565CB0",  # fade start (fractional steps at high FPS)
    "sub_00565CD0",  # fade update
    "sub_00413090",  # FMV player: run (sh4_movie.cpp)
    "sub_004130A0",  # FMV player: stop
    "sub_00413110",  # FMV player: ended
    "sub_00413130",  # FMV player: volume
    "sub_00413150",  # FMV player: position
    "sub_00413170",  # FMV player: ready texture
    "sub_004131C0",  # FMV player: set textures
    "sub_00413B10",  # FMV player: release
    "sub_0052F260",  # 2D movement input -> heading struct (OTS 8-way keys)
    "sub_0052D710",  # player turn controller (mouse look / probes)
    "sub_0052DBD0",  # player controller
    "sub_00534590",  # turn, other control mode
    "sub_00534620",  # turn, other control mode
    "sub_00518E30",  # boot splash -> HD warning screen (warning_bg)
    "sub_0052A760",  # title state -> HD title screen visibility and fades
    "sub_004F8E90",  # in-game pause tick -> HD pause menu drives SH4's pause actions
    "sub_004F8A30",  # in-game pause draw -> hidden when the HD pause is shown
    "sub_0050B6E0",  # native choice box input -> movement keys also move its cursor (sh4_controls.cpp)
    "sub_00513840",  # Room 302 box screen task -> the Silent Hill 2-style inventory takes over browsing
    "sub_005508A0",  # street traffic: spawn a car (+ pre-run its first frames at the 30 FPS step)
    "sub_00550B10",  # street traffic manager (spawn countdown counts 30 Hz frames at any rate)
    "sub_0054E1A0",  # street pedestrians manager (spawn countdown at 30 Hz)
    "sub_00553850",  # object update dispatcher: per-frame handlers run on 30 Hz ticks, drawn in between
    "sub_0055B530",  # character motion tree update (dev log SH4_LOG_MOTION)
    "sub_004184D0",  # character motion anim clock step (Henry walk/run cycle) scaled by 30 / rate
    "sub_00419620",  # character motion cross-fade step scaled by 30 / rate
    "sub_00418480",  # character motion "advance by delta" (synchronized walk/run blends) scaled by 30 / rate
    "sub_004192A0",  # model animation clock step (props like the subway escalators) scaled by 30 / rate
    "sub_0045C280",  # enemy spawn: created as in the 30 FPS game (rate reads 30) - enemies run on 30 Hz ticks
]

# Per-frame steps hard-coded for 30 FPS: inside these functions only, the listed constants
# (1/30 = 0x5B7E80, 1/15 = 0x5B7E88) are scaled by 30 / frame rate (sh4_frame_step_scale(),
# src/game/sh4_game.cpp). Only list functions where the constant is a per-frame step.
FRAME_STEP_PATCHES = {
    "sub_0052D710": ["0x5B7E88"],  # player turn: yaw += input * 1/15 per frame
    "sub_0052DBD0": ["0x5B7E88"],  # player controller: rate * 1/15 per frame
    "sub_00534590": ["0x5B7E80"],  # turn (other control mode): yaw += input * 1/30 per frame
    "sub_00534620": ["0x5B7E80"],  # turn (other control mode): yaw += input * 1/30 per frame
}
STEP_DECL = "float sh4_frame_step_scale(void);  /* apply_hooks.py */\n"
FN_DEF = re.compile(r"^void (sub_[0-9A-F]{8})(?:_gen)?\(void\)", re.M)


def patch_frame_steps(text: str, found: set) -> str:
    defs = list(FN_DEF.finditer(text))
    out, pos = [], 0
    for k, m in enumerate(defs):
        fn = m.group(1)
        if fn not in FRAME_STEP_PATCHES:
            continue
        end = defs[k + 1].start() if k + 1 < len(defs) else len(text)
        body = text[m.start():end]
        for addr in FRAME_STEP_PATCHES[fn]:
            plain = f"MEMF({addr})"
            scaled = f"(MEMF({addr}) * sh4_frame_step_scale())"
            body = body.replace(scaled, plain).replace(plain, scaled)
            if scaled in body:
                found.add(fn)
        out.append(text[pos:m.start()])
        out.append(body)
        pos = end
    out.append(text[pos:])
    new = "".join(out)
    if new != text and STEP_DECL not in new:
        new = STEP_DECL + new
    return new


# Fixes ported from Steam006's "Silent Hill 4 PC Fix" (CheckSpec.dll; https://community.pcgamingwiki.com/files/file/1332-silent-hill-4-pc-fix-by-steam006/):
# exact text replacements in the generated C, each limited to one function. Every entry must match
# (the build fails otherwise) and re-running is a no-op.
FIX_DECL = ("float sh4_map_zoom_scale(void);  /* apply_hooks.py */\n"
            "float sh4_traffic_step_scale(void);  /* apply_hooks.py */\n"
            "unsigned int sh4_bg_screen_size(void);  /* apply_hooks.py */\n"
            "unsigned int sh4_bg_screen_extent_bits(void);  /* apply_hooks.py */\n")
_F = "    _fa = (uint32_t)(%s) & 0xFFFFFFFFu; _fas = (int32_t)(int32_t)(_fa); _zr = _fa; /* %s */\n"
_FMUL_HALF = "    fp_top() = RECOMP_FP_PC(fp_top() * MEMF(0x5B79E0)); /* fmul dword ptr [0x5b79e0] */\n"
CODE_PATCHES = [
    # Restore missing hauntings. The Room 302 haunting picker (0x00547E43) takes rand() r and uses
    # ((r & 0x7FFF) << 16 | r >> 1) % 15: since 65536 % 15 == 1 that is (r + r/2) % 15, which can never
    # be 2, 5, 8, 11 or 14 - a third of the hauntings never happened. Steam006: use r % 15 (as on PS2).
    ("sub_00547D80", 1,
     "loc_00547E48: ;\n    ecx = eax;\n"
     "    eax = eax & 0x7FFF;\n" + _F % ("eax", "and result") +
     "    eax = eax << 0x10;\n" + _F % ("eax", "shift result") +
     "    ecx = ecx >> 1;\n" + _F % ("ecx", "shift result") +
     "    eax = eax | ecx;\n" + _F % ("eax", "or result"),
     "loc_00547E48: ;\n    ecx = eax;\n"
     "    /* Restore missing hauntings (Steam006 SH4 PC Fix): haunting = rand() % 15 */\n"),
    # Fix map aspect ratio. The map (0x0051D5E0) is drawn in SH4's 640x480 space, which is stretched to
    # the screen: on a wide screen the map was stretched sideways. Steam006: scale its half-height
    # (0x0051D65B, 0.5) by aspect / (4/3) so it keeps its shape and zooms in instead.
    ("sub_0051D5E0", 2, _FMUL_HALF,
     "    fp_top() = RECOMP_FP_PC(fp_top() * (MEMF(0x5B79E0) * sh4_map_zoom_scale())); /* map aspect (Steam006) */\n"),
    # Increase the resolution of background screens: the frame frozen behind SH4's own pause menu is
    # captured into a fixed 4096x4096 target (0x006E8DF4, depth 0x00403250, quad 0x0055A5C0). Steam006:
    # size it to the screen instead (sharper above 4096 wide, no wasted memory below).
    ("sub_00403250", 1, "    eax = 0x1000;\n",
     "    eax = sh4_bg_screen_size(); /* background screen size (Steam006) */\n"),
    # Street traffic (Henry's bedroom window view) at high frame rates. Each car (0x00550300) moves
    # speed (+0x180) along its path every frame and advances to the next waypoint when speed / distance
    # > 0.98: both use the per-frame speed, so at 60 FPS the cars drove twice as fast. Scale those two
    # reads by 30 / rate (the path tangents, speed * 15, stay as they are so the curves keep their shape).
    ("sub_00550300", 1, "    fp_top() = RECOMP_FP_PC(MEMF(edi + 0x180) / fp_top()); /* fdivr dword ptr [edi + 0x180] */\n",
     "    fp_top() = RECOMP_FP_PC((MEMF(edi + 0x180) * sh4_traffic_step_scale()) / fp_top()); /* fdivr [edi + 0x180] (30 Hz step) */\n"),
    ("sub_00550300", 1, "loc_005507C7: ;\n    fp_push(MEMF(edi + 0x180)); /* fld float */\n",
     "loc_005507C7: ;\n    fp_push(MEMF(edi + 0x180) * sh4_traffic_step_scale()); /* fld float (30 Hz step) */\n"),
    ("sub_004034F0", 1, "    PUSH32(esp, 0x1000);\n    PUSH32(esp, 0x1000);\n",
     "    PUSH32(esp, sh4_bg_screen_size());\n    PUSH32(esp, sh4_bg_screen_size()); /* background screen size (Steam006) */\n"),
    ("sub_0055A5C0", 0, " = 0x457FF800;\n", " = sh4_bg_screen_extent_bits(); /* size - 0.5 (Steam006) */\n"),
]


def apply_code_patches(text: str, done: dict) -> str:
    defs = list(FN_DEF.finditer(text))
    out, pos = [], 0
    for k, m in enumerate(defs):
        fn = m.group(1)
        todo = [p for p in CODE_PATCHES if p[0] == fn]
        if not todo:
            continue
        end = defs[k + 1].start() if k + 1 < len(defs) else len(text)
        body = text[m.start():end]
        for i, (_, nth, old, new) in enumerate(todo):
            key = (fn, old)
            if new in body:                       # already applied
                done[key] = done.get(key, 0) + max(1, body.count(new))
                continue
            if nth == 0:                          # every occurrence
                n = body.count(old)
                body = body.replace(old, new)
            else:                                 # only the nth occurrence
                n, at = 0, -1
                for _ in range(nth):
                    at = body.find(old, at + 1)
                    if at < 0:
                        break
                if at >= 0:
                    body = body[:at] + new + body[at + len(old):]
                    n = 1
            done[key] = done.get(key, 0) + n
        out.append(text[pos:m.start()])
        out.append(body)
        pos = end
    out.append(text[pos:])
    new_text = "".join(out)
    if new_text != text and FIX_DECL not in new_text:
        new_text = FIX_DECL + new_text
    return new_text


def main() -> int:
    renamed = set()
    stepped = set()
    fixed = {}
    for p in sorted(GEN_DIR.glob("recomp_*.c")):
        if p.name in ("recomp_dispatch.c", "recomp_stubs_unresolved.c"):
            continue
        text = p.read_text(encoding="utf-8", errors="ignore")
        new_text = patch_frame_steps(text, stepped)
        new_text = apply_code_patches(new_text, fixed)
        # Undo renames of functions that are no longer wrapped (keeps the link clean).
        for m in re.finditer(r"^void (sub_[0-9A-F]{8})_gen\(void\)", new_text, re.M):
            if m.group(1) not in HOOKED_FUNCS:
                new_text = new_text.replace(f"void {m.group(1)}_gen(void)", f"void {m.group(1)}(void)", 1)
                print(f"  hooks: unwrapped {m.group(1)}")
        for fn in HOOKED_FUNCS:
            pat = re.compile(rf"^void {fn}\(void\)", re.M)
            if pat.search(new_text):
                new_text = pat.sub(f"void {fn}_gen(void)", new_text, count=1)
                renamed.add(fn)
            elif f"void {fn}_gen(void)" in new_text:
                renamed.add(fn)
        if new_text != text:
            p.write_text(new_text, encoding="utf-8")
            print(f"  hooks: updated {p.name}")
    missing = [fn for fn in HOOKED_FUNCS if fn not in renamed]
    if missing:
        print(f"ERROR: could not find definitions for: {missing}", file=sys.stderr)
        return 1
    missing_steps = [fn for fn in FRAME_STEP_PATCHES if fn not in stepped]
    if missing_steps:
        print(f"ERROR: frame-step patch sites not found in: {missing_steps}", file=sys.stderr)
        return 1
    missing_fix = [p[0] for p in CODE_PATCHES if not fixed.get((p[0], p[2]))]
    if missing_fix:
        print(f"ERROR: code patch sites not found in: {missing_fix}", file=sys.stderr)
        return 1
    print(f"  hooks: {len(HOOKED_FUNCS)} wrapper(s) ready, {len(stepped)} frame-step patch(es), "
          f"{len(CODE_PATCHES)} code patch(es)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
