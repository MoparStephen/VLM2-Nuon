<#
  make_zip.ps1 - assemble the VLM-2 release ZIP (one flat folder: Nuance + runner).

  usage: powershell -NoProfile -ExecutionPolicy Bypass -File release\make_zip.ps1 `
           -NuanceDir <folder with the built Nuance.exe, bios.cof, bootload.cof, minibios*.cof, *.vs, *.fs> `
           -Flash <FlashEEPROM.bin from the official Nuance release> `
           -NuanceLicense <Nuance License.txt> [-Version 1.0]

  Takes vlm2app.cof, vlm2run.c, Makefile and vlm2.wav from ..\shim, and VLM2.bat,
  make_vlm2run.ps1, nuance.cfg and README.txt from this folder. Writes
  release\out\VLM2-Nuon-<Version>.zip.

  Never packs vlm2run.cof (it contains the PE), a NUON.VLM bank or a BIOS dump; the
  script refuses if one of them ends up in the folder.
#>
param(
    [Parameter(Mandatory = $true)][string]$NuanceDir,
    [Parameter(Mandatory = $true)][string]$Flash,
    [Parameter(Mandatory = $true)][string]$NuanceLicense,
    [string]$Version = '1.0'
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$shim = Join-Path (Split-Path -Parent $here) 'shim'
$name = "VLM2-Nuon-$Version"
$outDir = Join-Path $here 'out'
$stage = Join-Path $outDir $name
$zip = Join-Path $outDir "$name.zip"

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path (Join-Path $stage 'src') | Out-Null

$nuanceFiles = 'Nuance.exe', 'bios.cof', 'bootload.cof', 'minibios.cof', 'minibiosX.cof',
               'video_generic.vs', 'video_m32_o32.fs', 'video_m32_o32_crt.fs'
foreach ($f in $nuanceFiles) { Copy-Item -LiteralPath (Join-Path $NuanceDir $f) -Destination $stage }
Copy-Item -LiteralPath $Flash -Destination (Join-Path $stage 'FlashEEPROM.bin')
Copy-Item -LiteralPath $NuanceLicense -Destination (Join-Path $stage 'License-Nuance.txt')
foreach ($f in 'VLM2.bat', 'make_vlm2run.ps1', 'nuance.cfg', 'README.txt') {
    Copy-Item -LiteralPath (Join-Path $here $f) -Destination $stage
}
Copy-Item -LiteralPath (Join-Path $shim 'vlm2app.cof') -Destination $stage
Copy-Item -LiteralPath (Join-Path $shim 'vlm2.wav') -Destination $stage
Copy-Item -LiteralPath (Join-Path $shim 'vlm2run.c') -Destination (Join-Path $stage 'src')
Copy-Item -LiteralPath (Join-Path $shim 'Makefile') -Destination (Join-Path $stage 'src')

# guard: nothing derived from the firmware
$bad = Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object {
    $_.Name -match '^(vlm2run\.cof|nuon.*\.vlm|pvd\.bin|.*\.nic\d*|pe_unpacked\.cof|vlm_builtin\.blob)$'
}
if ($bad) { throw ("refusing to pack: " + (($bad | ForEach-Object Name) -join ', ')) }
# the flash must be Nuance's own file, not a player dump (an N501 dump has the PE at 0x60000)
$fb = [IO.File]::ReadAllBytes((Join-Path $stage 'FlashEEPROM.bin'))
if ($fb.Length -ge 0x60002 -and $fb[0x60000] -eq 0x01 -and $fb[0x60001] -eq 0x20) {
    throw 'FlashEEPROM.bin looks like a DVD-N501 BIOS dump; use the one from the official Nuance release'
}

if (Test-Path $zip) { Remove-Item -Force $zip }
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
# entries added one by one with '/' separators (PowerShell 5.1's ZipFile and
# Compress-Archive both write '\', which other unzip tools treat as part of the name)
$za = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($f in Get-ChildItem -LiteralPath $stage -Recurse -File) {
        $rel = $name + '/' + $f.FullName.Substring($stage.Length + 1).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $f.FullName, $rel, [IO.Compression.CompressionLevel]::Optimal)
    }
} finally { $za.Dispose() }
Write-Host "wrote $zip ($([math]::Round((Get-Item $zip).Length / 1MB, 1)) MB)"
