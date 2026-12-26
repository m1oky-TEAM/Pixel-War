# PowerShell build script for Pixel-War C++20 GDExtension + Pixel-War-Launcher.exe (no .bat files required)
$ErrorActionPreference = 'Stop'

$vsPath = 'C:\Program Files\Microsoft Visual Studio\18\Professional'
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'

# Import MSVC environment into current PowerShell process
$envDump = & cmd.exe /c "`"$vcvars`" >nul && set"
foreach ($line in $envDump) {
    if ($line -match '^([^=]+)=(.*)$') {
        [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
    }
}

$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    cmake -S src_cpp -B src_cpp/build_release -G Ninja -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_release
    cmake --build src_cpp/build_release --parallel

    # Compile no-console C++20 launcher with embedded icon
    rc.exe /nologo /fo src_cpp/build_release/launcher.res src_cpp/launcher/launcher.rc
    cl.exe /nologo /std:c++20 /O2 /EHsc /utf-8 /DUNICODE /D_UNICODE `
        src_cpp/launcher/launcher.cpp src_cpp/build_release/launcher.res `
        /Fe:Pixel-War-Launcher.exe /Fo:src_cpp/build_release/launcher.obj `
        /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib advapi32.lib comdlg32.lib
    Write-Host "Build completed: bin/libpixelwar_core.windows.template_release.x86_64.dll + Pixel-War-Launcher.exe"
} finally {
    Pop-Location
}
