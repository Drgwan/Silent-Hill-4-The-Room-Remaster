<p align="center">
  <img src="assets/sh4_remaster_logo.png" alt="Silent Hill 4: The Room — Remaster" width="100%" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows_10_&_11_(x64)-1a1a1a?style=for-the-badge" alt="Windows x64" />
  <img src="https://img.shields.io/badge/Graphics-DirectX_12-9e1f14?style=for-the-badge" alt="DirectX 12" />
  <img src="https://img.shields.io/badge/Status-In_Development-e0673d?style=for-the-badge" alt="In Development" />
  <img src="https://img.shields.io/badge/License-GPL--3.0-3a3a3a?style=for-the-badge" alt="GPL-3.0" />
</p>

<p align="center">
  <strong>Native Windows x64 + DirectX 12 static recompilation and remaster for the PC version of Silent Hill 4: The Room.</strong><br />
  Made by <strong>Draco</strong> (<a href="https://github.com/Drgwan"><code>Drgwan</code></a>)
</p>

---

**Silent Hill 4: The Room — Remaster** brings the original 2004 PC version of Silent Hill 4 over to native Windows x64 and DirectX 12 with high/uncapped FPS, modern upscaling, an over-the-shoulder camera toggle, reworked HD UI and fixes for the old PC port.

