# datpeek.ps1 — parse stlua.dat, dump a few method rows (nargs/kinds/minfo_rva/flags)
param([string]$Path = 'D:\agens\stlua\out\stlua.dat')
$b = [System.IO.File]::ReadAllBytes($Path)
function U32([byte[]]$a,[int]$o){ $v = [uint32]([uint32]$a[$o] -bor ([uint32]$a[$o+1] -shl 8) -bor ([uint32]$a[$o+2] -shl 16) -bor ([uint32]$a[$o+3] -shl 24)); return $v }
function U16([byte[]]$a,[int]$o){ $v = [uint16]([uint16]$a[$o] -bor ([uint16]$a[$o+1] -shl 8)); return $v }

$version = U32 $b 4; $nM = U32 $b 8; $nT = U32 $b 12; $nS = U32 $b 16; $poolLen = U32 $b 20
$methodsOff = U32 $b 24; $typeOff = U32 $b 28; $strOff = U32 $b 32; $poolOff = U32 $b 36
"dat {0} bytes  n_methods={1} n_typeinfo={2} methods_off={3} namepool_off={4} poolLen={5}" -f $b.Length,$nM,$nT,$methodsOff,$poolOff,$poolLen

$MSZ=32
function MRow([int]$i){
  $o = $methodsOff + $i*$MSZ
  $code = U32 $b $o; $minfo = U32 $b ($o+4); $nameOff = U32 $b ($o+8)
  $nameLen = U16 $b ($o+12)
  $nargs = [int]$b[$o+14]; $kinds = U32 $b ($o+16); $ret = [int]$b[$o+21]; $flags = [int]$b[$o+22]
  [psobject]@{i=$i;code=$code;minfo=$minfo;nameOff=$nameOff;nameLen=$nameLen;nargs=$nargs;kinds=$kinds;ret=$ret;flags=$flags}
}
function MName($r){ $s=$poolOff+$r.nameOff; $l=$r.nameLen; if($s -lt 0 -or ($s+$l) -gt $b.Length){ return '?' }; [System.Text.Encoding]::UTF8.GetString($b, $s, $l) }
function KNames($r){ $s=''; for($i=0;$i -lt $r.nargs;$i++){ $k=($r.kinds -shr ($i*3)) -band 7; $s += @('void','i32','i64','f32','f64','ptr')[$k] + ',' }; $s }

# pre-compute all rows once
$rows = New-Object 'System.Collections.Generic.List[object]'
for($i=0;$i -lt $nM;$i++){ $r=MRow $i; $r.name=(MName $r); $rows.Add($r) }
$fast=@($rows | Where-Object { $_.flags -band 1 }).Count
"FAST_OK (minfo present) = {0}" -f $fast

foreach($q in @('Gem','gem','Coin','coin','Wallet','Balance','Save','Player','Economy','Currency')){
  $hits = @($rows | Where-Object { $_.name -like "*$q*" } | Select-Object -First 5)
  if($hits.Count){
    "=== query `"$q`" ===" | Write-Host
    foreach($r in $hits){
      ("  m#{0} {1}  nargs={2} kinds=({3}) ret={4} flags=0x{5:x} minfo={6:x} code={7:x}" -f $r.i,$r.name,$r.nargs,(KNames $r),$r.ret,$r.flags,$r.minfo,$r.code) | Write-Host
    }
  }
}

# minfo coverage (from the pre-computed $rows)
$allWith = @($rows | Where-Object { [uint32]$_.minfo -ne 0 })
$gameAll = @($rows | Where-Object { $_.name -like "StickWar.*" })
$gameWith = @($gameAll | Where-Object { [uint32]$_.minfo -ne 0 })
"total methods                 : {0}" -f $rows.Count
"with minfo_rva != 0           : {0}  ({1:P0})" -f $allWith.Count,([double]$allWith.Count/$rows.Count)
"StickWar.* methods           : {0}" -f $gameAll.Count
"StickWar.* WITH minfo        : {0}" -f $gameWith.Count
"--- StickWar methods WITH minfo (fastx-callable), first 40 ---" | Write-Host
$gameWith | Select-Object -First 40 | ForEach-Object {
  ("  m#{0} {1}  nargs={2} kinds=({3}) ret={4} minfo={5:x} code={6:x}" -f $_.i,$_.name,$_.nargs,(KNames $_),$_.ret,$_.minfo,$_.code) | Write-Host
}
