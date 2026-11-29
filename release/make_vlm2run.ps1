<#
  make_vlm2run.ps1 - build vlm2run.cof from your own Samsung DVD-N501 BIOS dump.

  usage: powershell -NoProfile -ExecutionPolicy Bypass -File make_vlm2run.ps1 [BIOS] [-App vlm2app.cof] [-Out vlm2run.cof]

  VLM-2 lives inside the N501's Presentation Engine (PE v1.3.45), a packed COFF at
  flash offset 0x60000. This script, a PowerShell port of tools/repack.py and
  tools/merge.py:
    1. carves that COFF out of the 2 MB flash dump,
    2. inflates its sections (raw deflate), rebuilding the unpacked PE image,
    3. checks the image's MD5 against the known N501 v1.2 PE,
    4. merges the PE sections (at their original addresses) into vlm2app.cof,
       the VLM-2 runner shim, giving vlm2run.cof for Nuance.

  The PE is Samsung / VM Labs code and is not distributed with this package;
  it comes only from the BIOS file you supply.

  Without a BIOS argument, the first 2 MB file in this folder named *.nic11,
  *.nic, *.bin or *.rom whose PE matches is used (FlashEEPROM.bin, Nuance's own
  flash file, is skipped).
#>
param(
    [string]$Bios,
    [string]$App,
    [string]$Out
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $App) { $App = Join-Path $here 'vlm2app.cof' }
if (-not $Out) { $Out = Join-Path $here 'vlm2run.cof' }

$PE_OFFSET   = 0x60000
$FLASH_SIZE  = 2097152
$PE_MD5      = '480df60409eafdae1fb8c5140703c619'   # unpacked PE v1.3.45 (DVD-N501 BIOS v1.2)
$PE_REGION   = [uint32]2152726528                   # 0x80500000: PE sections at or above this go in
                                                    # (PowerShell 5.1 reads 0x8... literals as negative int32)
$COMPRESSED  = [uint32]0x00010000                   # section flag: payload is raw deflate

# ---- big-endian helpers
function U16([byte[]]$b, [int]$o) { return [int](([int]$b[$o] -shl 8) -bor $b[$o + 1]) }
function U32([byte[]]$b, [int]$o) {
    return [uint32](([uint32]$b[$o] -shl 24) -bor ([uint32]$b[$o + 1] -shl 16) -bor ([uint32]$b[$o + 2] -shl 8) -bor [uint32]$b[$o + 3])
}
function Put16([System.IO.Stream]$s, [int]$v) { $s.WriteByte(($v -shr 8) -band 0xff); $s.WriteByte($v -band 0xff) }
function Put32([System.IO.Stream]$s, [uint32]$v) {
    $s.WriteByte([byte](($v -shr 24) -band 0xff)); $s.WriteByte([byte](($v -shr 16) -band 0xff))
    $s.WriteByte([byte](($v -shr 8) -band 0xff));  $s.WriteByte([byte]($v -band 0xff))
}
function Slice([byte[]]$b, [int]$o, [int]$n) { $r = New-Object byte[] $n; [Array]::Copy($b, $o, $r, 0, $n); return ,$r }
function Md5Hex([byte[]]$b) {
    $m = [System.Security.Cryptography.MD5]::Create()
    return (($m.ComputeHash($b) | ForEach-Object { $_.ToString('x2') }) -join '')
}
function Inflate([byte[]]$b) {
    $in = New-Object System.IO.MemoryStream(,$b)
    $z = New-Object System.IO.Compression.DeflateStream($in, [System.IO.Compression.CompressionMode]::Decompress)
    $o = New-Object System.IO.MemoryStream
    $z.CopyTo($o); $z.Dispose()
    return ,$o.ToArray()
}

# ---- COFF reader (VM Labs COFF: magic 0x0120, 44-byte section headers)
function Read-Coff([byte[]]$d, [string]$what) {
    if ($d.Length -lt 20 -or (U16 $d 0) -ne 0x0120) { throw "$what is not a VM Labs COFF" }
    $ns = U16 $d 2; $oh = U16 $d 16
    $c = @{ ns = $ns; ts = (U32 $d 4); flags = (U16 $d 18); opt = (Slice $d 20 $oh); secs = @() }
    if ($null -eq $c.opt) { $c.opt = [byte[]]::new(0) }   # an empty array from a function comes back as $null
    $o = 20 + $oh
    for ($i = 0; $i -lt $ns; $i++) {
        $s = @{
            name = (Slice $d $o 8); pa = (U32 $d ($o + 8)); va = (U32 $d ($o + 12))
            sz = (U32 $d ($o + 16)); ptr = (U32 $d ($o + 20)); flags = (U32 $d ($o + 40)); data = $null
        }
        $s.label = ([Text.Encoding]::ASCII.GetString($s.name)).TrimEnd([char]0)
        $c.secs += ,$s
        $o += 44
    }
    return $c
}

