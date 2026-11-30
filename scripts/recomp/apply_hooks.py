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
    "sub_00518E30",  # boot splash -> HD warning screen (warning_bg)
    "sub_0052A760",  # title state -> HD title screen visibility and fades
    "sub_004F8E90",  # in-game pause tick -> HD pause menu drives SH4's pause actions
    "sub_004F8A30",  # in-game pause draw -> hidden when the HD pause is shown
]


def main() -> int:
    renamed = set()
    for p in sorted(GEN_DIR.glob("recomp_*.c")):
        if p.name in ("recomp_dispatch.c", "recomp_stubs_unresolved.c"):
            continue
        text = p.read_text(encoding="utf-8", errors="ignore")
        new_text = text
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
    print(f"  hooks: {len(HOOKED_FUNCS)} wrapper(s) ready")
    return 0


if __name__ == "__main__":
    sys.exit(main())
