# statpeek.ps1 — find likely-STATIC game accessor methods (singletons) with minfo.
# A static getter returns a live instance -> call via fastx(obj=nil) -> get instance ptr.
# dat layout: hdr n_methods@8, methods_off@24, namepool_off@36.
# method row (32B): code@0 minfo@4 name_off@8 name_len@12 nargs@14 kinds@16 ret_kind@20
param([string]$Path = 'D:\agens\stlua\out\stlua.dat')
$b = [System.IO.File]::ReadAllBytes($Path)
function U32([byte[]]$a,[int]$o){ $v = [uint32]([uint32]$a[$o] -bor ([uint32]$a[$o+1] -shl 8) -bor ([uint32]$a[$o+2] -shl 16) -bor ([uint32]$a[$o+3] -shl 24)); return $v }
function U16([byte[]]$a,[int]$o){ $v = [uint16]([uint16]$a[$o] -bor ([uint16]$a[$o+1] -shl 8)); return $v }
$nM = U32 $b 8; $mOff = U32 $b 24; $npOff = U32 $b 36
$MSZ = 32
function mName([int]$mi){
  $o = $mOff + $mi*$MSZ
  $nOff = U32 $b ($o+8); $nLen = [int](U16 $b ($o+12))
  $s = $npOff + $nOff
  if($s -lt 0 -or ($s+$nLen) -gt $b.Length){ return '?' }
  return [System.Text.Encoding]::UTF8.GetString($b,$s,$nLen)
}
"n_methods={0} methods_off={1} namepool_off={2}" -f $nM,$mOff,$npOff
foreach($pat in @('Instance','Current','Singleton','get_Gold','get_Gem','get_Coin','Wallet','get_Data','GameData','PlayerData','Economy')){
  $hits = @()
  for($i = 0; $i -lt $nM; $i++){
    $o = $mOff + $i*$MSZ
    $minfo = U32 $b ($o+4)
    if($minfo -eq 0){ continue }
    $name = mName $i
    if($name -like "StickWar*" -and $name -like "*$pat*"){
      $code = U32 $b $o
      $nargs = [int]($b[$o+14]); $ret = [int]($b[$o+20])
      $k0=[int]$b[$o+16]; $k1=[int]$b[$o+17]; $k2=[int]$b[$o+18]; $k3=[int]$b[$o+19]
      $hits += ("  m#{0} {1}  minfo={2:x} code={3:x} n={4} ret={5} kinds=({6},{7},{8},{9})" -f $i,$name,$minfo,$code,$nargs,$ret,$k0,$k1,$k2,$k3)
      if($hits.Count -ge 12){ break }
    }
  }
  "--- pattern '$pat' : $($hits.Count) ---"
  $hits | ForEach-Object { Write-Host $_ }
}
