# Packs model_cache\*.dff|*.txd into dist\SearchRP_ModelCache.zip + dist\cache_manifest.json
# File names may be 0x-prefixed (straight from the PC client); they are renamed to the
# 8-hex uppercase form the Android client looks up, and every file's CRC32 is verified
# against its name so a corrupted or misnamed model can never reach players.
# usage: powershell -ExecutionPolicy Bypass -File tools\build-model-cache.ps1
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$inDir = Join-Path $root 'model_cache'
$outDir = Join-Path $root 'dist'
$packDir = Join-Path $outDir '_pack'
$zipPath = Join-Path $outDir 'SearchRP_ModelCache.zip'
$manifestPath = Join-Path $outDir 'cache_manifest.json'

Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type -TypeDefinition @'
using System;
using System.IO;
public static class SrpCrc {
    static readonly uint[] T = new uint[256];
    static SrpCrc() {
        for (uint i = 0; i < 256; i++) {
            uint c = i;
            for (int k = 0; k < 8; k++) c = ((c & 1) != 0) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            T[i] = c;
        }
    }
    public static uint OfFile(string path) {
        uint crc = 0xFFFFFFFFu;
        byte[] buf = new byte[65536];
        using (var fs = System.IO.File.OpenRead(path)) {
            int n;
            while ((n = fs.Read(buf, 0, buf.Length)) > 0)
                for (int i = 0; i < n; i++) crc = T[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
        }
        return crc ^ 0xFFFFFFFFu;
    }
}
'@

if (-not (Test-Path $inDir)) { throw "missing input folder: $inDir" }
if (Test-Path $packDir) { Remove-Item $packDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $packDir | Out-Null
if (Test-Path $zipPath) { Remove-Item $zipPath -Force }

$sizes = [ordered]@{}
$total = 0L
$seen = @{}
foreach ($f in Get-ChildItem $inDir -Recurse -File -Include *.dff,*.txd) {
	$base = [System.IO.Path]::GetFileNameWithoutExtension($f.Name)
	if ($base -notmatch '^(0x)?([0-9a-fA-F]{1,8})$') { throw "bad file name (need CRC hex): $($f.FullName)" }
	$want = [Convert]::ToUInt32($Matches[2], 16)
	$got = [SrpCrc]::OfFile($f.FullName)
	if ($got -ne $want) { throw ("CRC mismatch: {0} name={1:X8} content={2:X8}" -f $f.Name, $want, $got) }

	$canon = '{0:X8}.{1}' -f $want, $f.Extension.TrimStart('.').ToLowerInvariant()
	if ($seen.ContainsKey($canon)) {
		Write-Warning "duplicate CRC, keeping first: $($f.Name) -> $canon"
		continue
	}
	$seen[$canon] = $true
	$sizes[$canon] = $f.Length
	$total += $f.Length
	Copy-Item $f.FullName (Join-Path $packDir $canon)
}

if ($sizes.Count -eq 0) { throw "no .dff/.txd found in $inDir" }

[System.IO.Compression.ZipFile]::CreateFromDirectory(
	$packDir, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)

$mobile = Get-Content (Join-Path $root 'manifest_mobile.json') -Raw | ConvertFrom-Json
$zipSize = (Get-Item $zipPath).Length
$sha = (Get-FileHash $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()

$manifest = [ordered]@{
	version     = '2'
	server_ip   = [string]$mobile.remote_config.server_ip
	server_port = [int]$mobile.remote_config.server_port
	zip_url     = 'https://github.com/YudaKyojin-Arch/search-roleplay-mobile/releases/download/cache-v1/SearchRP_ModelCache.zip'
	zip_sha256  = $sha
	zip_size    = $zipSize
	file_count  = $sizes.Count
	total_bytes = $total
	files       = $sizes
}
$manifest | ConvertTo-Json -Depth 6 | Set-Content -Path $manifestPath -Encoding UTF8

"files      : $($sizes.Count)"
"raw bytes  : $total"
"zip bytes  : $zipSize"
"zip ratio  : $([math]::Round($total / $zipSize, 2))x"
"zip sha256 : $sha"
"output     : $zipPath"
