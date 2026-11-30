# Installs the Arabic translation of Silent Hill 4 for the remaster - without touching the game's own files.
#
# The translation is the work of the "Al-Hulm Al-Mutajaddid" (الحلم المتجدد) team:
#   https://etrdream.com/game/silent-hill-4/   (technical work AdamSaeed; translation, proofreading and
#   testing AdamSaeed and Mansour). All rights to the translation belong to the team; this script only
#   downloads it from their official link and places its text/font files where the remaster looks for them:
#       <Silent Hill 4>\languages\arabic\data\
# The patched "SILENT HILL 4.exe" from their archive is NOT used (the remaster runs its own executable).
#
# Usage:  powershell -ExecutionPolicy Bypass -File scripts\install_arabic.ps1 -GameDir "D:\Silent Hill 4"
param(
    [Parameter(Mandatory = $true)][string]$GameDir,
    [string]$Url = "https://file.garden/aoE1gRoByzwjLAHk/Silent%20Hill%204%20Eternal%20Dream%20v2.zip",
    [string]$Mirror = "https://www.mediafire.com/file/la48el88un6fx3i/Silent+Hill+4+Eternal+Dream+v2.zip/file"
)
$ErrorActionPreference = "Stop"

if (-not (Test-Path (Join-Path $GameDir "data\message_common_eu.bin"))) {
    throw "'$GameDir' does not look like a Silent Hill 4 folder (data\message_common_eu.bin is missing)."
}

$tmp = Join-Path ([IO.Path]::GetTempPath()) ("sh4_arabic_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    $zip = Join-Path $tmp "arabic.zip"
    Write-Host "Downloading the Arabic translation (Al-Hulm Al-Mutajaddid, v2)..."
    try {
        Invoke-WebRequest -Uri $Url -OutFile $zip -UseBasicParsing
    } catch {
        throw "Download failed ($($_.Exception.Message)). Get the archive from $Mirror or https://etrdream.com/game/silent-hill-4/ and extract its 'data' folder into '$GameDir\languages\arabic\'."
    }
    Expand-Archive -Path $zip -DestinationPath (Join-Path $tmp "x") -Force
    $src = Join-Path $tmp "x\data"
    if (-not (Test-Path (Join-Path $src "message_common_eu.bin"))) { throw "Unexpected archive layout (no data\message_common_eu.bin)." }

    $dst = Join-Path $GameDir "languages\arabic\data"
    New-Item -ItemType Directory -Path $dst -Force | Out-Null
    Copy-Item -Path (Join-Path $src "*") -Destination $dst -Recurse -Force
    $n = (Get-ChildItem $dst -File).Count
    Write-Host "Installed $n files to $dst"
    Write-Host "Start the game and choose Options > General > Language > Arabic (then restart the game)."
} finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}
