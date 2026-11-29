# Silent Hill 4: The Room — Remaster (work in progress)

Native Windows x64 + DirectX 12 static recompilation and remaster for the PC version of
**Silent Hill 4: The Room** (2004 / GOG).

> **Status: early development — not playable yet.**
> The SH4 executable is fully lifted to C (9,848 functions, 0 failures). Next milestone: boot to the title screen.

## Planned features
- Up to 4K, widescreen, unlocked frame rate (with SH4's 30 Hz game logic properly decoupled)
- DLSS / DLAA / Frame Generation / Reflex, AMD FSR + FSR Frame Generation, anti-aliasing
- Optional over-the-shoulder camera
- Reworked lighting and post-processing on a modern DirectX 12 renderer
- Optional modern UI with a Classic (original 2004) mode toggle
- Native Xbox / PlayStation / KB+M support with live button prompts
- Fixes for the old PC port bugs (missing hauntings, controller triggers, stretched menus, crashes)
- 100% original game intact — runs from **your own** copy; `data\` and save files are never modified

**No Konami files or game assets are included in this repository.** You must own the game.

See [PORTING.md](PORTING.md) for the roadmap and progress.

## Building
1. Install Visual Studio 2022 (Desktop C++ + Windows SDK), Git, Python 3.10+.
2. `python -m venv .venv && .venv\Scripts\pip install cmake ninja capstone pefile`
3. `bash scripts/fetch_deps.sh` — fetches SDL3, Dear ImGui, D3D12MA, FidelityFX, Streamline, xdelta, xboxrecomp.
4. Copy your `SILENT HILL 4.exe` into `game\` (gitignored).
5. `.venv\Scripts\python scripts\recomp\run_recomp.py` — lifts the exe to C in `src\recomp\gen\`.
6. `scripts\build.cmd`

## Credits
This project is a fork of **[Silent Hill 3: Definitive Edition](https://github.com/kuriimusoftcake/Silent-Hill-3-Definitive-Edition)**
by **heather.masonn** (detachedstar / nyeowie). Its game-agnostic engine — the D3D8→D3D12 renderer, upscaler
integration, SDL3 input/audio layers, Win32 runtime and installer — is the foundation of this project.
Static recompilation uses **xboxrecomp** (MIT, sp00nz). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Silent Hill is a trademark of Konami Digital Entertainment. This is an unofficial fan project.

## License
GPL-3.0, inherited from the upstream project. See [LICENSE](LICENSE).
