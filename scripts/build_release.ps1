# Builds release\SH4R_Setup.exe for Silent Hill 4: The Room - Remaster.
#
# The remaster exe is never shipped in clear: it is stored as an xdelta3 patch against a
# canonical slice of the player's own GOG "SILENT HILL 4.exe" (file offset 0x1B5600 to EOF).
# payload.zip only holds the patch, xdelta3.exe, the uninstaller, a default ini, original
# remaster art (assets\) and redistributable runtime DLLs - zero Konami files.
#
# Usage (from any shell):
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_release.ps1 [-SkipGameBuild]
#       [-GameExe "C:\path\SILENT HILL 4.exe"] [-OutDir "C:\path\out"]
#
#   -SkipGameBuild  package the existing build\release\sh4r.exe instead of rebuilding it.
#   -GameExe        reference GOG exe used to make the patch (default: game\SILENT HILL 4.exe).

param(
    [switch]$SkipGameBuild,
    [string]$GameExe = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$Root         = Split-Path -Parent $PSScriptRoot
$ReleaseBuild = Join-Path $Root "build\release"
$StageDir     = Join-Path $Root "build\release_stage"
$InstallerBld = Join-Path $Root "build\installer"
$XdeltaBld    = Join-Path $Root "build\xdelta3_static"
$XdeltaExe    = Join-Path $Root "tools\xdelta3\xdelta3.exe"
if (-not $OutDir)  { $OutDir  = Join-Path $Root "release" }
if (-not $GameExe) { $GameExe = Join-Path $Root "game\SILENT HILL 4.exe" }

# Must match installer/main.cpp (kExpectedSh4Size / kCanonOffset / kSha1Gog / kSha1Tail).
$ExpectedSize = 2793472
$CanonOffset  = 0x1B5600
$Sha1Gog      = "b92b08c1511c0ab66debc2baf3141d31a2df0653"
$Sha1Tail     = "b46fc58faf529a09819d5746685e549ee81eeac7"

# Remaster art loaded at runtime from <game>\assets\ (see d3d12_device.cpp load_rgba_png_asset).
# konami_4k.png / kcet_4k.png are Konami logos: never shipped.
$AssetFiles = @(
    "sh4r_logo.png",
    "title_bg.png",
    "options_bg.png",
    "save_bg.jpg",
    "save_overlay.png",
    "controller_xbox.png",
    "controller_ps.png",
    "button_prompts.png",
    "sh4r_splash_4k.png",
    "warning_bg.png"
)

function Get-Sha1Hex([byte[]]$bytes) {
    $sha = [System.Security.Cryptography.SHA1]::Create()
    try { return (($sha.ComputeHash($bytes) | ForEach-Object { $_.ToString("x2") }) -join "") }
    finally { $sha.Dispose() }
}

function Import-VsDevEnv {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) { return }
    $vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vcvars)) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path $vswhere) {
            $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if ($vsPath) { $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat" }
        }
    }
    if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found (install VS 2022 with the C++ workload)" }
    $dump = & cmd.exe /c "`"$vcvars`" >nul && set"
    if ($LASTEXITCODE -ne 0) { throw "vcvars64.bat failed" }
    foreach ($line in $dump) {
        if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path ("env:" + $Matches[1]) -Value $Matches[2] }
    }
}

Import-VsDevEnv
$env:PATH = (Join-Path $Root ".venv\Scripts") + ";C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64;" + $env:PATH

Write-Host "`n=== [1/7] Ensuring static-CRT xdelta3.exe ===" -ForegroundColor Cyan
$needsXdelta = $true
if (Test-Path $XdeltaExe) {
    $deps = & dumpbin /dependents $XdeltaExe 2>&1 | Out-String
    if ($deps -notmatch "VCRUNTIME140\.dll") {
        $needsXdelta = $false
        Write-Host "Using existing static-CRT $XdeltaExe" -ForegroundColor DarkGray
    }
}
if ($needsXdelta) {
    if (Test-Path $XdeltaBld) { Remove-Item $XdeltaBld -Recurse -Force }
    & cmake -S (Join-Path $Root "tools\deps\xdelta3\xdelta3") -B $XdeltaBld -G Ninja `
        -DCMAKE_BUILD_TYPE=Release `
        -DCMAKE_POLICY_DEFAULT_CMP0091=NEW `
        -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded `
        -DXD3_BUILD_TESTS=OFF `
        "-DCMAKE_C_FLAGS_RELEASE=/MT /O2 /Ob2 /DNDEBUG"
    if ($LASTEXITCODE -ne 0) { throw "xdelta3 configure failed" }
    & cmake --build $XdeltaBld --target xdelta3
    if ($LASTEXITCODE -ne 0) { throw "xdelta3 build failed" }
    New-Item -ItemType Directory -Force -Path (Split-Path $XdeltaExe) | Out-Null
    Copy-Item (Join-Path $XdeltaBld "xdelta3.exe") $XdeltaExe -Force
    $deps = & dumpbin /dependents $XdeltaExe 2>&1 | Out-String
    if ($deps -match "VCRUNTIME140\.dll") { throw "xdelta3.exe still depends on VCRUNTIME140.dll" }
    Write-Host "Built static-CRT xdelta3.exe -> $XdeltaExe" -ForegroundColor Green
}

Write-Host "`n=== [2/7] Remaster executable (sh4r.exe) ===" -ForegroundColor Cyan
if (-not $SkipGameBuild) {
    & cmd.exe /c "`"$(Join-Path $Root 'scripts\build.cmd')`" SH3Recomp"
    if ($LASTEXITCODE -ne 0) { throw "Release SH3Recomp build failed" }
} else {
    Write-Host "Skipping game build (-SkipGameBuild): packaging existing build\release\sh4r.exe" -ForegroundColor DarkGray
}
$TargetExe = Join-Path $ReleaseBuild "sh4r.exe"
if (-not (Test-Path $TargetExe)) { throw "Missing Release binary: $TargetExe" }

if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$StagedExe = Join-Path $StageDir "SH4_Remaster.exe"
Copy-Item $TargetExe $StagedExe -Force

Write-Host "`n=== [3/7] Generating sh4r.xdelta against the canonical slice & verifying round-trip ===" -ForegroundColor Cyan
if (-not (Test-Path $GameExe)) { throw "Missing reference GOG exe: $GameExe" }
$gameBytes = [System.IO.File]::ReadAllBytes($GameExe)
if ($gameBytes.Length -ne $ExpectedSize) { throw "Unexpected $GameExe size: $($gameBytes.Length) (expected $ExpectedSize)" }
$fullSha1 = Get-Sha1Hex $gameBytes
if ($fullSha1 -ne $Sha1Gog) { Write-Host "Warning: $GameExe SHA-1 $fullSha1 is not the GOG build" -ForegroundColor Yellow }
$canonLen = $gameBytes.Length - $CanonOffset
$canonBytes = New-Object byte[] $canonLen
[System.Buffer]::BlockCopy($gameBytes, $CanonOffset, $canonBytes, 0, $canonLen)
$tailSha1 = Get-Sha1Hex $canonBytes
if ($tailSha1 -ne $Sha1Tail) { throw "Canonical slice SHA-1 $tailSha1 != $Sha1Tail (installer would reject it)" }
$CanonBin = Join-Path $StageDir "sh4_canon.bin"
[System.IO.File]::WriteAllBytes($CanonBin, $canonBytes)
Write-Host ("Canonical slice: offset 0x{0:X} length {1} SHA-1 {2}" -f $CanonOffset, $canonLen, $tailSha1) -ForegroundColor DarkGray

$PatchFile = Join-Path $StageDir "sh4r.xdelta"
& $XdeltaExe -e -9 -f -s $CanonBin $StagedExe $PatchFile
if ($LASTEXITCODE -ne 0) { throw "xdelta3 encode failed" }

$VerifyExe = Join-Path $StageDir "verify_roundtrip.exe"
& $XdeltaExe -d -f -s $CanonBin $PatchFile $VerifyExe
if ($LASTEXITCODE -ne 0) { throw "xdelta3 round-trip decode failed" }

$hOrig = (Get-FileHash $StagedExe -Algorithm SHA256).Hash
$hVer  = (Get-FileHash $VerifyExe -Algorithm SHA256).Hash
Write-Host "SH4_Remaster.exe SHA-256 : $hOrig"
Write-Host "round-trip exe   SHA-256 : $hVer"
if ($hOrig -ne $hVer) { throw "xdelta3 round-trip SHA-256 mismatch!" }
Remove-Item $VerifyExe -Force
Write-Host ("Patch verified bit-exact! sh4r.xdelta = {0:N2} MB" -f ((Get-Item $PatchFile).Length / 1MB)) -ForegroundColor Green

Write-Host "`n=== [4/7] Building standalone SH4R_Uninstall.exe ===" -ForegroundColor Cyan
& cmake -S (Join-Path $Root "installer") -B $InstallerBld -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw "Installer CMake configure (uninstaller pass) failed" }
& cmake --build $InstallerBld --target SH4R_Uninstall
if ($LASTEXITCODE -ne 0) { throw "SH4R_Uninstall build failed" }
$UninstExe = Join-Path $InstallerBld "SH4R_Uninstall.exe"

Write-Host "`n=== [5/7] Writing default sh4_remaster.ini ===" -ForegroundColor Cyan
# Keys are parsed by src/runtime/rt_core.cpp read_ini(). sh4_res_preset is omitted on purpose
# (= auto / -1). sh4_cfg_rev=2 stops the runtime from forcing the OTS camera on first launch.
$DefaultIni = @"
screen_mode=borderless
game_fps=60
modern_mkb=1
skip_intro=0
camera_mode=0
sh4_cfg_rev=2
dx12_upscaler=0
dx12_aa_mode=0
dx12_frame_gen=0
dx12_rt_shadows=0
dx12_rt_ao=0
dx12_rt_reflections=0
dx12_rt_pathtracing=0
"@
$IniPath = Join-Path $StageDir "sh4_remaster.ini"
[System.IO.File]::WriteAllText($IniPath, (($DefaultIni -replace "`r`n", "`n") + "`n"), [System.Text.UTF8Encoding]::new($false))

Write-Host "`n=== [6/7] Packing payload.zip (zero Konami files) ===" -ForegroundColor Cyan
# SH4R_HDBuild.exe: builds the HD font / maps / signs on the player's PC and imports their mod downloads.
$HdBuildDir = Join-Path $Root "build\hdbuild"
& cmake -S (Join-Path $Root "hdbuild") -B $HdBuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw "hdbuild CMake configure failed (run scripts/fetch_deps.sh for ncnn)" }
& cmake --build $HdBuildDir
if ($LASTEXITCODE -ne 0) { throw "SH4R_HDBuild build failed" }
$SevenZipDir = Join-Path $env:ProgramFiles "7-Zip"
if (-not (Test-Path (Join-Path $SevenZipDir "7z.dll"))) { throw "7-Zip (x64) must be installed to package 7z.exe/7z.dll" }
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$PayloadZip = Join-Path $StageDir "payload.zip"
if (Test-Path $PayloadZip) { Remove-Item $PayloadZip -Force }

