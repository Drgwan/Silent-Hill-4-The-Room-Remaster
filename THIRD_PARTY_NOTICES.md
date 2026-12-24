# Third-Party Notices and Legal Disclaimer

## Project License

The original source code authored for **Silent Hill 3: Definitive Edition** in this repository (`src/`, `installer/`, `scripts/`, `CMakeLists.txt`, and original UI artwork under `assets/`) is licensed under the **GNU General Public License v3.0 (GPL-3.0)**. See [LICENSE](LICENSE) for the full license text.

---

## Intellectual Property & Konami Disclaimer

*Silent Hill* and *Silent Hill 3* are registered trademarks and copyrighted works of **Konami Digital Entertainment Co., Ltd.** (formerly Konami Computer Entertainment Tokyo, Inc.).

- This repository is an **independent, non-commercial, fan-made** static recompilation runtime, DirectX 12 renderer, input/audio compatibility layer, and installer framework.
- This project is **not affiliated with, endorsed by, sponsored by, or connected to Konami**.
- **No copyrighted Konami game files, textures, audio, cutscenes, scripts, retail executables (`sh3.exe`), or generated static recompilation C outputs (`src/recomp/gen/`) are distributed in this repository.**
- Building or running Silent Hill 3: Definitive Edition requires your own legally obtained copy of *Silent Hill 3* (2003 PC).

---

## Third-Party Libraries, SDKs, and Tools

Silent Hill 3: Definitive Edition compiles against or integrates with the following third-party open-source libraries and vendor SDKs. None of these third-party source trees or vendor binaries are committed to this repository; they are fetched locally under `tools/deps/` during building (see [BUILDING.md](BUILDING.md)).

### 1. Simple DirectMedia Layer (SDL3)
- **Version:** 3.5.0 (git `31a04a7`)
- **Upstream:** <https://github.com/libsdl-org/SDL>
- **License:** zlib License
- **Copyright:** Copyright (C) 1997-2026 Sam Lantinga `<slouken@libsdl.org>`
- **Usage:** Windowing, gamepad/input handling, and audio output (`SDL3::SDL3-static`).

### 2. Dear ImGui
- **Version:** 1.93.1 WIP (git `77fe458`)
- **Upstream:** <https://github.com/ocornut/imgui>
- **License:** MIT License
- **Copyright:** Copyright (c) 2014-2026 Omar Cornut
- **Usage:** In-game Definitive Edition settings/menu overlay (SDL3 + DirectX 12 backend) and installer/uninstaller GUI (Win32 + DirectX 11 backend).

### 3. D3D12 Memory Allocator (D3D12MA)
- **Version:** v3.3.0
- **Upstream:** <https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator>
- **License:** MIT License
- **Copyright:** Copyright (c) 2019-2026 Advanced Micro Devices, Inc.
- **Usage:** DirectX 12 GPU resource memory management.

### 4. miniz
- **Version:** v1.15
- **Upstream:** <https://github.com/richgel999/miniz>
- **License:** Public Domain / The Unlicense
- **Author:** Rich Geldreich
- **Usage:** Embedded payload ZIP extraction inside `SH3DE_Setup.exe`.

### 5. stb (`stb_image.h`)
- **Version:** v2.25
- **Upstream:** <https://github.com/nothings/stb>
- **License:** Dual-licensed under MIT License or Public Domain (The Unlicense)
- **Copyright:** Copyright (c) 2017 Sean Barrett
- **Usage:** PNG/JPEG image decoding for installer and UI textures.

### 6. Xdelta3
- **Version:** 3.2.x (git `b01ee2a`)
- **Upstream:** <https://github.com/jmacd/xdelta>
- **License:** Apache License 2.0
- **Author:** Joshua MacDonald
- **Usage:** Standalone VCDIFF (RFC 3284) binary delta encoder/decoder (`xdelta3.exe`) used by the release packager and installer so binary releases distribute only delta patches requiring the user's own `sh3.exe`.

### 7. NVIDIA Streamline SDK (Optional Runtime Upscaling / Frame Generation / Reflex)
- **Version:** 2.14.16
- **Upstream:** <https://github.com/NVIDIA-RTX/Streamline>
- **License:**
  - Streamline SDK headers and open-source framework components: **MIT License**, Copyright (c) 2023 NVIDIA CORPORATION.
  - Prebuilt signed NVIDIA runtime plugin binaries (`sl.interposer.dll`, `sl.common.dll`, `sl.dlss.dll`, `sl.dlss_g.dll`, `sl.reflex.dll`, `sl.pcl.dll`, `nvngx_dlss.dll`, `nvngx_dlssg.dll`): redistributed separately under NVIDIA's Streamline / DLSS SDK redistribution terms and loaded dynamically at runtime when present.
- **Usage:** Optional NVIDIA DLSS Super Resolution, DLSS Frame Generation, and NVIDIA Reflex low-latency support.

### 8. AMD FidelityFX™ SDK / AMD FSR™ SDK (Optional Runtime Upscaling / Frame Generation)
- **Version:** 2.4.0 ("Redstone")
- **Upstream:** <https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK>
- **License:**
  - Open-source SDK headers and samples: **MIT License**, Copyright (C) Advanced Micro Devices, Inc.
  - Prebuilt signed runtime DLLs (`amd_fidelityfx_loader_dx12.dll`, `amd_fidelityfx_upscaler_dx12.dll`, `amd_fidelityfx_framegeneration_dx12.dll`): subject to **AMD's Binary Redistribution License** (Copyright (C) Advanced Micro Devices, Inc. — redistribution permitted in binary form only; no reverse engineering, decompilation, or disassembly permitted; see `docs/license.md` in the AMD FidelityFX SDK). Loaded dynamically at runtime when present.
