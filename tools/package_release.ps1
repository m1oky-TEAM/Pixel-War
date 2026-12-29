<#
.SYNOPSIS
    Locally builds and packages a full Pixel-War release (DLL + Launcher + game.pck + release_manifest.json).
.EXAMPLE
    .\tools\package_release.ps1 -Version "0.5.0" -Channel "stable" -Changelog "Новый лаунчер, новая иконка, ускоренная сетевая синхронизация."
#>
param(
    [string]$Version = "0.5.0",
    [ValidateSet("stable", "dev")]
    [string]$Channel = "stable",
    [string]$BaseUrl = "",
    [string]$Changelog = "",
    [string]$ChangelogFile = "",
    [string]$GodotExe = "",
    [string]$OutDir = "",
    [string]$LauncherVersion = "2.1.0",
    [switch]$SkipCoreBuild,
    [switch]$SkipLauncherBuild,
    [switch]$SkipPckExport
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root

try {
    if (-not $OutDir) {
        $OutDir = Join-Path $root ("dist\release_" + $Version + "_" + $Channel)
    }
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

    # 1. Build C++20 GDExtension & Launcher via MSVC
    $vsPath = "C:\Program Files\Microsoft Visual Studio\18\Professional"
    $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vcvars)) {
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path $vswhere) {
            $inst = & $vswhere -latest -property installationPath
            if ($inst) { $vcvars = Join-Path $inst "VC\Auxiliary\Build\vcvars64.bat" }
        }
    }

    if ((-not $SkipCoreBuild -or -not $SkipLauncherBuild) -and (Test-Path $vcvars)) {
        $envDump = & cmd.exe /c "`"$vcvars`" >nul && set"
        foreach ($line in $envDump) {
            if ($line -match '^([^=]+)=(.*)$') {
                [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
            }
        }
    }

    if (-not $SkipCoreBuild) {
        Write-Host "[1/4] Building template_release GDExtension DLL..."
        cmake -S src_cpp -B src_cpp/build_release -G Ninja -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_release
        if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }
        cmake --build src_cpp/build_release --parallel
        if ($LASTEXITCODE -ne 0) { throw "Core DLL build failed" }
    }

    if (-not $SkipLauncherBuild) {
        Write-Host "[2/4] Building Pixel-War-Launcher.exe ($LauncherVersion)..."
        $vparts = $LauncherVersion.Split(".")
        $vmaj = if ($vparts.Length -ge 1) { $vparts[0] } else { "2" }
        $vmin = if ($vparts.Length -ge 2) { $vparts[1] } else { "1" }
        $vpat = if ($vparts.Length -ge 3) { $vparts[2] } else { "0" }
        New-Item -ItemType Directory -Force -Path "src_cpp\build_release" | Out-Null

        rc.exe /nologo /DPW_LAUNCHER_VER_MAJOR=$vmaj /DPW_LAUNCHER_VER_MINOR=$vmin /DPW_LAUNCHER_VER_PATCH=$vpat /DPW_LAUNCHER_VER_STR_RAW=$LauncherVersion.0 /fo src_cpp/build_release/launcher.res src_cpp/launcher/launcher.rc
        if ($LASTEXITCODE -ne 0) { throw "rc.exe failed" }

        cl.exe /nologo /std:c++20 /O2 /W4 /EHsc /utf-8 /DUNICODE /D_UNICODE /DPW_LAUNCHER_VERSION_RAW=$LauncherVersion `
            src_cpp/launcher/launcher.cpp src_cpp/build_release/launcher.res `
            /Fe:Pixel-War-Launcher.exe /Fo:src_cpp/build_release/launcher.obj `
            /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib advapi32.lib comdlg32.lib shell32.lib winhttp.lib bcrypt.lib ole32.lib uuid.lib gdiplus.lib
        if ($LASTEXITCODE -ne 0) { throw "Launcher build failed" }
    }

    # 3. Export game.pck with Godot headless
    if (-not $SkipPckExport) {
        if (-not $GodotExe) {
            $candidates = @(
                $env:GODOT_PATH,
                (Join-Path $root "runtime\godot\Godot_v4.5.1-stable_win64_console.exe"),
                (Join-Path $root "runtime\godot\Godot_v4.5.1-stable_win64.exe"),
                "C:\Program Files (x86)\Steam\steamapps\common\Godot Engine\godot.windows.opt.tools.64.exe"
            )
            foreach ($c in $candidates) {
                if ($c -and (Test-Path $c)) { $GodotExe = $c; break }
            }
        }
        if (-not $GodotExe -or -not (Test-Path $GodotExe)) {
            throw "Godot executable not found. Pass -GodotExe or set GODOT_PATH."
        }
        # Prefer console wrapper if sitting beside GUI exe so PowerShell waits and captures stderr
        $consoleCandidate = $GodotExe -replace '\.exe$', '_console.exe'
        if ((Test-Path $consoleCandidate) -and ($consoleCandidate -ne $GodotExe)) {
            $GodotExe = $consoleCandidate
        }
        Write-Host "[3/4] Exporting game.pck using $GodotExe..."
        $pckOut = Join-Path $OutDir "game.pck"
        $proc = Start-Process -FilePath $GodotExe -ArgumentList @("--headless", "--path", "`"$root`"", "--export-pack", "`"Windows Desktop`"", "`"$pckOut`"") -NoNewWindow -Wait -PassThru
        if ($proc.ExitCode -ne 0 -or -not (Test-Path $pckOut)) {
            throw "Godot --export-pack failed (exit=$($proc.ExitCode))."
        }
    }

    # 4. Stage flat release artifacts and generate release_manifest.json
    Write-Host "[4/4] Staging release artifacts & generating release_manifest.json..."
    Copy-Item "bin\libpixelwar_core.windows.template_release.x86_64.dll" -Destination $OutDir -Force
    Copy-Item "pixelwar_core.gdextension" -Destination $OutDir -Force
    Copy-Item "Pixel-War-Launcher.exe" -Destination $OutDir -Force
    Copy-Item "launcher_config.json" -Destination $OutDir -Force

    $pyArgs = @(
        "tools/build_release_manifest.py",
        "--artifacts-dir", $OutDir,
        "--version", $Version,
        "--channel", $Channel,
        "--launcher-version", $LauncherVersion,
        "--output", (Join-Path $OutDir "release_manifest.json")
    )
    if ($BaseUrl) { $pyArgs += @("--base-url", $BaseUrl) }
    if ($Changelog) { $pyArgs += @("--changelog", $Changelog) }
    if ($ChangelogFile) { $pyArgs += @("--changelog-file", $ChangelogFile) }

    python @pyArgs
    if ($LASTEXITCODE -ne 0) { throw "build_release_manifest.py failed" }

    Write-Host ""
    Write-Host "Release package ready in: $OutDir"
    Get-ChildItem $OutDir | Select-Object Name, Length | Format-Table -AutoSize
} finally {
    Pop-Location
}