$zip = [System.IO.Compression.ZipFile]::Open($PayloadZip, [System.IO.Compression.ZipArchiveMode]::Create)
$entries = New-Object System.Collections.Generic.List[string]
try {
    function Add-ZipEntry($srcFile, $entryName) {
        if (-not (Test-Path $srcFile)) { throw "Missing payload file: $srcFile" }
        if ($entryName -match "(?i)konami|kcet|SILENT HILL 4") { throw "Refusing to pack Konami file: $entryName" }
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $zip, $srcFile, $entryName, [System.IO.Compression.CompressionLevel]::Optimal
        ) | Out-Null
        $entries.Add($entryName)
    }

    Add-ZipEntry $PatchFile "sh4r.xdelta"
    Add-ZipEntry $XdeltaExe "xdelta3.exe"
    Add-ZipEntry $UninstExe "SH4R_Uninstall.exe"
    Add-ZipEntry $IniPath   "sh4_remaster.ini"
    Add-ZipEntry (Join-Path $Root "LICENSE") "SH4R_LICENSE.txt"

    foreach ($a in $AssetFiles) {
        Add-ZipEntry (Join-Path $Root "assets\$a") ("assets/" + $a)
    }

    # Every runtime DLL next to sh4r.exe: Streamline (sl.*), NVIDIA NGX (nvngx_*), AMD FidelityFX.
    $runtimeDlls = Get-ChildItem $ReleaseBuild -File -Filter "*.dll" | Sort-Object Name
    if ($runtimeDlls.Count -eq 0) { throw "No runtime DLLs found in $ReleaseBuild" }
    foreach ($d in $runtimeDlls) { Add-ZipEntry $d.FullName $d.Name }

    # sh4r.exe links the VC++ runtime dynamically; ship the x64 redistributable DLLs app-local
    # (no 32-bit file in the GOG folder uses these names, and the loader skips wrong-arch DLLs).
    $crtDir = Join-Path $env:VCToolsRedistDir "x64\Microsoft.VC143.CRT"
    foreach ($d in @("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")) {
        Add-ZipEntry (Join-Path $crtDir $d) $d
    }
    # HD extras builder (+ the OpenMP runtime the prebuilt ncnn uses), 7-Zip for the mod archives, the
    # Real-ESRGAN models and the 4K-pack matching list.
    Add-ZipEntry (Join-Path $HdBuildDir "SH4R_HDBuild.exe") "SH4R_HDBuild.exe"
    Add-ZipEntry (Join-Path $env:VCToolsRedistDir "x64\Microsoft.VC143.OpenMP\vcomp140.dll") "vcomp140.dll"
    Add-ZipEntry (Join-Path $SevenZipDir "7z.exe") "sh4r_tools/7z.exe"
    Add-ZipEntry (Join-Path $SevenZipDir "7z.dll") "sh4r_tools/7z.dll"
    Add-ZipEntry (Join-Path $SevenZipDir "License.txt") "sh4r_tools/7-Zip_License.txt"
    Add-ZipEntry (Join-Path $Root "hdbuild\hd_textures.txt") "sh4r_tools/hd_textures.txt"
    foreach ($m in @("realesr-general-x4v3.param", "realesr-general-x4v3.bin", "realesrgan-x4plus-anime.param", "realesrgan-x4plus-anime.bin")) {
        Add-ZipEntry (Join-Path $Root "hdbuild\models\$m") ("sh4r_tools/models/" + $m)
    }
} finally {
    $zip.Dispose()
}
$entries | ForEach-Object { Write-Host "  + $_" -ForegroundColor DarkGray }
Write-Host ("Packed payload.zip = {0:N2} MB ({1} entries)" -f ((Get-Item $PayloadZip).Length / 1MB), $entries.Count) -ForegroundColor Green

