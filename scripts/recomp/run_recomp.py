"""SH4 static-recompilation pipeline driver (path-relative, no S:\\ drive mapping).

Usage (from repo root):
    .venv/Scripts/python scripts/recomp/run_recomp.py            # full pipeline
    .venv/Scripts/python scripts/recomp/run_recomp.py --recomp-only
"""
import argparse
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
PY = sys.executable
XBOXRECOMP = ROOT / "tools" / "sh3-nx" / "third_party" / "xboxrecomp"
SCRIPTS = ROOT / "scripts" / "recomp"
EXE = ROOT / "game" / "SILENT HILL 4.exe"
BUILD = ROOT / "build" / "recomp"
GEN = ROOT / "src" / "recomp" / "gen"
MANUAL_C = ROOT / "src" / "recomp" / "manual_overrides.c"
OBSERVED = SCRIPTS / "observed_seeds.txt"
GHIDRA_JSON = BUILD / "ghidra_functions.json"

FLAT = BUILD / "sh4_flat.exe"
XBE = BUILD / "sh4.xbe"
IMPORTS = BUILD / "imports.json"
ANALYSIS = BUILD / "sh4_analysis.json"
DISASM = BUILD / "disasm"
SEEDS = BUILD / "seeds.json"
FUNC_ID = BUILD / "func_id"
ABI = BUILD / "abi"
RECOMP_OUT = BUILD / "recomp"


def step(label, cmds, log=None):
    t = time.time()
    print(f"\n[recomp] {label}...", flush=True)
    env = dict(os.environ, PYTHONPATH=str(XBOXRECOMP) + os.pathsep + str(SCRIPTS))
    for cmd in cmds:
        cmd = [str(c) for c in cmd]
        if log:
            with open(log, "w", encoding="utf-8") as f:
                rc = subprocess.call(cmd, env=env, stdout=f, stderr=subprocess.STDOUT, cwd=XBOXRECOMP)
        else:
            rc = subprocess.call(cmd, env=env, cwd=XBOXRECOMP)
        if rc != 0:
            tail = pathlib.Path(log).read_text(encoding="utf-8", errors="ignore")[-3000:] if log else ""
            sys.exit(f"[recomp] {label} FAILED (exit {rc})\n{tail}")
    print(f"[recomp] {label} done in {time.time() - t:.1f}s", flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--recomp-only", action="store_true")
    ap.add_argument("--split", type=int, default=250)
    ap.add_argument("--setjmp")
    ap.add_argument("--longjmp")
    a = ap.parse_args()
    if not EXE.exists():
        sys.exit(f"missing {EXE}")
    BUILD.mkdir(parents=True, exist_ok=True)
    GEN.mkdir(parents=True, exist_ok=True)

    if not a.recomp_only:
        step("0/7 Normalise PE layout (file offset == RVA)",
             [[PY, SCRIPTS / "normalize_pe.py", EXE, FLAT]])
        step("1/7 Wrap PE -> XBE + imports.json",
             [[PY, SCRIPTS / "pe2xbe.py", FLAT, XBE, "--imports", IMPORTS,
               "--title", "Silent Hill 4", "--dbg-name", "sh4.exe"]])
        step("2/7 Parse XBE layout", [[PY, "-m", "tools.xbe_parser", XBE, "--json", ANALYSIS, "--quiet"]])
        step("3/7 Pass-1 disassembly",
             [[PY, "-m", "tools.disasm", XBE, "--text-only", "-o", DISASM, "--force"]],
             log=BUILD / "disasm_pass1.log")
        seed_cmd = [PY, SCRIPTS / "seeds.py", "--exe", FLAT, "--disasm-dir", DISASM,
                    "--observed", OBSERVED, "--out", SEEDS]
        if GHIDRA_JSON.exists():
            seed_cmd += ["--ghidra-functions", GHIDRA_JSON]
        step("4/7 Discover callback seeds", [seed_cmd])
        step("5a/7 Pass-2 seeded disassembly",
             [[PY, "-m", "tools.disasm", XBE, "--text-only", "-o", DISASM, "--force",
               "--seed-functions", SEEDS]], log=BUILD / "disasm_pass2.log")
        step("5b/7 Boundary repair", [[PY, SCRIPTS / "fix_functions.py", FLAT, DISASM / "functions.json"]])
        step("6a/7 Function identification",
             [[PY, "-m", "tools.func_id", XBE, "--functions", DISASM / "functions.json",
               "--strings", DISASM / "strings.json", "--xrefs", DISASM / "xrefs.json", "-o", FUNC_ID]],
             log=BUILD / "func_id.log")
        step("6b/7 ABI analysis",
             [[PY, "-m", "tools.abi_analysis", XBE, "--disasm-dir", DISASM,
               "--func-id-dir", FUNC_ID, "--output-dir", ABI]], log=BUILD / "abi.log")

    cmd = [PY, "-m", "tools.recomp", XBE, "--all", "--split", str(a.split), "--game-name", "sh4",
           "--gen-dir", GEN, "--exclude-manual", MANUAL_C, "--disasm-dir", DISASM,
           "--func-id-dir", FUNC_ID, "--abi-dir", ABI, "-o", RECOMP_OUT]
    if a.setjmp:
        cmd += ["--setjmp", a.setjmp]
    if a.longjmp:
        cmd += ["--longjmp", a.longjmp]
    step("7/7 Lift x86 -> C", [cmd], log=BUILD / "recomp.log")
    for line in (BUILD / "recomp.log").read_text(encoding="utf-8", errors="ignore").splitlines():
        if any(k in line for k in ("functions (", "unresolved call targets", "unimplemented",
                                   "Split Translation Complete", "CRT non-local")):
            print("  " + line.strip())
    step("Apply game-layer hooks (sub_X -> sub_X_gen)", [[PY, SCRIPTS / "apply_hooks.py"]])


if __name__ == "__main__":
    main()
