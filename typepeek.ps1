# typepeek.ps1 — inspect sl_typeinfo_t rows: rva (class ptr RVA) + names, focus game classes
param([string]$Path = 'D:\agens\stlua\out\stlua.dat')
$b = [System.IO.File]::ReadAllBytes($Path)
function U32([byte[]]$a,[int]$o){ $v = [uint32]([uint32]$a[$o] -bor ([uint32]$a[$o+1] -shl 8) -bor ([uint32]$a[$o+2] -shl 16) -bor ([uint32]$a[$o+3] -shl 24)); return $v }
function U16([byte[]]$a,[int]$o){ $v = [uint16]([uint16]$a[$o] -bor ([uint16]$a[$o+1] -shl 8)); return $v }
$nT = U32 $b 12; $typeOff = U32 $b 28; $poolOff = U32 $b 36
$TSZ = 12
"n_typeinfo={0} typeinfo_off={1}" -f $nT,$typeOff
$withRva=0; $game=@(); $live=@()
for($i = 0; $i -lt $nT; $i++){
  $o = $typeOff + $i*$TSZ
  $rva = U32 $b $o
  $nameOff = U32 $b ($o+4); $nameLen = [int](U16 $b ($o+8))
  $s = $poolOff + $nameOff
  $nm = if($s -ge 0 -and ($s+$nameLen) -le $b.Length){ [System.Text.Encoding]::UTF8.GetString($b,$s,$nameLen) } else { '?' }
  if($rva -ne 0){ $withRva++ }
  if($nm -like "StickWar*" -and $rva -ne 0){ if($game.Count -lt 30){ $game += ("  t#{0} {1}  rva={2:x}" -f $i,$nm,$rva) } }
  if($nm -match "Menu|Lobby|Main|Landing|Title|Root|App|Controller|Scene|Camera|Audio" -and $rva -ne 0){ if($live.Count -lt 50){ $live += ("  t#{0} {1}  rva={2:x}" -f $i,$nm,$rva) } }
}
"typeinfo with rva!=0 : {0} / {1}" -f $withRva,$nT
"--- StickWar classes WITH rva (live class ptr = base+rva), first 30 ---"
$game | ForEach-Object { Write-Host $_ }
"--- likely-alive BCL/Unity types WITH rva, first 30 ---"
$live | Select-Object -First 30 | ForEach-Object { Write-Host $_ }
