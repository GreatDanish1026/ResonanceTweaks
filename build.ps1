# Builds bin\ResonanceTweaks.asi with MSVC (Visual Studio 2022+ with C++ tools).
# Usage: .\build.ps1 [-Install] [-Package] [-GameBin <folder of Resonance.exe>]
#   -Install  copies the ASI next to the game's exe (game closed). An ASI loader
#             (for example version.dll from Ultimate ASI Loader) must already be there.
#   -Package  makes bin\release\ResonanceTweaks-<version>.zip: the ASI, the Ray Reconstruction
#             DLLs from third_party\nvidia, README, LICENSE and third-party notices
param(
    [switch]$Install,
    [switch]$Package,
    [string]$GameBin = "E:\SteamLibrary\steamapps\common\Resonance A Plague Tale Legacy"
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$exe = "Resonance.exe"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
# vcvars64.bat runs vswhere by name, and breaks on PATH entries such as "...(x86)\Steam\steamapps\...".
$env:PATH = (@(Split-Path $vswhere) + ($env:PATH -split ';' | Where-Object { $_ -and $_ -notmatch 'steamapps' })) -join ';'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "Visual Studio with the C++ x64 tools not found." }
$vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"

$obj = "$root\bin\obj"
New-Item -ItemType Directory -Force $obj | Out-Null
$asi = "$root\bin\ResonanceTweaks.asi"
$mh = "$root\third_party\minhook\src"

$cmd = @(
    "call `"$vcvars`" >nul",
    ("cl /nologo /std:c++17 /O2 /EHsc /MT /W3 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE " +
     "/I`"$root\third_party\minhook\include`" /Fo`"$obj\\`" `"$root\src\main.cpp`" " +
     "`"$mh\hook.c`" `"$mh\buffer.c`" `"$mh\trampoline.c`" `"$mh\hde\hde64.c`" user32.lib gdi32.lib " +
     "/link /DLL /OUT:`"$asi`" /PDB:`"$obj\ResonanceTweaks.pdb`" /DEBUG")
) -join " && "
cmd /c $cmd
if ($LASTEXITCODE) { throw "build failed" }
Write-Host "Built $asi"

if ($Install) {
    if (-not (Test-Path "$GameBin\$exe")) { throw "$exe not found in $GameBin (pass -GameBin)" }
    if (Get-Process ([IO.Path]::GetFileNameWithoutExtension($exe)) -ErrorAction SilentlyContinue) { throw "Close the game first." }
    Copy-Item $asi $GameBin -Force
    Write-Host "Installed to $GameBin"
}

if ($Package) {
    $version = [regex]::Match((Get-Content "$root\src\version.h" -Raw), 'RTK_VERSION "([^"]+)"').Groups[1].Value
    $name = "ResonanceTweaks-$version"
    $stage = "$root\bin\release\$name"
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force $stage | Out-Null
    $nv = "$root\third_party\nvidia"
    foreach ($f in "$nv\sl.dlss_d.dll", "$nv\nvngx_dlssd.dll") {
        if (-not (Test-Path $f)) { throw "$f missing (see README: NVIDIA files are kept locally, not in git)" }
    }
    python -I "$root\tools\notices.py" $root | Out-Null
    if ($LASTEXITCODE) { throw "notices.py failed" }
    Copy-Item $asi, "$nv\sl.dlss_d.dll", "$nv\nvngx_dlssd.dll", "$root\README.md", "$root\LICENSE",
              "$root\THIRD_PARTY_NOTICES.txt" $stage
    # Zip with forward-slash entry names (Compress-Archive writes backslashes).
    $zip = "$root\bin\release\$name.zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $z = [IO.Compression.ZipFile]::Open($zip, 'Create')
    try {
        Get-ChildItem $stage -File | ForEach-Object {
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $_.FullName, $_.Name, 'Optimal') | Out-Null
        }
    } finally { $z.Dispose() }
    Write-Host "Packaged $zip"
    Get-ChildItem $stage -File | ForEach-Object { "{0,-28} {1,12:N0}" -f $_.Name, $_.Length }
}
