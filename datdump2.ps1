# datdump2.ps1 — full static+fast_ok list + keyword search.
$b=[System.IO.File]::ReadAllBytes('D:\agens\stlua\out\stlua.dat')
function U32([int]$o){ [BitConverter]::ToInt32($b,$o) }
function U16([int]$o){ [BitConverter]::ToInt16($b,$o) }
function S([int]$o,[int]$l){ [System.Text.Encoding]::UTF8.GetString($b,$o,$l) }
$nm=[int](U32 8); $mOff=132
$RETK=@('void','i32','i64','f32','f64','ptr')
$all=New-Object System.Collections.Generic.List[object]
for($i=0;$i -lt $nm;$i++){
  $o=$mOff+$i*32
  $minfo=U32($o+4)
  if($minfo -eq 0){continue}
  $nargs=$b[$o+14]; $kinds=U32($o+16); $ret=$b[$o+20]; $flags=$b[$o+21]
  if(($flags -band 1)-eq 0){continue}
  if(($flags -band 2)-ne 0){continue}   # static only
  $noff=U32($o+8); $nlen=[int](U16($o+12))
  $ok=$true
  for($a=0;$a -lt $nargs;$a++){ if( (($kinds -shr($a*3)) -band 7) -in 3,4 ){$ok=$false;break} }
  if(-not $ok){continue}
  $all.Add([pscustomobject]@{i=$i;code=(U32 $o);minfo=$minfo;n=$nargs;ret=$RETK[$ret];name=(S $noff $nlen)})
}
Write-Host "ALL static+fast_ok (no f/d args): $($all.Count)"
# clean-name filter: has a dot namespace, no 'Close'/'thunk', show 0-2 arg
$clean=$all | Where-Object { $_.name -match '[A-Za-z]+\.[A-Za-z]+' -and ($_.n -le 2) } | Select-Object -First 200
Write-Host "`n--- clean-ish static candidates (n<=2):"
$shown=0
foreach($c in $clean){
  if($c.name -notmatch '^\$\$' -and $shown -lt 70){
    Write-Host ("[{0,5}] {1,-4} n={2}  {3}" -f $c.i,$c.ret,$c.n,$c.name)
    $shown++
  }
}
Write-Host "`n--- keyword hits:"
foreach($k in 'TickCount','Random','Version','Application','get_time','get_deltaTime','Platform','Debug','GC','Assembly','IntPtr','Object..GetHashCode'){
  $h=$all | Where-Object { $_.name -match [regex]::Escape($k) } | Select-Object -First 6
  foreach($x in $h){ Write-Host ("  KW {0,-12} [{1,5}] {2,-4} n={3}  {4}" -f $k,$x.i,$x.ret,$x.n,$x.name) }
}
