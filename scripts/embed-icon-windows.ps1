param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$Icon = (Join-Path (Split-Path -Parent $PSScriptRoot) 'windows\bloodym.ico')
)

$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class BymRes {
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern IntPtr BeginUpdateResource(string file, bool deleteExisting);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool UpdateResource(IntPtr update, IntPtr type, IntPtr name, ushort language, byte[] data, uint size);
    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool EndUpdateResource(IntPtr update, bool discard);
}
"@

$exePath = (Resolve-Path -LiteralPath $Exe).Path
$icoBytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Icon).Path)
$count = [BitConverter]::ToUInt16($icoBytes, 4)
if ($count -lt 1) { throw 'icon has no images' }

$images = @()
for ($i = 0; $i -lt $count; $i++) {
    $at = 6 + 16 * $i
    $w = $icoBytes[$at]
    $h = $icoBytes[$at + 1]
    $colors = $icoBytes[$at + 2]
    $planes = [BitConverter]::ToUInt16($icoBytes, $at + 4)
    $bits = [BitConverter]::ToUInt16($icoBytes, $at + 6)
    $size = [BitConverter]::ToUInt32($icoBytes, $at + 8)
    $offset = [BitConverter]::ToUInt32($icoBytes, $at + 12)
    $data = New-Object byte[] $size
    [Array]::Copy($icoBytes, $offset, $data, 0, $size)
    $images += ,@{ W = $w; H = $h; Colors = $colors; Planes = $planes; Bits = $bits; Data = $data }
}

$group = New-Object IO.MemoryStream
$gw = New-Object IO.BinaryWriter $group
$gw.Write([UInt16]0)
$gw.Write([UInt16]1)
$gw.Write([UInt16]$count)
for ($i = 0; $i -lt $count; $i++) {
    $img = $images[$i]
    $gw.Write([Byte]$img.W)
    $gw.Write([Byte]$img.H)
    $gw.Write([Byte]$img.Colors)
    $gw.Write([Byte]0)
    $gw.Write([UInt16]$img.Planes)
    $gw.Write([UInt16]$img.Bits)
    $gw.Write([UInt32]$img.Data.Length)
    $gw.Write([UInt16]($i + 1))
}
$gw.Flush()
$groupBytes = $group.ToArray()
$gw.Dispose()
$group.Dispose()

$RT_ICON = [IntPtr]3
$RT_GROUP_ICON = [IntPtr]14
$LANG = [UInt16]1033
$update = [BymRes]::BeginUpdateResource($exePath, $false)
if ($update -eq [IntPtr]::Zero) { throw "BeginUpdateResource failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())" }
try {
    for ($i = 0; $i -lt $count; $i++) {
        $data = $images[$i].Data
        if (-not [BymRes]::UpdateResource($update, $RT_ICON, [IntPtr]($i + 1), $LANG, $data, [uint32]$data.Length)) {
            throw "UpdateResource icon $($i + 1) failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
        }
    }
    if (-not [BymRes]::UpdateResource($update, $RT_GROUP_ICON, [IntPtr]1, $LANG, $groupBytes, [uint32]$groupBytes.Length)) {
        throw "UpdateResource group failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    if (-not [BymRes]::EndUpdateResource($update, $false)) {
        throw "EndUpdateResource failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
} catch {
    [BymRes]::EndUpdateResource($update, $true) | Out-Null
    throw
}
Write-Host "embedded icon ($count sizes) into $exePath"