# ---- 1. carve + 2. unpack the PE (as tools/repack.py)
function Get-PeImage([string]$path) {
    $f = [IO.File]::ReadAllBytes($path)
    if ($f.Length -ne $FLASH_SIZE) { return $null }
    $d = Slice $f $PE_OFFSET ($f.Length - $PE_OFFSET)
    if ((U16 $d 0) -ne 0x0120) { return $null }
    try { $pe = Read-Coff $d 'PE' } catch { return $null }
    foreach ($s in $pe.secs) {
        if ($s.ptr -ne 0) {
            if ($s.sz -ne 0) {
                if ($s.ptr + $s.sz -gt $d.Length) { return $null }
                $raw = Slice $d $s.ptr $s.sz
                if ($s.flags -band $COMPRESSED) {
                    try { $s.data = Inflate $raw } catch { return $null }
                } else { $s.data = $raw }
            } else { $s.data = [byte[]]::new(0) }
        }
    }
    # rebuild the unpacked COFF exactly as repack.py writes it, for the MD5 check
    $hdr = 20 + $pe.opt.Length + 44 * $pe.ns
    $total = [uint32]$hdr
    foreach ($s in $pe.secs) { if ($null -ne $s.data) { $total += [uint32]$s.data.Length } }
    $m = New-Object System.IO.MemoryStream
    Put16 $m 0x0120; Put16 $m $pe.ns; Put32 $m $pe.ts; Put32 $m $total; Put32 $m 0; Put16 $m $pe.opt.Length; Put16 $m $pe.flags
    $m.Write($pe.opt, 0, $pe.opt.Length)
    $pos = [uint32]$hdr
    foreach ($s in $pe.secs) {
        $m.Write($s.name, 0, 8); Put32 $m $s.pa; Put32 $m $s.va
        if ($null -ne $s.data) { Put32 $m $s.data.Length; Put32 $m $pos; $pos += [uint32]$s.data.Length }
        else { Put32 $m $s.sz; Put32 $m 0 }
        Put32 $m $total; Put32 $m $total; Put32 $m 0; Put32 $m 0; Put32 $m $s.flags
    }
    foreach ($s in $pe.secs) { if ($null -ne $s.data) { $m.Write($s.data, 0, $s.data.Length) } }
    $img = $m.ToArray()
    if ((Md5Hex $img) -ne $PE_MD5) { return $null }
    # the sections as merge.py reads them back from that image: data only if it has bytes
    foreach ($s in $pe.secs) {
        if ($null -ne $s.data) { $s.sz = [uint32]$s.data.Length; if ($s.data.Length -eq 0) { $s.data = $null } }
    }
    return $pe
}

# ---- find the BIOS
$pe = $null
if ($Bios) {
    if (-not (Test-Path -LiteralPath $Bios)) { Write-Host "BIOS file not found: $Bios"; exit 2 }
    $Bios = (Resolve-Path -LiteralPath $Bios).Path
    $pe = Get-PeImage $Bios
    if (-not $pe) {
        Write-Host "$Bios"
        Write-Host "is not the Samsung DVD-N501 BIOS v1.2 (2 MB flash dump, PE v1.3.45 at 0x60000)."
        exit 3
    }
} else {
    $cands = Get-ChildItem -LiteralPath $here -File |
        Where-Object { $_.Length -eq $FLASH_SIZE -and $_.Name -ne 'FlashEEPROM.bin' -and $_.Extension -match '^\.(nic\d*|bin|rom)$' }
    foreach ($c in $cands) { $pe = Get-PeImage $c.FullName; if ($pe) { $Bios = $c.FullName; break } }
    if (-not $pe) {
        Write-Host "No Samsung DVD-N501 BIOS v1.2 found in $here"
        Write-Host "Copy your dump (e.g. dvd-n501_xaa_ver1.2.nic11, 2 MB) into this folder,"
        Write-Host "or drag it onto VLM2.bat."
        exit 4
    }
}
Write-Host "BIOS: $Bios (PE v1.3.45, MD5 OK)"

# ---- 4. merge (as tools/merge.py)
if (-not (Test-Path -LiteralPath $App)) { Write-Host "missing $App"; exit 5 }
$ad = [IO.File]::ReadAllBytes($App)
$shim = Read-Coff $ad 'vlm2app.cof'
foreach ($s in $shim.secs) { if ($s.ptr -ne 0 -and $s.sz -ne 0) { $s.data = Slice $ad $s.ptr $s.sz } }

$peSecs = @($pe.secs | Where-Object { $null -ne $_.data -and $_.pa -ge $PE_REGION -and $_.label -ne 'pejmp' })
foreach ($a in $shim.secs) {
    if ($a.sz -eq 0) { continue }
    foreach ($p in $pe.secs) {
        if ($p.sz -eq 0 -or $p.pa -lt $PE_REGION) { continue }
        if ([int64]$a.pa -lt ([int64]$p.pa + $p.sz) -and [int64]$p.pa -lt ([int64]$a.pa + $a.sz)) {
            Write-Host ("overlap: app {0} {1:x8} vs PE {2} {3:x8}" -f $a.label, $a.pa, $p.label, $p.pa); exit 6
        }
    }
}
$secs = @($shim.secs) + $peSecs
$hdr = 20 + $shim.opt.Length + 44 * $secs.Count
$total = [uint32]$hdr
foreach ($s in $secs) { if ($null -ne $s.data) { $total += [uint32]$s.data.Length } }
$m = New-Object System.IO.MemoryStream
Put16 $m 0x0120; Put16 $m $secs.Count; Put32 $m $shim.ts; Put32 $m $total; Put32 $m 0; Put16 $m $shim.opt.Length; Put16 $m $shim.flags
$m.Write($shim.opt, 0, $shim.opt.Length)
$pos = [uint32]$hdr
foreach ($s in $secs) {
    $m.Write($s.name, 0, 8); Put32 $m $s.pa; Put32 $m $s.va
    if ($null -ne $s.data) { Put32 $m $s.data.Length; Put32 $m $pos; $pos += [uint32]$s.data.Length }
    else { Put32 $m $s.sz; Put32 $m 0 }
    Put32 $m $total; Put32 $m $total; Put32 $m 0; Put32 $m 0; Put32 $m $s.flags
}
foreach ($s in $secs) { if ($null -ne $s.data) { $m.Write($s.data, 0, $s.data.Length) } }
[IO.File]::WriteAllBytes($Out, $m.ToArray())
Write-Host ("wrote {0}: {1} app + {2} PE sections, {3} bytes" -f $Out, $shim.secs.Count, $peSecs.Count, $m.Length)
exit 0