> [!IMPORTANT]
> **This project is in active development and is not playable yet.** There is no release to download right now. Star / watch the repo to get notified when the first build is out. See [Progress](#progress) below.

> **Heads up!** There are **zero** copyrighted Konami files or game assets in this repository. The mod runs from your own PC copy of Silent Hill 4 and patches it locally. Your `data\` folder and save files are never touched or deleted.

<p align="center">
  <img src="assets/announcement_page1.png" alt="Silent Hill 4: The Room — Remaster Overview" width="820" />
</p>

## Download

**Not available yet.** When the first build is ready, grab **`SH4R_Setup.exe`** from the **Releases** tab on the right side of this page. The SHA-256 of every release will be listed here so you can verify it.

| File | Size | SHA-256 |
| :--- | :--- | :--- |
| `SH4R_Setup.exe` | — | *coming with the first release* |

## What You Need

1. **64-bit Windows 10 or Windows 11**
2. **A DirectX 12 Supporting GPU**
   * NVIDIA RTX GPU if you want DLSS, DLAA, Reflex, or DLSS Frame Gen (optional)
   * AMD FSR and FSR Frame Gen will be bundled in too
3. **Microsoft Visual C++ 2015–2022 runtime (x64)** — bundled by the installer (or [vc_redist.x64.exe](https://aka.ms/vs/17/release/vc_redist.x64.exe))
4. **Your own PC copy of Silent Hill 4: The Room** with `SILENT HILL 4.exe` and the `data\` folder
   * Developed against the **GOG** release. The 2004 retail disc version is planned.

## How to Install *(once released)*

1. Download **`SH4R_Setup.exe`** from **Releases** and (optionally) check its SHA-256.
2. Double-click it. Because this is an unsigned community project, Windows may show *"Windows protected your PC"* — click **More info → Run anyway**.
3. Pick your **Silent Hill 4** folder (GOG installs are found automatically). The installer checks `SILENT HILL 4.exe` (size + SHA-1 of the GOG build) and the `data\` folder. Folders under *Program Files* ask for administrator rights.
4. Hit **INSTALL**, then **LAUNCH GAME** (or use the *Silent Hill 4 - The Room Remaster* Desktop shortcut).

What the installer does:

* Builds **`SH4_Remaster.exe`** next to your game from your own `SILENT HILL 4.exe` (an xdelta3 patch — no game code is distributed in the clear).
* Adds the HD art (`assets\`), the DirectX 12 / DLSS / FSR libraries, the x64 VC++ runtime and a default `sh4_remaster.ini`.
* **Never modifies or replaces** `SILENT HILL 4.exe`, `data\`, `save\`, `movie\`, `sound\` or any other original file — the original game still launches as before.
* Writes `sh4r_manifest.txt`, `SH4R_Uninstall.exe` and an *Uninstall SH4 Remaster* shortcut in the game folder. Uninstalling removes only the files listed in the manifest (plus the remaster's own logs and shortcuts).

Unattended install / uninstall:

```
SH4R_Setup.exe /silent /dir="C:\GOG Games\Silent Hill 4" [/noshortcut] [/log=C:\path\install.log]
SH4R_Uninstall.exe /silent /dir="C:\GOG Games\Silent Hill 4" [/log=C:\path\uninstall.log]
```

Exit code is 0 on success, 1 on failure (the reason is written to the `/log` file).

Building the installer yourself: `powershell -ExecutionPolicy Bypass -File scripts\build_release.ps1` (needs your GOG `SILENT HILL 4.exe` at `game\SILENT HILL 4.exe`; add `-SkipGameBuild` to package an existing `build\release\sh4r.exe`). Output: `release\SH4R_Setup.exe`.

## What's Inside

<p align="center">
  <img src="assets/announcement_page2.png" alt="Silent Hill 4: The Room — Remaster Features" width="820" />
</p>

* **Native x64 + DirectX 12 Engine:** high/uncapped FPS, widescreen and up to 4K, HD UI and splash screens.
* **Upscaling & Frame Gen:** NVIDIA DLSS, DLAA, Reflex and DLSS Frame Generation, AMD FSR and FSR Frame Generation, plus anti-aliasing options.
* **Camera Modes:** **Classic Camera** by default, with an optional **Over-the-Shoulder (OTS) Camera** you can toggle in Options.
* **UI Modes:** switch between a **Modern UI** and the **Classic Original UI** anytime.
* **Controllers:** plug-and-play Xbox, PlayStation and KB/M with live button prompts (fixes the dead triggers / right stick of the original PC port).
* **PC Port Fixes:** restored hauntings, proper widescreen menus, 30 FPS+ cutscenes, crash fixes.
* **Languages:** English, French, German, Italian and Spanish from Options, plus **Arabic** (community translation, see below) — loaded from its own folder, so the game's files stay untouched.
* **HD Texture Packs:** put PNGs in `Silent Hill 4\remaster\textures\` named after a texture's id and the game draws them instead (any resolution, originals untouched). Find ids with the dev dump (`SH4_TEX_DUMP=1` writes every texture to `remaster\texture_dump\`).
* **HDR:** real HDR10 output on HDR displays (Options → Display → HDR). The picture keeps its original look and darkness; only lamps, fire and lit windows shine brighter. Off by default.
* **Photo Mode:** from the pause menu — the game stands still, a free camera, no HUD, screenshots saved as PNG to `Silent Hill 4\screenshots\`.
* **Config File:** settings save automatically to an `.ini` inside your game folder.

### Arabic / العربية

The Arabic translation is the work of the **الحلم المتجدد (Al-Hulm Al-Mutajaddid)** team — [etrdream.com/game/silent-hill-4](https://etrdream.com/game/silent-hill-4/) (also on [Nexus Mods](https://www.nexusmods.com/silenthill4theroom/mods/24)). It is not included in this repository; all rights belong to the team. To use it with the remaster:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\install_arabic.ps1 -GameDir "C:\Path\To\Silent Hill 4"
```

The script downloads the team's official archive and copies only its `data` files to `Silent Hill 4\languages\arabic\data\` (their patched exe is not needed). Then pick **Options → General → Language → Arabic** and restart the game.

## Progress

| Phase | Status |
| :--- | :--- |
| Recompilation pipeline for SH4 (x86 → C) | ✅ 9,848 / 9,848 functions lifted, 0 failures |
| Generated C compiles to a native x64 library (MSVC) | ✅ 0 errors |
| Boot to title screen on the DirectX 12 renderer | ✅ Logos, intro movie and main menu run natively (x64 / DX12) |
| Main menu → New Game → gameplay | ✅ Every world playable (Room 302, subway, forest, water prison, building, home, hospital, past, last) |
| Frame-rate decoupling (unlocked FPS without the old 60 FPS patch bugs) | ✅ 30 / 60 FPS: game logic stays on its 30 Hz tick; Henry, enemies, props, escalators and cutscenes keep their original speed (bosses not yet verified) |
| Controller support + button prompts | ✅ |
| 4K / widescreen, AA / DLAA, DLSS / FSR / Frame Gen | ✅ |
| Over-the-shoulder camera | ✅ Free aim, mouse and keyboard |
| Modern UI, HD title screen, smooth FMVs | ✅ Replacement movies are read from `remaster\movie\` (originals untouched) |
| Installer | ⏳ Planned |
| SH4 port bug fixes | 🔧 In progress (restored hauntings and map aspect ratio fix, credit Steam006) |

Detailed technical roadmap: [PORTING.md](PORTING.md).

## Building from Source

1. Install **Visual Studio 2022** (Desktop development with C++ + Windows 10/11 SDK), **Git**, and **Python 3.10+**.
2. Create the tool environment:
   ```powershell
   python -m venv .venv
   .venv\Scripts\pip install cmake ninja capstone pefile
   ```
3. Fetch third-party dependencies (SDL3, Dear ImGui, D3D12MA, FidelityFX, Streamline, xdelta, xboxrecomp):
   ```bash
   bash scripts/fetch_deps.sh
   ```
4. Copy your own `SILENT HILL 4.exe` into `game\` (gitignored — never committed).
5. Lift the executable to C (writes `src\recomp\gen\`, gitignored):
   ```powershell
   .venv\Scripts\python scripts\recomp\run_recomp.py
   ```
6. Build:
   ```powershell
   scripts\build.cmd
   ```

## Credits

* This project is a fork of **[Silent Hill 3: Definitive Edition](https://github.com/kuriimusoftcake/Silent-Hill-3-Definitive-Edition)** by **heather.masonn** (`detachedstar` / `nyeowie`). Its game-agnostic engine — the D3D8 → D3D12 renderer, upscaler integration, SDL3 input/audio layers, Win32 runtime and installer — is the foundation of this project. Huge thanks.
* Static recompilation by **xboxrecomp** (MIT, sp00nz).
* Arabic translation: the **الحلم المتجدد (Al-Hulm Al-Mutajaddid)** team — technical work **AdamSaeed**; translation, proofreading and testing **AdamSaeed** and **منصور (Mansour)** ([etrdream.com](https://etrdream.com/game/silent-hill-4/)). Used with the remaster as an optional download; all rights reserved by the team.
* PC-port bug research: **[ThirteenAG's Silent Hill 4 FusionFix](https://github.com/ThirteenAG/WidescreenFixesPack)** (GPL-3.0) documented the hardware-class, Stereo and cutscene-border issues; the fixes here are reimplemented for the recompiled game.
* Restored hauntings, background-screen resolution and map aspect fix: ported from **[Silent Hill 4 PC Fix by Steam006](https://community.pcgamingwiki.com/files/file/1332-silent-hill-4-pc-fix-by-steam006/)** (`FixHauntings`, `IncreaseBackgroundResolution`, `FixMapZoom`) - the same code changes, applied to the recompiled game (see `CODE_PATCHES` in [`scripts/recomp/apply_hooks.py`](scripts/recomp/apply_hooks.py)).
* Optional HD menus & HUD: **[Silent Hill 4 HD Menus And HUD](https://www.nexusmods.com/silenthill4theroom/mods/17)** by **An4rchy** (@an4rchy_yt). Not included here: download it and put its `.tpf` in `<game>\remaster\textures\` - the remaster reads TexMod packages directly (no TexMod needed).
* Button prompt icons: **[Xelu's FREE Controller Prompts](https://thoseawesomeguys.com/prompts/)** by Nicolae "Xelu" Berbece (Those Awesome Guys), updated by Paul Paun — public domain (CC0). Packed into `assets/button_prompts.png` by [`assets/src/make_prompt_atlas.py`](assets/src/make_prompt_atlas.py).
* Third-party libraries: see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
* Logo lettering: **[Cinzel](https://github.com/NDISCOVER/Cinzel)** Black (SIL OFL 1.1), the closest free match to the original logo's Lucian Bold, with an eroded print texture ([`assets/src/sh4_logo.py`](assets/src/sh4_logo.py)).
* UI and feature artwork is generated by [`assets/src/make_art.py`](assets/src/make_art.py) / [`make_ui_art.py`](assets/src/make_ui_art.py).

*Silent Hill is a trademark of Konami Digital Entertainment. This is an unofficial, non-commercial fan project and is not affiliated with or endorsed by Konami.*

## License

GPL-3.0, inherited from the upstream project. See [LICENSE](LICENSE).
