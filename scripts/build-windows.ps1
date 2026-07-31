[CmdletBinding(PositionalBinding = $false)]
param(
    [switch]$InstallDeps,
    [switch]$NoAutoDeps,
    [switch]$BootstrapVcpkg,
    [switch]$Package,
    [switch]$NoLyricsyncMl,
    [switch]$IncludeTests,
    [Parameter(Position = 0)]
    [string]$QtRoot
)
$ErrorActionPreference = "Stop"
$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
function Resolve-QtRoot {
    param([string]$RequestedRoot)
    if ($RequestedRoot) {
        return (Resolve-Path $RequestedRoot).Path
    }
    if ($env:QT_ROOT) {
        return (Resolve-Path $env:QT_ROOT).Path
    }
    if ($env:QTDIR) {
        return (Resolve-Path $env:QTDIR).Path
    }
    $Candidates = @()
    if (Test-Path "C:\Qt") {
        $Candidates = Get-ChildItem "C:\Qt" -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^6\.' } | ForEach-Object {
            Get-ChildItem $_.FullName -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'msvc.*_64' }
        } | Sort-Object FullName -Descending
    }
    if ($Candidates.Count -gt 0) {
        return $Candidates[0].FullName
    }
    return $null
}
function Test-AnyPath {
    param([string[]]$Paths)
    foreach ($Path in $Paths) {
        if (Test-Path $Path) {
            return $true
        }
    }
    return $false
}
function Get-MissingVcpkgDependencies {
    param([string]$Root)
    $TripletRoot = Join-Path $Root "vcpkg_installed\x64-windows"
    $Missing = New-Object System.Collections.Generic.List[string]
    $TagLibChecks = @(
        (Join-Path $TripletRoot "share\taglib\TagLibConfig.cmake"),
        (Join-Path $TripletRoot "share\taglib\taglib-config.cmake"),
        (Join-Path $TripletRoot "share\TagLib\TagLibConfig.cmake")
    )
    if (-not (Test-AnyPath $TagLibChecks)) {
        $Missing.Add("taglib")
    }
    $ZlibChecks = @(
        (Join-Path $TripletRoot "include\zlib.h"),
        (Join-Path $TripletRoot "lib\zlib.lib")
    )
    if (-not (Test-AnyPath $ZlibChecks)) {
        $Missing.Add("zlib")
    }
    $MiniaudioChecks = @(
        (Join-Path $TripletRoot "include\miniaudio.h")
    )
    if (-not (Test-AnyPath $MiniaudioChecks)) {
        $Missing.Add("miniaudio")
    }
    $FFmpegChecks = @(
        (Join-Path $TripletRoot "include\libavformat\avformat.h"),
        (Join-Path $TripletRoot "lib\avformat.lib")
    )
    if (-not (Test-AnyPath $FFmpegChecks)) {
        $Missing.Add("ffmpeg")
    }
    return @($Missing)
}

function Initialize-MsvcEnvironment {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) {
        return
    }
    $VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $VsWhere)) {
        throw "visual studio locator wasn't found"
    }
    $VsInstall = & $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $VsInstall) {
        throw "a visual studio installation with the c++ toolchain wasn't found"
    }
    $DevCommand = Join-Path $VsInstall "Common7\Tools\VsDevCmd.bat"
    if (-not (Test-Path $DevCommand)) {
        throw "visual studio developer command wasn't found at $DevCommand"
    }
    $CommandLine = 'call "' + $DevCommand + '" -arch=x64 -host_arch=x64 >nul && set'
    $EnvironmentLines = & $env:ComSpec /d /s /c $CommandLine
    if ($LASTEXITCODE -ne 0) {
        throw "visual studio developer environment initialization failed with exit code $LASTEXITCODE"
    }
    $EnvironmentMap = @{}
    foreach ($Line in $EnvironmentLines) {
        $Separator = $Line.IndexOf("=")
        if ($Separator -le 0) {
            continue
        }
        $Name = $Line.Substring(0, $Separator)
        $Value = $Line.Substring($Separator + 1)
        if (-not $EnvironmentMap.ContainsKey($Name)) {
            $EnvironmentMap[$Name] = $Value
        }
    }
    foreach ($Entry in $EnvironmentMap.GetEnumerator()) {
        [Environment]::SetEnvironmentVariable($Entry.Key, $Entry.Value, [EnvironmentVariableTarget]::Process)
    }
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        throw "visual studio developer environment did not expose cl.exe"
    }
}

function Clear-UnneededRuntimeFiles {
    param([string]$Root, [string]$Preset = "windows-vs-vcpkg")
    $ReleaseDir = Join-Path $Root "build\$Preset\Release"
    if (-not (Test-Path $ReleaseDir)) {
        return
    }
    $KeepDllRegex = '^(r_cd_ripper\.dll|Qt6.*\.dll|tag\.dll|z\.dll|av.*-[0-9]+\.dll|swresample-[0-9]+\.dll|D3Dcompiler_47\.dll|dxcompiler\.dll|dxil\.dll|opengl32sw\.dll)$'
    Get-ChildItem $ReleaseDir -File -Filter *.dll -ErrorAction SilentlyContinue | Where-Object { $_.Name -notmatch $KeepDllRegex } | Remove-Item -Force -ErrorAction SilentlyContinue
}

