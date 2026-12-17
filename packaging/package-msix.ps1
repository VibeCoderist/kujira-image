# Builds an unsigned Microsoft Store MSIX package (dist/KujiraImage-<ver>-x64.msix)
# from the staged portable Windows build (dist/KujiraImage-win64/).
#
# Microsoft Store signs the uploaded MSIX package automatically during certification.
param(
    [string]$AppDir = "dist\KujiraImage-win64",
    [string]$OutDir = "dist"
)

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$AppPath = Join-Path $Root $AppDir
$OutPath = Join-Path $Root $OutDir

if (-not (Test-Path (Join-Path $AppPath "kujira.exe"))) {
    throw "Portable build not found at $AppPath (run packaging/package-windows.sh first)."
}

# Extract version X.Y.Z from CMakeLists.txt
$cmakeText = Get-Content (Join-Path $Root "CMakeLists.txt") -Raw
if ($cmakeText -match 'project\(kujira\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    $Version = $Matches[1]
} else {
    throw "Could not parse project(kujira VERSION ...) from CMakeLists.txt"
}

# Locate newest Windows SDK makeappx.exe
$makeappx = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\bin\*\x64\makeappx.exe" -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending |
    Select-Object -First 1 -ExpandProperty FullName

if (-not $makeappx) {
    throw "makeappx.exe not found in Windows Kits 10 SDK."
}

Write-Host ">> Using makeappx: $makeappx"
Write-Host ">> Packaging Kujira Image $Version.0 (x64 MSIX)"

$StageDir = Join-Path $OutPath "msix-stage"
if (Test-Path $StageDir) {
    Remove-Item -Recurse -Force $StageDir
}
New-Item -ItemType Directory -Path $StageDir | Out-Null

# Copy app payload (kujira.exe, SDL2 DLLs, lang/, docs/licenses)
Copy-Item -Path (Join-Path $AppPath "*") -Destination $StageDir -Recurse -Force

# Copy MSIX visual assets
$AssetsDest = Join-Path $StageDir "Assets"
New-Item -ItemType Directory -Path $AssetsDest | Out-Null
Copy-Item -Path (Join-Path $Root "packaging\msix\Assets\*") -Destination $AssetsDest -Force

# Stamp AppxManifest.xml (UTF-8 without BOM)
$manifestTemplate = Get-Content (Join-Path $Root "packaging\msix\AppxManifest.xml.in") -Raw
$manifestText = $manifestTemplate.Replace("@VERSION@", $Version)
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText((Join-Path $StageDir "AppxManifest.xml"), $manifestText, $utf8NoBom)

$OutMsix = Join-Path $OutPath "KujiraImage-$Version-x64.msix"
if (Test-Path $OutMsix) {
    Remove-Item -Force $OutMsix
}

& $makeappx pack /v /d $StageDir /p $OutMsix /o
if ($LASTEXITCODE -ne 0) {
    throw "makeappx.exe failed with exit code $LASTEXITCODE"
}

$sizeMb = [Math]::Round((Get-Item $OutMsix).Length / 1MB, 2)
Write-Host ">> OK: $OutMsix ($sizeMb MB)"