Write-Host "`n=== [7/7] Compiling single-EXE SH4R_Setup.exe (payload embedded as RCDATA) ===" -ForegroundColor Cyan
& cmake -S (Join-Path $Root "installer") -B $InstallerBld -G Ninja -DCMAKE_BUILD_TYPE=Release "-DSH4R_PAYLOAD_ZIP=$PayloadZip"
if ($LASTEXITCODE -ne 0) { throw "Installer CMake configure (setup pass) failed" }
& cmake --build $InstallerBld --target SH4R_Setup
if ($LASTEXITCODE -ne 0) { throw "SH4R_Setup build failed" }

$FinalSetup = Join-Path $OutDir "SH4R_Setup.exe"
Copy-Item (Join-Path $InstallerBld "SH4R_Setup.exe") $FinalSetup -Force

$setupInfo = Get-Item $FinalSetup
$setupHash = (Get-FileHash $FinalSetup -Algorithm SHA256).Hash
Write-Host "`n============================================================" -ForegroundColor Green
Write-Host "  BUILD COMPLETE: $FinalSetup" -ForegroundColor Green
Write-Host ("  Size   : {0:N2} MB ({1:N0} bytes)" -f ($setupInfo.Length / 1MB), $setupInfo.Length) -ForegroundColor White
Write-Host "  SHA-256: $setupHash" -ForegroundColor White
Write-Host "============================================================" -ForegroundColor Green
