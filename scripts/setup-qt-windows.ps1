param(
    [string]$QtRoot,
    [switch]$Persist
)
$ErrorActionPreference = "Stop"
function Find-QtRoot {
    param([string]$RequestedRoot)
    if ($RequestedRoot) {
        return (Resolve-Path $RequestedRoot).Path
    }
    if (Test-Path "C:\Qt") {
        $Candidates = Get-ChildItem "C:\Qt" -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^6\.' } | ForEach-Object {
            Get-ChildItem $_.FullName -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'msvc.*_64' }
        } | Sort-Object FullName -Descending
        if ($Candidates.Count -gt 0) {
            return $Candidates[0].FullName
        }
    }
    throw "qt wasn't found; pass -qtroot c:\qt\6.x.x\msvc2022_64"
}
$ResolvedQtRoot = Find-QtRoot $QtRoot
$QtBin = Join-Path $ResolvedQtRoot "bin"
$QtCMake = Join-Path $ResolvedQtRoot "lib\cmake\Qt6"
if (-not (Test-Path $QtBin)) {
    throw "qt bin folder wasn't found at $QtBin"
}
if (-not (Test-Path $QtCMake)) {
    throw "qt cmake config wasn't found at $QtCMake"
}
$env:QT_ROOT = $ResolvedQtRoot
$env:Qt6_DIR = $QtCMake
$env:CMAKE_PREFIX_PATH = $ResolvedQtRoot
$env:Path = "$QtBin;$env:Path"
if ($Persist) {
    [Environment]::SetEnvironmentVariable("QT_ROOT", $ResolvedQtRoot, "User")
    [Environment]::SetEnvironmentVariable("Qt6_DIR", $QtCMake, "User")
    [Environment]::SetEnvironmentVariable("CMAKE_PREFIX_PATH", $ResolvedQtRoot, "User")
}
Write-Host "qt_root=$ResolvedQtRoot"
Write-Host "qt6_dir=$QtCMake"
Write-Host "(restart your terminal after using -persist)"
