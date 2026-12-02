# restage_arsc.ps1 — rebuild a staged APK so resources.arsc is STORED (uncompressed),
# all other entries DEFLATE. Targeting R+ (API30+) requires resources.arsc stored
# and 4-byte aligned (zipalign handles alignment afterwards).
param(
    [string]$in  = 'D:\agens\stlua\out\repacked.apk',
    [string]$out = 'D:\agens\stlua\out\repacked-fixed.apk'
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$src=[System.IO.Compression.ZipFile]::OpenRead($in)
if (Test-Path $out) { Remove-Item $out -Force }
$dst=[System.IO.Compression.ZipFile]::Open($out,'Create')

$stored=0; $deflated=0
foreach ($e in $src.Entries) {
    if ($e.FullName -eq '' -or $e.FullName -like '*/') { continue }   # skip dirs
    $isArsc = $e.Name -like 'resources*.arsc'
    $ni=$dst.CreateEntry($e.FullName)
    if ($isArsc) { $ni.CompressionMethod = [System.IO.Compression.CompressionMethod]::None }
    $si=$e.Open()
    $di=$ni.Open()
    $si.CopyTo($di)
    $si.Close()
    $di.Close()
    if ($isArsc) { $stored++ } else { $deflated++ }
}
$dst.Dispose()
$src.Dispose()
"entries: deflated=$deflated stored=$stored"
"out: $out = " + (Get-Item $out).Length + " bytes"
