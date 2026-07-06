param(
    [string]$Configuration = "Release",
    [switch]$KeepDebugFiles,
    [switch]$NoLyricsyncMl,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$RemainingArgs
)
$ErrorActionPreference = "Stop"
function Normalize-PackageArguments {
    $ExtraArgs = @()
    if ($Configuration -match '^[-/]') {
        $ExtraArgs += $Configuration
        $script:Configuration = "Release"
    }
    if ($RemainingArgs) {
        $ExtraArgs += $RemainingArgs
    }
    foreach ($Arg in $ExtraArgs) {
        if (-not $Arg) {
            continue
        }
        $Lower = $Arg.ToLowerInvariant()
        if ($Lower -eq "-nolyricsyncml" -or $Lower -eq "/nolyricsyncml") {
            $script:NoLyricsyncMl = $true
        } elseif ($Lower -eq "-keepdebugfiles" -or $Lower -eq "/keepdebugfiles") {
            $script:KeepDebugFiles = $true
        } elseif ($Lower.StartsWith("-configuration=")) {
            $script:Configuration = $Arg.Substring(15)
        } elseif ($Lower.StartsWith("/configuration:")) {
            $script:Configuration = $Arg.Substring(15)
        } elseif ($Lower -in @("debug", "release", "relwithdebinfo", "minsizerel")) {
            $script:Configuration = $Arg
        } else {
            throw "unknown package option: $Arg"
        }
    }
}
Normalize-PackageArguments
function Resolve-Python {
    $Commands = @(
        @{ File = "py"; Args = @("-3") },
        @{ File = "python"; Args = @() },
        @{ File = "python3"; Args = @() }
    )
    foreach ($Command in $Commands) {
        $Found = Get-Command $Command.File -ErrorAction SilentlyContinue
        if ($Found) {
            return $Command
        }
    }
    return $null
}

$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $RepoRoot "build\windows-vs-vcpkg"
$BuildOutput = Join-Path $BuildRoot $Configuration
$Exe = Join-Path $BuildOutput "r audio player.exe"
if (-not (Test-Path $Exe)) {
    $CandidateConfigs = @($Configuration, "Release", "RelWithDebInfo", "MinSizeRel", "Debug") | Select-Object -Unique
    foreach ($CandidateConfig in $CandidateConfigs) {
        $CandidateOutput = Join-Path $BuildRoot $CandidateConfig
        $CandidateExe = Join-Path $CandidateOutput "r audio player.exe"
        if (Test-Path $CandidateExe) {
            $Configuration = $CandidateConfig
            $BuildOutput = $CandidateOutput
            $Exe = $CandidateExe
            break
        }
    }
}
if (-not (Test-Path $Exe)) {
    throw "built executable wasn't found at $Exe"
}
$DistRoot = Join-Path $RepoRoot "dist"
$PortableName = if ($NoLyricsyncMl -or $env:R_AUDIO_PLAYER_NO_LYRICSYNC_ML) { "r-audio-player-windows" } else { "r-audio-player-windows-ml" }
$PortableDir = Join-Path $DistRoot $PortableName
$ZipPath = Join-Path $DistRoot ($PortableName + ".zip")
if (Test-Path $PortableDir) {
    Remove-Item $PortableDir -Recurse -Force
}
New-Item $PortableDir -ItemType Directory | Out-Null
Copy-Item (Join-Path $BuildOutput "*") $PortableDir -Recurse -Force
$CdRipperDll = Join-Path $PortableDir "r_cd_ripper.dll"
if (-not (Test-Path $CdRipperDll)) {
    $CdCandidates = @(
        (Join-Path $BuildOutput "r_cd_ripper.dll"),
        (Join-Path $BuildRoot (Join-Path $Configuration "r_cd_ripper.dll"))
    )
    $FoundCdDll = $null
    foreach ($Candidate in $CdCandidates) {
        if (Test-Path $Candidate) {
            $FoundCdDll = $Candidate
            break
        }
    }
    if (-not $FoundCdDll) {
        $Found = Get-ChildItem $BuildRoot -Recurse -File -Filter "r_cd_ripper.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($Found) {
            $FoundCdDll = $Found.FullName
        }
    }
    if ($FoundCdDll) {
        Copy-Item $FoundCdDll $CdRipperDll -Force
    }
}
if (-not (Test-Path $CdRipperDll)) {
    throw "r_cd_ripper.dll wasn't found beside the built executable or elsewhere under $BuildRoot"
}
if (-not $KeepDebugFiles) {
    Get-ChildItem $PortableDir -Recurse -Include *.pdb,*.ilk,*.exp,*.lib,*.cmake,*.pri -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
}

$keepDllRegex = '^(r_cd_ripper\.dll|Qt6.*\.dll|tag\.dll|z\.dll|av.*-[0-9]+\.dll|swresample-[0-9]+\.dll|D3Dcompiler_47\.dll|dxcompiler\.dll|dxil\.dll|opengl32sw\.dll)$'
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
$ToolsDir = Join-Path $PortableDir "tools"
foreach ($EnvDirName in @("lyricsync_venv", ".lyricsync_venv")) {
    $EnvDir = Join-Path $ToolsDir $EnvDirName
    if (Test-Path $EnvDir) {
        Remove-Item $EnvDir -Recurse -Force
    }
}
if ($NoLyricsyncMl -or $env:R_AUDIO_PLAYER_NO_LYRICSYNC_ML) {
    $ToolsDir = Join-Path $PortableDir "tools"
    if (Test-Path $ToolsDir) {
        Remove-Item $ToolsDir -Recurse -Force
    }
}
if (Test-Path $ZipPath) {
    Remove-Item $ZipPath -Force
}
Compress-Archive -Path $PortableDir -DestinationPath $ZipPath -Force
Write-Host $PortableDir
Write-Host $ZipPath
