<p align="center">
  <img src="assets/sh4_remaster_logo.png" alt="Silent Hill 4: The Room — Remaster" width="100%" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows_10_&_11_(x64)-1a1a1a?style=for-the-badge" alt="Windows x64" />
  <img src="https://img.shields.io/badge/Graphics-DirectX_12-9e1f14?style=for-the-badge" alt="DirectX 12" />
  <img src="https://img.shields.io/badge/Release-v1.0.0_Beta-e0673d?style=for-the-badge" alt="Release v1.0.0 Beta" />
  <img src="https://img.shields.io/badge/License-GPL--3.0-3a3a3a?style=for-the-badge" alt="GPL-3.0" />
</p>

<p align="center">
  <strong>Native Windows x64 + DirectX 12 static recompilation and remaster for the PC version of Silent Hill 4: The Room.</strong><br />
  Made by <strong>Draco</strong> (<a href="https://github.com/Drgwan"><code>Drgwan</code></a>)
</p>

---

**Silent Hill 4: The Room — Remaster** brings the original 2004 PC version of Silent Hill 4 over to native Windows x64 and DirectX 12 with true 60 FPS (120 with Frame Generation), modern upscaling, an over-the-shoulder camera toggle, reworked HD UI and fixes for the old PC port.

> [!IMPORTANT]
> **Version 1.0.0 Beta is out.** It is a beta: expect some bugs, and please report them. Download **[`SH4R_Setup.exe`](https://github.com/Drgwan/Silent-Hill-4-The-Room-Remaster/releases)** and follow [How to Install](#how-to-install). Found a bug? Open an [issue](https://github.com/Drgwan/Silent-Hill-4-The-Room-Remaster/issues) with your `sh4r.log` (in the game folder).

> **Heads up!** There are **zero** copyrighted Konami files or game assets in this repository. The mod runs from your own PC copy of Silent Hill 4 and patches it locally. Your `data\` folder and save files are never touched or deleted.

<p align="center">
  <img src="assets/announcement_page1.png" alt="Silent Hill 4: The Room — Remaster Overview" width="820" />
</p>

## Download

Grab **`SH4R_Setup.exe`** from the **[latest release](https://github.com/Drgwan/Silent-Hill-4-The-Room-Remaster/releases)**. Check the download against the SHA-256 below (PowerShell: `Get-FileHash SH4R_Setup.exe`).

| File | Size | SHA-256 |
| :--- | :--- | :--- |
| `SH4R_Setup.exe` (v1.0.0 Beta) | 128 MB | `d2800657003ce6c2c8defd3da2bd33b8a210507ca606a342b08e9af530cdfb38` |

## What You Need

1. **64-bit Windows 10 or Windows 11**
2. **A DirectX 12 Supporting GPU**
   * NVIDIA RTX GPU if you want DLSS, DLAA, Reflex, or DLSS Frame Gen (optional)
   * AMD FSR and FSR Frame Gen are bundled in too
3. **Microsoft Visual C++ 2015–2022 runtime (x64)** — bundled by the installer (or [vc_redist.x64.exe](https://aka.ms/vs/17/release/vc_redist.x64.exe))
4. **Your own PC copy of Silent Hill 4: The Room** with `SILENT HILL 4.exe` and the `data\` folder
   * Developed against the **GOG** release. The 2004 retail disc version is planned.

## How to Install

1. Download **`SH4R_Setup.exe`** from **Releases** and (optionally) check its SHA-256.
2. Double-click it. Because this is an unsigned community project, Windows may show *"Windows protected your PC"* — click **More info → Run anyway**.
3. Pick your **Silent Hill 4** folder (GOG installs are found automatically). The installer checks `SILENT HILL 4.exe` (size + SHA-1 of the GOG build) and the `data\` folder. Folders under *Program Files* ask for administrator rights. Hit **NEXT**.
4. **Your mod downloads (optional, recommended).** Pick the community mods you downloaded (see [Installing the community mods, step by step](#installing-the-community-mods-step-by-step) below). The installer finds them in your Downloads / Desktop on its own, or pick each one with **Browse**. Hit **INSTALL**.
5. Wait while it builds the HD extras from your game (a few minutes), then hit **LAUNCH GAME** (or use the *Silent Hill 4 - The Room Remaster* Desktop shortcut).

### Installing the community mods, step by step

These four mods are other people's work, so they are not included in the installer — you download them yourself and the installer puts them in the right place. All of them are optional, but the remaster is made to look its best with all four. **Download first, then run `SH4R_Setup.exe`.** Don't extract anything: the installer reads `.zip` / `.7z` / `.rar` archives directly (an already-extracted folder works too).

| # | Mod | Author | Page |
| :--- | :--- | :--- | :--- |
| 1 | All FMV cutscenes (restored, upscaled movies) | Perfect End Strange | [nexusmods.com/silenthill4theroom/mods/19](https://www.nexusmods.com/silenthill4theroom/mods/19) |
| 2 | HD Menus And HUD (menus, inventory icons, memos, HUD) | An4rchy | [nexusmods.com/silenthill4theroom/mods/17](https://www.nexusmods.com/silenthill4theroom/mods/17) |
| 3 | Remastered Project — PS2 4K texture pack | ewgeha | [gbatemp.net/threads/…672647](https://gbatemp.net/threads/silent-hill-4-the-room-remastered-project-pcsx2-4k-texture-pack.672647/) |
| 4 | Arabic translation (Eternal Dream) | الحلم المتجدد / Al-Hulm Al-Mutajaddid | [etrdream.com/game/silent-hill-4](https://etrdream.com/game/silent-hill-4/) |

**1. FMV cutscenes** — [nexusmods.com/silenthill4theroom/mods/19](https://www.nexusmods.com/silenthill4theroom/mods/19)
1. Log in to Nexus Mods (a free account is enough).
2. Open the **Files** tab and click **Manual download** under *Silent Hill 4 The Room - All FMV cutscenes* (about 840 MB), then **Slow download** if you don't have Premium.
3. Leave the archive in your **Downloads** folder.

**2. HD Menus And HUD** — [nexusmods.com/silenthill4theroom/mods/17](https://www.nexusmods.com/silenthill4theroom/mods/17)
1. On the mod page open **Files** and click **Manual download** on the main file.
2. Leave the archive in **Downloads** (it contains `SH4TR_v01.tpf`; the remaster loads it natively, no TexMod needed).

**3. PS2 4K texture pack** — [gbatemp.net/threads/silent-hill-4-the-room-remastered-project-pcsx2-4k-texture-pack.672647](https://gbatemp.net/threads/silent-hill-4-the-room-remastered-project-pcsx2-4k-texture-pack.672647/)
1. In the first post, click the **4K Texture Pack** link (Yandex Disk) and download it — the archive is **18.5 GB**, so make sure you have about **30 GB free** on the game's drive while installing.
2. Leave the archive in **Downloads**, or extract it if you prefer (pick the extracted `replacements` folder or any file inside it). The installer picks out the ~850 textures the PC game uses and renames them to match — you don't need PCSX2.
3. If Yandex is slow or blocked in your country, try a VPN; the thread asks the author for mirrors. (The 2K pack on the same page is not tested yet.)

**4. Arabic translation** — [etrdream.com/game/silent-hill-4](https://etrdream.com/game/silent-hill-4/)
1. Open the page and download the translation archive (*Silent Hill 4 Eternal Dream v2*). It's also on [Nexus Mods](https://www.nexusmods.com/silenthill4theroom/mods/24).
2. Leave it in **Downloads**. The installer copies only its `data` files to `Silent Hill 4\languages\arabic\data\` — their patched exe is not used and your game files are not touched.
3. After installing, start the game and choose **Options → General → Language → Arabic**.

**Then run the installer:** on the *Your mod downloads* page each mod you downloaded shows **Found: …** in green. If a row shows only the author's name, it wasn't found: click **Browse…** and pick the archive (or any file in the extracted folder). **Get it** opens the mod's page. **Skip** leaves a mod out. Already installed from an earlier run? It shows *Already installed* and is kept.

Want to add a mod later? Run `SH4R_Setup.exe` again on the same folder and pick it — your settings and saves are kept.

What the installer does:

* Builds **`SH4_Remaster.exe`** next to your game from your own `SILENT HILL 4.exe` (an xdelta3 patch — no game code is distributed in the clear).
* Adds the HD art (`assets\`), the DirectX 12 / DLSS / FSR libraries, the x64 VC++ runtime and a default `sh4_remaster.ini`.
* **Builds the HD extras on your PC** (always; a few minutes on a modern GPU): the HD font, the 8x map sheets and the sharpened signs/notes are rebuilt from *your* game files with Real-ESRGAN (`SH4R_HDBuild.exe`, Vulkan, falls back to the CPU). Nothing made from the game's files is downloaded or shipped.
* Unpacks the mods you picked into `remaster\` (movies, texture packs; the 4K pack is matched to the PC game's textures automatically) and `languages\arabic\`.
* **Never modifies or replaces** `SILENT HILL 4.exe`, `data\`, `save\`, `movie\`, `sound\` or any other original file — the original game still launches as before.
* Writes `sh4r_manifest.txt`, `SH4R_Uninstall.exe` and an *Uninstall SH4 Remaster* shortcut in the game folder. Uninstalling removes only the files listed in the manifest and the files the HD builder created (`remaster\sh4r_hd_files.txt`), plus the remaster's own logs and shortcuts. Your mod downloads themselves are never touched.

Unattended install / uninstall:

```
SH4R_Setup.exe /silent /dir="C:\GOG Games\Silent Hill 4" [/noshortcut] [/log=C:\path\install.log]
               [/fmv=<download>] [/menus=<download>] [/pack=<download>] [/arabic=<download>] [/automods]
SH4R_Uninstall.exe /silent /dir="C:\GOG Games\Silent Hill 4" [/log=C:\path\uninstall.log]
```

Exit code is 0 on success, 1 on failure (the reason is written to the `/log` file).

Building the installer yourself: `powershell -ExecutionPolicy Bypass -File scripts\build_release.ps1` (needs your GOG `SILENT HILL 4.exe` at `game\SILENT HILL 4.exe`; add `-SkipGameBuild` to package an existing `build\release\sh4r.exe`). Output: `release\SH4R_Setup.exe`.

## What's Inside

<p align="center">
  <img src="assets/announcement_page2.png" alt="Silent Hill 4: The Room — Remaster Features" width="820" />
</p>

* **Native x64 + DirectX 12 Engine:** true 60 FPS (120 with Frame Generation), widescreen and up to 4K, HD UI and splash screens.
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

Easiest: download their archive and pick it on the installer's *mod downloads* page. Or run the script above, which downloads the team's official archive. Either way only its `data` files are copied to `Silent Hill 4\languages\arabic\data\` (their patched exe is not needed). Then pick **Options → General → Language → Arabic** and restart the game.

## Progress

| Phase | Status |
| :--- | :--- |
| Recompilation pipeline for SH4 (x86 → C) | ✅ 9,848 / 9,848 functions lifted, 0 failures |
| Generated C compiles to a native x64 library (MSVC) | ✅ 0 errors |
| Boot to title screen on the DirectX 12 renderer | ✅ Logos, intro movie and main menu run natively (x64 / DX12) |
| Main menu → New Game → gameplay | ✅ Every world playable (Room 302, subway, forest, water prison, building, home, hospital, past, last) |
| Real 60 FPS (without the old 60 FPS patch bugs) | ✅ 30 / 60 FPS: the game runs at 60 with its timing corrected; Henry, enemies, props, escalators and cutscenes keep their original speed (final boss: same movement and attack rate at 30 and 60) |
| Controller support + button prompts | ✅ |
| 4K / widescreen, AA / DLAA, DLSS / FSR / Frame Gen | ✅ |
| Over-the-shoulder camera | ✅ Free aim, mouse and keyboard |
| Modern UI, HD title screen, smooth FMVs | ✅ Replacement movies are read from `remaster\movie\` (originals untouched) |
| Installer | ✅ Builds the HD extras on your PC and installs your mod downloads (v1.0.0 Beta) |
| SH4 port bug fixes | 🔧 In progress (restored hauntings and map aspect ratio fix, credit Steam006) |

Detailed technical roadmap: [PORTING.md](PORTING.md).

## Known Issues

* Tested on an NVIDIA RTX 4070. AMD / Intel GPUs and PCs without Vulkan (the HD extras then build on the CPU, which takes much longer) are not tested yet - reports welcome.
* Only the **GOG** version is supported (the installer checks `SILENT HILL 4.exe`).
* The **2K** version of the PS2 texture pack is untested; use the 4K pack.
* With Streamline (DLSS) present, `sh4r.log` shows a harmless `slSetD3DDevice` message at start-up.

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
