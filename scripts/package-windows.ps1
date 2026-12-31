$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$version = if ($env:VERSION) { $env:VERSION } else { '0.0.0' }
$env:VERSION = $version

& pwsh -NoProfile -File scripts/build-windows.ps1
if ($LASTEXITCODE -ne 0) { throw 'build-windows.ps1 failed' }

$stage = 'out/win64'
$zip = 'out/Bloodym-portable-win64.zip'
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path "$stage/*" -DestinationPath $zip -CompressionLevel Optimal
$hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLowerInvariant()
Set-Content -Path "$zip.sha256" -Value "$hash  Bloodym-portable-win64.zip" -Encoding ASCII

$iscc = $env:ISCC
if (-not $iscc) {
    foreach ($candidate in @(
        'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
        'C:\Program Files\Inno Setup 6\ISCC.exe',
        (Get-Command ISCC.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue)
    )) {
        if ($candidate -and (Test-Path $candidate)) { $iscc = $candidate; break }
    }
}
if ($iscc) {
    & $iscc "/DAppVersion=$version" windows/bloodym.iss
    if ($LASTEXITCODE -ne 0) { throw 'Inno Setup failed' }
    $setup = 'out/Bloodym-setup-win64.exe'
    $setupHash = (Get-FileHash -Algorithm SHA256 $setup).Hash.ToLowerInvariant()
    Set-Content -Path "$setup.sha256" -Value "$setupHash  Bloodym-setup-win64.exe" -Encoding ASCII
    Write-Host "installer: $setup"
} else {
    Write-Warning 'ISCC.exe (Inno Setup 6) not found; skipped installer'
}
Write-Host "portable: $zip"
