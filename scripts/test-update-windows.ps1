$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$dir = Join-Path ([System.IO.Path]::GetTempPath()) ("bloodym-update-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $dir | Out-Null
$server = $null
try {
    $app = Join-Path $dir 'app'
    $site = Join-Path $dir 'site'
    New-Item -ItemType Directory -Path $app, $site | Out-Null
    Copy-Item out/bloodym-update.exe $app
    Set-Content -NoNewline -Path (Join-Path $app 'version') -Value '1.0.0'

    $port = 18765
    $server = Start-Process -FilePath python -ArgumentList '-m', 'http.server', "$port", '--bind', '127.0.0.1', '--directory', $site -PassThru -WindowStyle Hidden
    $env:BLOODYM_UPDATE_FEED = "http://127.0.0.1:$port/latest.json"
    Set-Content -NoNewline -Path (Join-Path $site 'latest.json') -Value '{}'
    for ($i = 0; $i -lt 50; $i++) {
        try { $null = Invoke-WebRequest -UseBasicParsing -Uri $env:BLOODYM_UPDATE_FEED -TimeoutSec 1; break } catch { Start-Sleep -Milliseconds 100 }
    }

    function Feed([string]$json) {
        Set-Content -NoNewline -Path (Join-Path $site 'latest.json') -Value $json
    }
    function Ask([string]$arg) {
        $out = & (Join-Path $app 'bloodym-update.exe') $arg 2>&1
        if ($LASTEXITCODE -ne 0) { throw "bloodym-update $arg exit ${LASTEXITCODE}: $out" }
        return ($out | Select-Object -Last 1)
    }

    Feed '{"tag_name":"v9.9.9","assets":[{"name":"Bloodym-setup-win64.exe"}]}'
    $got = Ask 'check'
    if ($got -ne 'manual 9.9.9') { throw "newer release: got '$got'" }

    Feed '{"tag_name":"v9.9.9","assets":[{"name":"Bloodym-amd64.deb"}]}'
    $got = Ask 'check'
    if ($got -ne 'none') { throw "release without windows asset: got '$got'" }

    Feed '{"tag_name":"v0.0.1","assets":[{"name":"Bloodym-setup-win64.exe"}]}'
    $got = Ask 'check'
    if ($got -ne 'none') { throw "older release: got '$got'" }

    $out = & (Join-Path $app 'bloodym-update.exe') 'bogus' 2>&1
    if ($LASTEXITCODE -ne 2) { throw "usage exit $LASTEXITCODE" }

    $sample = Join-Path $dir 'player.raw'
    $prepared = Join-Path $dir 'player.js'
    Set-Content -NoNewline -Path $sample -Value 'var x = 1;'
    & out/bloodym-unlock.exe prepare $sample $prepared
    if ($LASTEXITCODE -ne 0) { throw "unlock prepare exit $LASTEXITCODE" }
    if ((Get-Content -Raw $prepared) -ne 'var x = 1;') { throw 'prepare did not copy the player' }
    & out/bloodym-unlock.exe unlock $prepared sig pace 2>&1
    if ($LASTEXITCODE -ne 1) { throw "unlock on junk script exit $LASTEXITCODE" }
    Write-Host 'windows helpers ok'
}
finally {
    if ($server) { Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue
}
