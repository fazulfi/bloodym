$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not (Test-Path 'out/bloodym-signin.exe')) { throw 'build first: pwsh scripts/build-windows.ps1' }

$out = & out/bloodym-signin.exe session 2>&1
if ($LASTEXITCODE -ne 2) { throw "parent check should refuse: exit $LASTEXITCODE" }
if (($out -join "`n") -notmatch 'started by bloodym') { throw "parent check message missing: $out" }

$out = & out/bloodym-signin.exe 2>&1
if ($LASTEXITCODE -ne 2) { throw "usage should exit 2: exit $LASTEXITCODE" }

$parent = Join-Path ([System.IO.Path]::GetTempPath()) ("bloodym-signin-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $parent | Out-Null
try {
    Copy-Item out/bloodym-signin.exe (Join-Path $parent 'bloodym-signin.exe')
    $fake = Join-Path $parent 'fake-gui.c'
    @'
#include <windows.h>
#include <stdio.h>
int main(int argc, char **argv) {
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "\"%s\" %s", argv[1], argv[2]);
    if (!CreateProcessA(argv[1], cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return 9;
    WaitForSingleObject(pi.hProcess, 10000);
    DWORD code = 9;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}
'@ | Set-Content -Path $fake -Encoding ASCII
    & clang --target=x86_64-pc-windows-msvc -O2 -o (Join-Path $parent 'bloodym-gui.exe') $fake
    if ($LASTEXITCODE -ne 0) { throw 'fake parent build failed' }
    $gui = Join-Path $parent 'bloodym-gui.exe'
    $helper = Join-Path $parent 'bloodym-signin.exe'
    & $gui $helper 'session'
    if ($LASTEXITCODE -ne 1) { throw "no stored session should exit 1: exit $LASTEXITCODE" }
    & $gui $helper 'signout'
    if ($LASTEXITCODE -ne 0) { throw "signout of empty vault should exit 0: exit $LASTEXITCODE" }
    & $gui $helper 'bogus'
    if ($LASTEXITCODE -ne 2) { throw "unknown verb should exit 2: exit $LASTEXITCODE" }
    Write-Host 'signin helper ok (interactive WebView2 sign-in is manual)'
}
finally {
    Remove-Item -Recurse -Force $parent -ErrorAction SilentlyContinue
}
