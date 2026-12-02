# datdump.ps1 — parse stlua.dat, list static+FAST_OK simple-signature methods.
$Path = "D:\agens\stlua\out\stlua.dat"
$b = [System.IO.File]::ReadAllBytes($Path)
function U32([int]$o){ [BitConverter]::ToInt32($b, $o) }
function U16([int]$o){ [BitConverter]::ToInt16($b, $o) }
function S([int]$o,[int]$l){ [System.Text.Encoding]::UTF8.GetString($b, $o, $l) }

$ver   = U32 4
$nm    = U32 8
$nt    = U32 12
$ns    = U32 16
$npl   = U32 20
$mOff  = U32 24
$npOff = U32 36
Write-Host "magic=$([System.Text.Encoding]::ASCII.GetString($b,0,4)) ver=$ver n_methods=$nm n_typeinfo=$nt n_strings=$ns"
Write-Host "methods_off=0x$mOff`x namepool_off=0x$npOff`x npl=$npl"

$RETK = @('void','i32','i64','f32','f64','ptr')
$cand = New-Object System.Collections.Generic.List[object]
for($i=0; $i -lt $nm; $i++){
  $o = $mOff + $i*32
  $codeRva  = U32 $o
  $minfoRva = U32 ($o+4)
  $nameOff  = U32 ($o+8)
  $nameLen  = [int](U16 ($o+12))
  $nargs    = $b[$o+14]
  $kinds    = U32 ($o+16)
  $retKind  = $b[$o+20]
  $flags    = $b[$o+21]
  if($minfoRva -eq 0){ continue }
  if( ($flags -band 1) -eq 0 ){ continue }   # FAST_OK
  if( ($flags -band 2) -ne 0 ){ continue }   # skip INSTANCE -> static only
  $ok=$true
  for($a=0; $a -lt $nargs; $a++){ if( (($kinds -shr ($a*3)) -band 7) -in 3,4 ){ $ok=$false; break } }
  if(-not $ok){ continue }
  if($retKind -notin 0,1,2,5){ continue }
  $cand.Add([pscustomobject]@{idx=$i; code=$codeRva; minfo=$minfoRva; nargs=$nargs; ret=$RETK[$retKind]; name=(S $nameOff $nameLen)})
}
Write-Host "`nstatic+fast_ok+no-f/d-args: $($cand.Count) candidates"
$zero = $cand | Where-Object { $_.nargs -eq 0 }
Write-Host "0-arg static fast_ok: $($zero.Count)"
$shown=0
foreach($c in $zero){
  if($c.name -match '^(System|UnityEngine|Unity|Mono)'){
    Write-Host ("  [{0,5}] ret={1,-4}  {2}   (code=0x{3:x} minfo=0x{4:x})" -f $c.idx,$c.ret,$c.name,$c.code,$c.minfo)
    $shown++
    if($shown -ge 50){break}
  }
}
Write-Host "(shown $shown)"
