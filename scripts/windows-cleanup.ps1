param(
    [switch]$Force,
    [switch]$KeepToolchain
)

$ErrorActionPreference = 'Continue'
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $Force) {
    Write-Host 'This removes build/test leftovers and, unless -KeepToolchain is given, the toolchain installed for the Windows port:'
    Write-Host '  - FFmpeg DLLs copied into System32 (avcodec-62, avformat-62, avutil-60, swresample-6)'
    Write-Host '  - LLVM, PowerShell 7, Blood 0.0.25, Inno Setup 6 and Windows SDK 10.0.26100.0'
    Write-Host '  - out/ffmpeg, out/webview2, out/win64, out/*.exe and helper build outputs'
    Write-Host '  - %TEMP%\opencode and %TEMP%\bloodym-* scratch folders'
    Write-Host 'Run again with -Force to proceed.'
    exit 0
}

function Remove-IfExists([string]$Path) {
    if (Test-Path -LiteralPath $Path) {
        Write-Host "removing $Path"
        Remove-Item -LiteralPath $Path -Recurse -Force -ErrorAction SilentlyContinue
    }
}

foreach ($dll in 'avcodec-62.dll', 'avformat-62.dll', 'avutil-60.dll', 'swresample-6.dll') {
    $target = Join-Path $env:SystemRoot "System32\$dll"
    if (Test-Path -LiteralPath $target) {
        if ($isAdmin) {
            Write-Host "removing $target"
            Remove-Item -LiteralPath $target -Force -ErrorAction SilentlyContinue
        } else {
            Write-Warning "cannot remove $target without an elevated prompt"
        }
    }
}

$repoOut = Join-Path (Split-Path -Parent $PSScriptRoot) 'out'
foreach ($item in 'ffmpeg', 'webview2', 'webview2.nupkg', 'win64', 'bloodym.exe', 'bloodym-gui.exe', 'bloodym-unlock.exe', 'bloodym-update.exe', 'bloodym-signin.exe', 'unlock-fixture.exe', 'version') {
    Remove-IfExists (Join-Path $repoOut $item)
}
Get-ChildItem -Path $repoOut -Filter 'Bloodym-*' -ErrorAction SilentlyContinue | ForEach-Object { Remove-IfExists $_.FullName }

Remove-IfExists (Join-Path $env:TEMP 'opencode')
Get-ChildItem -Path $env:TEMP -Filter 'bloodym-*' -ErrorAction SilentlyContinue | ForEach-Object { Remove-IfExists $_.FullName }

if (-not $KeepToolchain) {
    Remove-IfExists 'C:\Program Files\LLVM'
    Remove-IfExists 'C:\Program Files\PowerShell\7'
    Remove-IfExists 'C:\Program Files (x86)\Inno Setup 6'
    Remove-IfExists (Join-Path $env:LOCALAPPDATA 'Programs\Blood')
    Remove-IfExists 'C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0'
    Remove-IfExists 'C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0'
    Remove-IfExists (Join-Path $env:LOCALAPPDATA 'blood')
    Remove-IfExists (Join-Path $env:LOCALAPPDATA 'blood-jobserver')
    Write-Host 'toolchain removed (chocolatey packages, if used, can be removed with: choco uninstall llvm -y)'
}

Write-Host 'cleanup done'
