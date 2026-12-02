# datpeek2.ps1 — count minfo methods + list static-getter candidates
param([string]$Path = 'D:\agens\stlua\out\stlua.dat')
$b = [System.IO.File]::ReadAllBytes($Path)
function U32([byte[]]$a,[int]$o){ $v = [uint32]([uint32]$a[$o] -bor ([uint32]$a[$o+1] -shl 8) -bor ([uint32]$a[$o+2] -shl 16) -bor ([uint32]$a[$o+3] -shl 24)); return $v }
function U16([byte[]]$a,[int]$o){ $v = [uint16]([uint16]$a[$o] -bor ([uint16]$a[$o+1] -shl 8)); return $v }

$nM = U32 $b 8
$methodsOff = U32 $b 24
$poolOff = U32 $b 36
$MSZ = 32
"n_methods={0} methods_off={1} pool_off={2}" -f $nM,$methodsOff,$poolOff

function MName([int]$nameOff,[int]$nameLen){ $s = $poolOff + $nameOff; if($s -lt 0 -or ($s+$nameLen) -gt $b.Length){ return '?' }; [System.Text.Encoding]::UTF8.GetString($b,$s,$nameLen) }

$withMinfo = 0
$gameMinfo = 0
$cands = @()
for($i = 0; $i -lt $nM; $i++){
  $o = $methodsOff + $i*$MSZ
  $mr = U32 $b ($o+4)
  if($mr -eq 0){ continue }
  $withMinfo++
  $nameOff = U32 $b $o
  $nameLen = U16 $b ($o+12)
  $nargs = [int]$b[$o+14]
  $kinds = U32 $b ($o+16)
  $code = U32 $b $o
  $nm = MName $nameOff $nameLen
  if($nm -like "StickWar.*" -or $nm -like "UnityEngine.*"){ $gameMinfo++ }
  # static-getter candidate: name starts get_, exactly 1 kind entry, that entry is ptr(5) => 0 user args
  if($nm -like "get_*" -and $nargs -eq 1 -and $kinds -eq 5){
    $cands += ("  m#{0} {1}  minfo={2:x} code={3:x}" -f $i,$nm,$mr,$code)
  }
}
"with minfo_rva!=0 : {0}   (game/unity among them: {1})" -f $withMinfo,$gameMinfo
"static-getter candidates (get_*,nargs=1,kinds=ptr), first 30:"
$cands | Select-Object -First 30 | ForEach-Object { Write-Host $_ }
"total candidates: {0}" -f $cands.Count
