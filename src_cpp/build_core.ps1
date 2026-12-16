# PowerShell build script for Pixel-War C++20 GDExtension + Pixel-War-Launcher.exe (no .bat files required)
$ErrorActionPreference = 'Stop'

$vsCandidates = @(
    'C:\Program Files\Microsoft Visual Studio\18\Professional',
    'C:\Program Files\Microsoft Visual Studio\18\Community',
    'C:\Program Files\Microsoft Visual Studio\2022\Professional',
    'C:\Program Files\Microsoft Visual Studio\2022\Community'
)
$vcvars = $null
foreach ($cand in $vsCandidates) {
    $vc = Join-Path $cand 'VC\Auxiliary\Build\vcvars64.bat'
    if (Test-Path $vc) { $vcvars = $vc; break }
}

$useMinGW = $false
if ($vcvars) {
    $envDump = & cmd.exe /c "`"$vcvars`" >nul && set"
    foreach ($line in $envDump) {
        if ($line -match '^([^=]+)=(.*)$') {
            [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
        }
    }
} else {
    $winlibsBin = Join-Path $env:LOCALAPPDATA 'winlibs\mingw64\bin'
    if (Test-Path (Join-Path $winlibsBin 'g++.exe')) {
        $env:PATH = "$winlibsBin;" + $env:PATH
        $useMinGW = $true
    } elseif (Get-Command g++ -ErrorAction SilentlyContinue) {
        $useMinGW = $true
    } else {
        throw "No C++20 compiler found (neither Visual Studio MSVC nor WinLibs MinGW-w64)."
    }
}

$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    if ($useMinGW) {
        cmake -S src_cpp -B src_cpp/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DGODOTCPP_TARGET=template_debug -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
        cmake --build src_cpp/build --parallel
        Write-Host "Build completed (MinGW-w64 GCC): bin/libpixelwar_core.windows.template_debug.x86_64.dll"
    } else {
        cmake -S src_cpp -B src_cpp/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DGODOTCPP_TARGET=template_debug
        cmake --build src_cpp/build --parallel

        # Compile no-console C++20 launcher with embedded icon
        rc.exe /nologo /fo src_cpp/build/launcher.res src_cpp/launcher/launcher.rc
        cl.exe /nologo /std:c++20 /O2 /EHsc /utf-8 /DUNICODE /D_UNICODE `
            src_cpp/launcher/launcher.cpp src_cpp/build/launcher.res `
            /Fe:Pixel-War-Launcher.exe /Fo:src_cpp/build/launcher.obj `
            /link /SUBSYSTEM:WINDOWS user32.lib
        Write-Host "Build completed (MSVC): bin/libpixelwar_core.windows.template_debug.x86_64.dll + Pixel-War-Launcher.exe"
    }
} finally {
    Pop-Location
}
