$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not (Test-Path 'out/ffmpeg/bin/avcodec-62.dll')) {
    & pwsh -NoProfile -File scripts/ffmpeg-win.ps1
    if ($LASTEXITCODE -ne 0) { throw 'ffmpeg-win.ps1 failed' }
}

blood pkg fetch
if ($LASTEXITCODE -ne 0) { throw 'blood pkg fetch failed' }
blood build gui.main --opt 3 -o out/bloodym-gui.exe
if ($LASTEXITCODE -ne 0) { throw 'gui build failed' }
$guiBytes = [IO.File]::ReadAllBytes((Join-Path $root 'out/bloodym-gui.exe'))
$guiPe = [BitConverter]::ToInt32($guiBytes, 0x3c)
if ($guiBytes[$guiPe] -ne 0x50 -or $guiBytes[$guiPe + 1] -ne 0x45) { throw 'gui output is not a PE file' }
$guiBytes[$guiPe + 0x5c] = 2
$guiBytes[$guiPe + 0x5d] = 0
[IO.File]::WriteAllBytes((Join-Path $root 'out/bloodym-gui.exe'), $guiBytes)
& (Join-Path $root 'scripts/embed-icon-windows.ps1') -Exe (Join-Path $root 'out/bloodym-gui.exe') -Icon (Join-Path $root 'windows/bloodym.ico')
blood build bloodym.main --opt 3 -o out/bloodym.exe
if ($LASTEXITCODE -ne 0) { throw 'tui build failed' }

$common = @(
    '--target=x86_64-pc-windows-msvc', '-O2', '-std=c17', '-DWIN32_LEAN_AND_MEAN',
    '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-missing-field-initializers',
    '-Wno-deprecated-declarations', '-Wno-unused-function', '-Wno-unused-variable'
)
$quickjs = @(
    'packages/innertube/c/quickjs/quickjs.c',
    'packages/innertube/c/quickjs/cutils.c',
    'packages/innertube/c/quickjs/libregexp.c',
    'packages/innertube/c/quickjs/libunicode.c',
    'packages/innertube/c/quickjs/xsum.c'
)
& clang @common -o out/bloodym-unlock.exe windows/bloodym-unlock.c packages/innertube/c/jsc_unlock_windows.c @quickjs -I packages/innertube/c -I packages/innertube/c/quickjs
if ($LASTEXITCODE -ne 0) { throw 'unlock helper build failed' }

& clang @common -o out/bloodym-update.exe windows/bloodym-update.c -Xlinker winhttp.lib -Xlinker shell32.lib
if ($LASTEXITCODE -ne 0) { throw 'update helper build failed' }

& clang @common -D_CRT_SECURE_NO_WARNINGS -o out/unlock-fixture.exe fixtures/unlock_fixture.c
if ($LASTEXITCODE -ne 0) { throw 'unlock fixture build failed' }

if (Test-Path 'windows/bloodym-signin.c') {
    if (-not (Test-Path 'out/webview2/WebView2LoaderStatic.lib')) {
        & pwsh -NoProfile -File scripts/webview2-win.ps1
        if ($LASTEXITCODE -ne 0) { throw 'webview2-win.ps1 failed' }
    }
    $signinLibs = @('-Xlinker', 'advapi32.lib', '-Xlinker', 'ole32.lib', '-Xlinker', 'user32.lib')
    if (Test-Path 'out/webview2/WebView2LoaderStatic.lib') {
        $signinLibs = @('-Xlinker', 'out/webview2/WebView2LoaderStatic.lib', '-Xlinker', 'advapi32.lib', '-Xlinker', 'ole32.lib', '-Xlinker', 'user32.lib', '-Xlinker', 'version.lib', '-Xlinker', 'shlwapi.lib')
    }
    & clang @common -o out/bloodym-signin.exe windows/bloodym-signin.c -I out/webview2 @signinLibs
    if ($LASTEXITCODE -ne 0) { throw 'signin helper build failed' }
}

$stage = 'out/win64'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Path $stage | Out-Null
$version = if ($env:VERSION) { $env:VERSION } else { '0.0.0' }
Set-Content -NoNewline -Path "$stage/version" -Value $version
Copy-Item out/bloodym.exe, out/bloodym-gui.exe, out/bloodym-unlock.exe, out/bloodym-update.exe $stage
if (Test-Path 'out/bloodym-signin.exe') { Copy-Item out/bloodym-signin.exe $stage }
Copy-Item out/ffmpeg/bin/avcodec-62.dll, out/ffmpeg/bin/avformat-62.dll, out/ffmpeg/bin/avutil-60.dll, out/ffmpeg/bin/swresample-6.dll $stage
Copy-Item -Recurse assets/fonts, assets/solver, assets/licenses $stage/assets -ErrorAction SilentlyContinue
if (-not (Test-Path "$stage/assets")) {
    New-Item -ItemType Directory -Path "$stage/assets" | Out-Null
    Copy-Item -Recurse assets/fonts, assets/solver, assets/licenses "$stage/assets/"
}
Write-Host "built $stage"
