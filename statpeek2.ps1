# statpeek2.ps1 — flags analysis + list STATIC StickWar methods (minfo!=0 && !(flags&2)).
# flags@o+21: bit0 FAST_OK, bit1 INSTANCE. static => !(flags & 2).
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
$flagDist = @{}
$swMinfo = 0; $swStatic = 0
$staticHits = @()
for($i = 0; $i -lt $nM; $i++){
  $o = $mOff + $i*$MSZ
  $minfo = U32 $b ($o+4)
  $flags = [int]$b[$o+21]
  $name = mName $i
  if($minfo -ne 0 -and $name -like 'StickWar*'){
    $swMinfo++
    $flagDist[$flags] = [int]$flagDist[$flags] + 1
    if(($flags -band 2) -eq 0){
      $swStatic++
      if($staticHits.Count -lt 40){
        $code = U32 $b $o
        $nargs = [int]($b[$o+14]); $ret = [int]($b[$o+20])
        $k0=[int]$b[$o+16]; $k1=[int]$b[$o+17]; $k2=[int]$b[$o+18]; $k3=[int]$b[$o+19]
        $staticHits += ("  m#{0} {1}  minfo={2:x} n={3} ret={4} kinds=({5},{6},{7},{8})" -f $i,$name,$minfo,$nargs,$ret,$k0,$k1,$k2,$k3)
      }
    }
  }
}
"n_methods=$nM ; StickWar with minfo=$swMinfo ; of which static(!INSTANCE)=$swStatic"
"flags distribution (StickWar+minfo): " + (($flagDist.GetEnumerator() | Sort-Object Name | ForEach-Object { "flags={0}x{1}" -f $_.Name, $_.Value }) -join '  ')
"--- first 40 STATIC StickWar methods (minfo!=0, flags&2==0) ---"
$staticHits | ForEach-Object { Write-Host $_ }