$ResolvedQtRoot = Resolve-QtRoot $QtRoot
if ($ResolvedQtRoot) {
    $env:QT_ROOT = $ResolvedQtRoot
    $QtBin = Join-Path $ResolvedQtRoot "bin"
    $QtCMake = Join-Path $ResolvedQtRoot "lib\cmake\Qt6"
    if (Test-Path $QtCMake) {
        $env:Qt6_DIR = $QtCMake
    }
    if ($env:CMAKE_PREFIX_PATH) {
        if (-not ($env:CMAKE_PREFIX_PATH.Split(';') -contains $ResolvedQtRoot)) {
            $env:CMAKE_PREFIX_PATH = "$ResolvedQtRoot;$env:CMAKE_PREFIX_PATH"
        }
    } else {
        $env:CMAKE_PREFIX_PATH = $ResolvedQtRoot
    }
    if (Test-Path $QtBin) {
        $env:Path = "$QtBin;$env:Path"
    }
}
Push-Location $RepoRoot
try {
    if (-not $env:VCPKG_ROOT) {
        $env:VCPKG_ROOT = Join-Path $env:USERPROFILE "vcpkg"
    }
    if (-not (Test-Path $env:VCPKG_ROOT)) {
        if (-not ($InstallDeps -or $BootstrapVcpkg)) {
            throw "vcpkg_root wasn't found; run .\scripts\build-windows.ps1 -installdeps once or set vcpkg_root to an existing vcpkg checkout"
        }
        git clone https://github.com/microsoft/vcpkg $env:VCPKG_ROOT
    }
    $VcpkgExe = Join-Path $env:VCPKG_ROOT "vcpkg.exe"
    if (-not (Test-Path $VcpkgExe)) {
        if (-not ($InstallDeps -or $BootstrapVcpkg)) {
            throw "vcpkg isn't bootstrapped; run .\scripts\build-windows.ps1 -installdeps once"
        }
        & (Join-Path $env:VCPKG_ROOT "bootstrap-vcpkg.bat")
    }
    if (-not $env:VCPKG_DEFAULT_BINARY_CACHE) {
        $env:VCPKG_DEFAULT_BINARY_CACHE = Join-Path $env:LOCALAPPDATA "vcpkg\archives"
    }
    $MissingDeps = Get-MissingVcpkgDependencies $RepoRoot
    if ($InstallDeps -or (($MissingDeps.Count -gt 0) -and -not $NoAutoDeps)) {
        if ($MissingDeps.Count -gt 0) {
            Write-Host "installing missing vcpkg dependencies: $($MissingDeps -join ', ')"
        } else {
            Write-Host "checking vcpkg dependencies"
        }
        & $VcpkgExe install --triplet x64-windows --x-manifest-root="$RepoRoot" --x-install-root="$RepoRoot\vcpkg_installed"
        $MissingDeps = Get-MissingVcpkgDependencies $RepoRoot
    }
    if ($MissingDeps.Count -gt 0) {
        throw "missing vcpkg dependencies: $($MissingDeps -join ', '); run .\scripts\build-windows.ps1 -installdeps once, already-installed packages are reused from vcpkg_installed & the binary cache"
    }
    $WindowsPreset = "windows-ninja-vcpkg"
    Initialize-MsvcEnvironment
    Clear-UnneededRuntimeFiles $RepoRoot $WindowsPreset
    $CMakeArgs = @(
        "--preset", $WindowsPreset,
        "-DVCPKG_MANIFEST_INSTALL=OFF",
        "-DCMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders=ON",
        "-Wno-author",
        "-Wno-unused-cli"
    )
    if ($NoLyricsyncMl) {
        $CMakeArgs += "-DR_AUDIO_PLAYER_BUNDLE_LYRICSYNC_ML=OFF"
        $CMakeArgs += "-DR_AUDIO_PLAYER_SETUP_LYRICSYNC_ML_AFTER_BUILD=OFF"
    }
    if ($IncludeTests) {
        $CMakeArgs += "-DBUILD_TESTING=ON"
    }
    cmake @CMakeArgs
    if ($LASTEXITCODE -ne 0) {
        throw "cmake configuration failed with exit code $LASTEXITCODE"
    }
    cmake --build --preset $WindowsPreset
    if ($LASTEXITCODE -ne 0) {
        throw "windows build failed with exit code $LASTEXITCODE"
    }
    Clear-UnneededRuntimeFiles $RepoRoot $WindowsPreset
    if ($Package) {
        $PackageArgs = @{ BuildRoot = (Join-Path $RepoRoot "build\$WindowsPreset") }
        if ($NoLyricsyncMl) {
            $PackageArgs["NoLyricsyncMl"] = $true
        }
        if ($IncludeTests) {
            $PackageArgs["IncludeTests"] = $true
        }
        & (Join-Path $RepoRoot "scripts\package-windows.ps1") @PackageArgs
    }
}
finally {
    Pop-Location
}
