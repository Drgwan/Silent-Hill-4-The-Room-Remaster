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


def main() -> int:
    renamed = set()
    stepped = set()
    for p in sorted(GEN_DIR.glob("recomp_*.c")):
        if p.name in ("recomp_dispatch.c", "recomp_stubs_unresolved.c"):
            continue
        text = p.read_text(encoding="utf-8", errors="ignore")
        new_text = patch_frame_steps(text, stepped)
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
    print(f"  hooks: {len(HOOKED_FUNCS)} wrapper(s) ready, {len(stepped)} frame-step patch(es)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
