$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$version = '1.0.4443.33'
$sha = 'a570cb0767db31c525040c4f889aa32cedbd71ff92d5fc2e0e98b85f9530d44b'
$url = "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$version/microsoft.web.webview2.$version.nupkg"
$dest = 'out/webview2'
$tmp = 'out/webview2.nupkg'

if (-not (Test-Path "$dest/WebView2LoaderStatic.lib")) {
    New-Item -ItemType Directory -Path out -Force | Out-Null
    Invoke-WebRequest -Uri $url -OutFile $tmp -UseBasicParsing
    $got = (Get-FileHash -Algorithm SHA256 $tmp).Hash.ToLowerInvariant()
    if ($got -ne $sha) { Remove-Item $tmp -Force; throw "WebView2 SDK digest mismatch: $got" }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $tmp))
    try {
        New-Item -ItemType Directory -Path $dest -Force | Out-Null
        $map = @{
            'build/native/include/WebView2.h' = 'WebView2.h'
            'build/native/include/WebView2EnvironmentOptions.h' = 'WebView2EnvironmentOptions.h'
            'build/native/x64/WebView2LoaderStatic.lib' = 'WebView2LoaderStatic.lib'
            'LICENSE.txt' = 'LICENSE.txt'
        }
        foreach ($entry in $zip.Entries) {
            if ($map.ContainsKey($entry.FullName)) {
                [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $dest $map[$entry.FullName]), $true)
            }
        }
    }
    finally { $zip.Dispose() }
    Remove-Item $tmp -Force
}
Write-Host "WebView2 SDK $version in $dest"
