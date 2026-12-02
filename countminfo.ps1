# countminfo.ps1 — how many dat methods have minfo_rva != 0, and are they in game ns
param([string]$Path = 'D:\agens\stlua\out\stlua.dat')
$b = [System.IO.File]::ReadAllBytes($Path)
function U32([byte[]]$a,[int]$o){ $v = [uint32]([uint32]$a[$o] -bor ([uint32]$a[$o+1] -shl 8) -bor ([uint32]$a[$o+2] -shl 16) -bor ([uint32]$a[$o+3] -shl 24)); return $v }
function U16([byte[]]$a,[int]$o){ $v = [uint16]([uint16]$a[$o] -bor ([uint16]$a[$o+1] -shl 8)); return $v }
$nM = [int](U32 $b 8)
$methodsOff = [int](U32 $b 24)
$poolOff = [int](U32 $b 36)
$MSZ = 32
$tot=0; $with=0; $game=0; $gameWith=0
$sample=@()
for($i=0;$i -lt $nM;$i++){
  $o = $methodsOff + $i*$MSZ
  $mr = U32 $b ($o+4)
  $nameOff = U32 $b $o; $nameLen = [int](U16 $b ($o+12))
  $s = $poolOff + $nameOff
  $nm = if($s -ge 0 -and ($s+$nameLen) -le $b.Length){ [System.Text.Encoding]::UTF8.GetString($b,$s,$nameLen) } else { '?' }
  $tot++
  $isGame = ($nm -like "StickWar.*")
  if($isGame){ $game++ }
  if($mr -ne 0){
    $with++
    if($isGame){ $gameWith++; if($sample.Count -lt 30){ $sample += ("  m#{0} {1} minfo={2:x}" -f $i,$nm,$mr) } }
  }
}
"total methods        : {0}" -f $tot
"with minfo_rva != 0  : {0}  ({1:P0})" -f $with,([double]$with/$tot)
"StickWar.* methods   : {0}" -f $game
"StickWar.* WITH minfo: {0}" -f $gameWith
"--- sample game methods with minfo ---"
$sample | ForEach-Object { Write-Host $_ }
