# PowerShell build script for Pixel-War C++20 GDExtension + Pixel-War-Launcher.exe
# Supports both MSVC (Visual Studio) and MinGW-w64 (GCC) toolchains cleanly.
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $vsPath = 'C:\Program Files\Microsoft Visual Studio\18\Professional'
    $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
    $mingwBin = 'C:\Users\Admin\AppData\Local\winlibs\mingw64\bin'

    if (Test-Path $vcvars) {
        $envDump = & cmd.exe /c "`"$vcvars`" >nul && set"
        foreach ($line in $envDump) {
            if ($line -match '^([^=]+)=(.*)$') {
                [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
            }
        }
        cmake -S src_cpp -B src_cpp/build_release -G Ninja -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_release
        cmake --build src_cpp/build_release --parallel

        rc.exe /nologo /fo src_cpp/build_release/launcher.res src_cpp/launcher/launcher.rc
        cl.exe /nologo /std:c++20 /O2 /W4 /EHsc /utf-8 /DUNICODE /D_UNICODE `
            src_cpp/launcher/launcher.cpp src_cpp/build_release/launcher.res `
            /Fe:Pixel-War-Launcher.exe /Fo:src_cpp/build_release/launcher.obj `
            /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib advapi32.lib comdlg32.lib shell32.lib winhttp.lib bcrypt.lib ole32.lib uuid.lib gdiplus.lib
    } elseif (Test-Path (Join-Path $mingwBin 'g++.exe')) {
        $env:PATH = "$mingwBin;$env:PATH"
        cmake --build src_cpp/build_release --parallel

        & (Join-Path $mingwBin 'windres.exe') -i src_cpp/launcher/launcher.rc -o src_cpp/build_release/launcher_rc.o -O coff
        & (Join-Path $mingwBin 'g++.exe') -std=c++20 -O2 -s -Wall -Wextra `
            -DUNICODE -D_UNICODE -mwindows -municode `
            -static -static-libgcc -static-libstdc++ `
            src_cpp/launcher/launcher.cpp src_cpp/build_release/launcher_rc.o `
            -o Pixel-War-Launcher.exe `
            -luser32 -lgdi32 -ladvapi32 -lcomdlg32 -lshell32 -lwinhttp -lbcrypt -lole32 -luuid -lgdiplus
    } else {
        throw "No supported C++20 compiler found (checked MSVC and MinGW-w64 at $mingwBin)."
    }

    if (Get-Command python -ErrorAction SilentlyContinue) {
        python tools/build_release_manifest.py
    }
    Write-Host "Build completed: bin/libpixelwar_core.windows.template_release.x86_64.dll + Pixel-War-Launcher.exe"
} finally {
    Pop-Location
}
