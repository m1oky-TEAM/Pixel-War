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
    cmake -S src_cpp -B src_cpp/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DGODOTCPP_TARGET=template_debug
    cmake --build src_cpp/build --parallel

    # Compile no-console C++20 launcher with embedded icon
    rc.exe /nologo /fo src_cpp/build/launcher.res src_cpp/launcher/launcher.rc
    cl.exe /nologo /std:c++20 /O2 /EHsc /utf-8 /DUNICODE /D_UNICODE `
        src_cpp/launcher/launcher.cpp src_cpp/build/launcher.res `
        /Fe:Pixel-War-Launcher.exe /Fo:src_cpp/build/launcher.obj `
        /link /SUBSYSTEM:WINDOWS user32.lib
    Write-Host "Build completed: bin/libpixelwar_core.windows.template_debug.x86_64.dll + Pixel-War-Launcher.exe"
} finally {
    Pop-Location
}
