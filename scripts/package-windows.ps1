param(
    [string]$Configuration = "Release",
    [switch]$KeepDebugFiles
)
$ErrorActionPreference = "Stop"
$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildOutput = Join-Path $RepoRoot "build\windows-vs-vcpkg\$Configuration"
$Exe = Join-Path $BuildOutput "r audio player.exe"
if (-not (Test-Path $Exe)) {
    throw "built executable wasn't found at $Exe"
}
$DistRoot = Join-Path $RepoRoot "dist"
$PortableDir = Join-Path $DistRoot "r-audio-player-windows"
$ZipPath = Join-Path $DistRoot "r-audio-player-windows.zip"
if (Test-Path $PortableDir) {
    Remove-Item $PortableDir -Recurse -Force
}
New-Item $PortableDir -ItemType Directory | Out-Null
Copy-Item (Join-Path $BuildOutput "*") $PortableDir -Recurse -Force
if (-not $KeepDebugFiles) {
    Get-ChildItem $PortableDir -Recurse -Include *.pdb,*.ilk,*.exp,*.lib,*.cmake,*.pri -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
}

$keepDllRegex = '^(r audio player\.exe|Qt6.*\.dll|tag\.dll|z\.dll|av.*-[0-9]+\.dll|swresample-[0-9]+\.dll|D3Dcompiler_47\.dll|dxcompiler\.dll|dxil\.dll|opengl32sw\.dll)$'
Get-ChildItem $PortableDir -File -Filter *.dll -ErrorAction SilentlyContinue | Where-Object { $_.Name -notmatch $keepDllRegex } | Remove-Item -Force -ErrorAction SilentlyContinue
$unusedPlugins = @(
    "iconengines\qsvgicon.dll",
    "imageformats\qsvg.dll",
    "generic\qtuiotouchplugin.dll"
)
foreach ($plugin in $unusedPlugins) {
    $path = Join-Path $PortableDir $plugin
    if (Test-Path $path) {
        Remove-Item $path -Force
    }
}
Get-ChildItem $PortableDir -Recurse -Directory | Where-Object { -not (Get-ChildItem $_.FullName -Force) } | Remove-Item -Force -ErrorAction SilentlyContinue
if (Test-Path $ZipPath) {
    Remove-Item $ZipPath -Force
}
Compress-Archive -Path $PortableDir -DestinationPath $ZipPath -Force
Write-Host $PortableDir
Write-Host $ZipPath
