<#
.SYNOPSIS
    Builds Pixel-War-Setup.exe using Inno Setup 6 (ISCC.exe).
.EXAMPLE
    .\tools\build_installer.ps1
    .\tools\build_installer.ps1 -Version "0.5.0" -OutputDir "dist\installer"
    .\tools\build_installer.ps1 -FullOffline
#>
param(
    [string]$Version = "",
    [string]$OutputDir = "",
    [string]$IsccPath = "",
    [switch]$FullOffline
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root

try {
    # 1. Locate ISCC.exe (PATH, per-user AppData, Program Files x86/x64)
    if (-not $IsccPath) {
        $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
        $candidates = @(
            $(if ($cmd) { $cmd.Source } else { $null }),
            "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
            "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
            "C:\Program Files\Inno Setup 6\ISCC.exe"
        )
        foreach ($c in $candidates) {
            if ($c -and (Test-Path $c)) {
                $IsccPath = $c
                break
            }
        }
    }

    if (-not $IsccPath -or -not (Test-Path $IsccPath)) {
        Write-Host ""
        Write-Host "[ERROR] Inno Setup 6 (ISCC.exe) не найден на этом ПК." -ForegroundColor Red
        Write-Host "Установите Inno Setup 6 одной командой:" -ForegroundColor Yellow
        Write-Host "    winget install JRSoftware.InnoSetup"
        Write-Host "Либо скачайте с https://jrsoftware.org/isdl.php и повторите запуск."
        exit 1
    }

    # 2. Resolve application version if not passed explicitly
    if (-not $Version) {
        if (Test-Path "release_config.json") {
            try {
                $rc = Get-Content "release_config.json" -Raw | ConvertFrom-Json
                if ($rc.version) { $Version = "$($rc.version)".Trim() }
            } catch {}
        }
    }
    if (-not $Version -and (Test-Path "project.godot")) {
        $m = Select-String -Path "project.godot" -Pattern 'config/version="([^"]+)"' | Select-Object -First 1
        if ($m) { $Version = $m.Matches[0].Groups[1].Value.Trim() }
    }
    if (-not $Version) {
        $Version = "0.5.0"
    }

    if (-not $OutputDir) {
        $OutputDir = Join-Path $root "dist\installer"
    } elseif (-not [System.IO.Path]::IsPathRooted($OutputDir)) {
        $OutputDir = Join-Path $root $OutputDir
    }
    New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

    # 3. Verify required source inputs exist
    $issPath = Join-Path $root "installer\Pixel-War.iss"
    $required = @(
        $issPath,
        (Join-Path $root "Pixel-War-Launcher.exe"),
        (Join-Path $root "launcher_config.json"),
        (Join-Path $root "assets\branding\pixel-war_logo.ico")
    )
    if ($FullOffline) {
        $required += @(
            (Join-Path $root "game.pck"),
            (Join-Path $root "pixelwar_core.gdextension"),
            (Join-Path $root "bin\libpixelwar_core.windows.template_release.x86_64.dll")
        )
    }
    foreach ($req in $required) {
        if (-not (Test-Path $req)) {
            throw "Required installer input missing: $req"
        }
    }

    # 4. Compile Pixel-War-Setup.exe with ISCC.exe
    $isccArgs = @(
        "/DAppVersion=$Version",
        "/DSourceRoot=$root",
        "/DOutputDir=$OutputDir"
    )
    if ($FullOffline) {
        $isccArgs += "/DFullOffline"
    }
    $isccArgs += $issPath

    Write-Host "[Installer] ISCC: $IsccPath"
    Write-Host "[Installer] Version: $Version | Mode: $(if ($FullOffline) { 'FullOffline' } else { 'WebLauncher' })"
    & $IsccPath @isccArgs
    if ($LASTEXITCODE -ne 0) {
        throw "ISCC.exe failed with exit code $LASTEXITCODE"
    }

    $setupExe = Join-Path $OutputDir "Pixel-War-Setup.exe"
    if (-not (Test-Path $setupExe)) {
        throw "Expected installer binary was not generated: $setupExe"
    }

    $item = Get-Item $setupExe
    $sha = (Get-FileHash -Algorithm SHA256 -Path $setupExe).Hash.ToLowerInvariant()
    Write-Host ""
    Write-Host "[OK] Built installer: $($item.FullName)"
    Write-Host "     Size:   $([math]::Round($item.Length / 1KB, 1)) KB ($($item.Length) bytes)"
    Write-Host "     SHA256: $sha"
} finally {
    Pop-Location
}