- **Usage:** Optional AMD FSR Super Resolution and FSR Frame Generation support.

### 9. xboxrecomp (Offline Build-Time Static Recompilation Toolkit)
- **Version:** v0.12.0 (referenced via `sh3-nx` v0.06)
- **Upstream:** <https://github.com/cutarev/sh3-nx> (bundling `third_party/xboxrecomp`)
- **License:** MIT License
- **Copyright:** Copyright (c) 2026 sp00nz
- **Usage:** Invoked offline during build preparation (`scripts/recomp/run_recomp.ps1`) to disassemble and lift a user's legally owned `sh3.exe` into local C translation units under `src/recomp/gen/`. Neither `xboxrecomp` nor its lifted output is committed to this repository.

---

### 10. PL_MPEG (`src/third_party/pl_mpeg/pl_mpeg.h`, vendored)
- **Upstream:** <https://github.com/phoboslab/pl_mpeg>
- **License:** MIT License
- **Copyright:** Copyright (c) 2019 Dominic Szablewski
- **Usage:** MPEG-1 program-stream demuxing and MPEG-1 video decoding for Silent Hill 4's cutscene movies (`src/game/sh4_movie.cpp`).

### 11. minimp3 (`src/third_party/minimp3/minimp3.h`, vendored)
- **Upstream:** <https://github.com/lieff/minimp3>
- **License:** CC0 1.0 Universal (public domain dedication)
- **Usage:** MPEG-1 Layer I audio decoding for Silent Hill 4's cutscene movies.

### 12. Real-ESRGAN models (`hdbuild/models/`, shipped in `sh4r_tools\models\`)
- **Upstream:** <https://github.com/xinntao/Real-ESRGAN>
- **License:** BSD 3-Clause License
- **Copyright:** Copyright (c) 2021, Xintao Wang
- **Usage:** `realesrgan-x4plus-anime` (ncnn files from the official `realesrgan-ncnn-vulkan` release) and
  `realesr-general-x4v3` (official PyTorch weights written in the same ncnn layout by
  `hdbuild/models/convert_general_x4v3.py`). `SH4R_HDBuild.exe` runs them on the player's PC to rebuild the HD
  font, maps and signs from the player's own game files.

### 13. ncnn (linked into `SH4R_HDBuild.exe`)
- **Upstream:** <https://github.com/Tencent/ncnn> (prebuilt release 20261020, fetched by `scripts/fetch_deps.sh`)
- **License:** BSD 3-Clause License
- **Copyright:** Copyright (C) 2017 THL A29 Limited, a Tencent company
- **Usage:** Vulkan / CPU inference of the Real-ESRGAN models.

### 14. 7-Zip (`sh4r_tools\7z.exe`, `7z.dll`, unmodified)
- **Upstream:** <https://www.7-zip.org/>
- **License:** GNU LGPL 2.1+, BSD 3-Clause (parts), unRAR license restriction (RAR code may not be used to
  re-create the RAR compression algorithm). Full text shipped as `sh4r_tools\7-Zip_License.txt`.
- **Copyright:** Copyright (C) 1999-2026 Igor Pavlov
- **Usage:** Unpacks the community mod downloads (.zip / .7z / .rar) the player points the installer at.

## Community mods (never shipped, installed from the player's own downloads)

The installer imports these when the player has downloaded them; all rights stay with their authors:
- *Silent Hill 4 The Room All FMV cutscenes* by Perfect End Strange - <https://www.nexusmods.com/silenthill4theroom/mods/19>
- *Silent Hill 4 HD Menus And HUD* by An4rchy - <https://www.nexusmods.com/silenthill4theroom/mods/17>
- *Silent Hill 4: The Room Remastered Project (PCSX2 4K Texture Pack)* by ewgeha -
  <https://gbatemp.net/threads/silent-hill-4-the-room-remastered-project-pcsx2-4k-texture-pack.672647/>
  (`hdbuild/hd_textures.txt` is this project's own list matching the pack's files to the PC game's textures)
- Arabic translation by the Al-Hulm Al-Mutajaddid (الحلم المتجدد) team - <https://etrdream.com/game/silent-hill-4/>

## GPL-3.0 Notice for Optional Vendor Runtime DLLs

Silent Hill 3: Definitive Edition dynamically discovers and loads optional vendor upscaling/frame-generation DLLs (NVIDIA Streamline / DLSS and AMD FidelityFX / FSR) at runtime. Those vendor binaries are independent third-party modules distributed under their respective vendor licenses and are not required to compile or run the core GPL-3.0 codebase when upscaling backends are absent or disabled.

## Xelu's FREE Controller Prompts

Button prompt icons in `assets/button_prompts.png`. By Nicolae "Xelu" Berbece (Those Awesome Guys), updated by Paul Paun (2021).
https://thoseawesomeguys.com/prompts/ — "All of the assets are in the public domain under Creative Commons 0 (CC0)."
