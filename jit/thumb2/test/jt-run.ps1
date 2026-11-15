# Differential jit-test run on the phone: each test under Baseline (--no-ion --baseline-eager);
# when that exits nonzero, the interpreter run decides whether it is a JIT regression.
param([string[]]$Dirs = @('baseline'), [switch]$NoPush, [string]$Out = "$PSScriptRoot\jt-results.txt", [int]$Timeout = 90, [int]$Skip = 0)
$ErrorActionPreference = 'Continue'
$rfx = 'C:\rfx\tools\rfx\rfx.ps1'
$src = 'C:\rfx\uxp\js\src\jit-test'
$phone = 'C:\Data\Users\Public\Documents\retrofox\jit\jt'
$js = 'C:\Data\Users\Public\Documents\retrofox\jit\js.exe'

if (-not $NoPush) {
    $groups = @(Get-ChildItem "$src\lib" -File | Group-Object DirectoryName)
    foreach ($d in $Dirs) { $groups += @(Get-ChildItem "$src\tests\$d" -Recurse -File | Group-Object DirectoryName) }
    foreach ($g in $groups) {
        $rel = $g.Name.Substring($src.Length).TrimStart('\')
        $files = @($g.Group.FullName)
        & $rfx push @files -To "$phone\$rel" 2>&1 | Out-Null
    }
    "pushed $($groups.Count) folders"
}

function RunOne([string]$file, [string[]]$flags) {
    $rel = $file.Substring($src.Length).TrimStart('\')
    $p = "$phone\$rel"
    $dir = (Split-Path $p) -replace '\\', '/'
    $expr = "const platform='win32'; const libdir='$($phone -replace '\\','/')/lib/'; const scriptdir='$dir/'"
    $a = "-f $phone\lib\prologue.js $($flags -join ' ') -e `"$expr`" -f $p"
    $o = & $rfx debug $js $a -Timeout $Timeout *>&1 | Out-String
    $code = $LASTEXITCODE
    $crash = $o -match 'rfxdev crash report'
    [pscustomobject]@{ code = $code; crash = $crash; out = $o }
}

$tests = foreach ($d in $Dirs) { Get-ChildItem "$src\tests\$d" -Recurse -Filter *.js | Where-Object { $_.Name -ne 'shell.js' } }
"tests: $($tests.Count)" | Tee-Object -FilePath $Out
$n = 0; $pass = 0; $same = 0; $bad = @()
foreach ($t in $tests) {
    $n++
    if ($n -le $Skip) { continue }
    if ($n % 25 -eq 0) { "progress $n/$($tests.Count) pass $pass same $same fail $($bad.Count)" | Add-Content $Out }
    $first = Get-Content $t.FullName -TotalCount 1
    if ($first -match '\|jit-test\|.*\bslow\b') { "SKIP slow  $($t.Name)" | Add-Content $Out; continue }
    $r = RunOne $t.FullName @('--no-ion', '--baseline-eager')
    if ($r.code -eq 0 -and -not $r.crash) { $pass++; continue }
    $i = RunOne $t.FullName @('--no-ion', '--no-baseline')
    $rel = $t.FullName.Substring($src.Length + 7)
    if ($i.code -eq $r.code -and -not $r.crash) { $same++; "same  $rel (exit $($r.code) in both)" | Add-Content $Out; continue }
    $bad += $rel
    "FAIL  $rel  jit exit $($r.code)$(if ($r.crash) { ' CRASH' }) / interp exit $($i.code)" | Add-Content $Out
    ($r.out -split "`n" | Where-Object { $_ -notmatch '^\s+\w+-\w+\s+\S+\.(dll|DLL|exe)\s*$|^\s+sp\+0x' } | Select-Object -First 12) -join "`n" | Add-Content $Out
}
"DONE $n tests: pass $pass, same-as-interpreter $same, JIT failures $($bad.Count)" | Tee-Object -FilePath $Out -Append
