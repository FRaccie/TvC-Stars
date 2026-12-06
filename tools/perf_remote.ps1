param(
  [string]$Tag = 'perf',
  [ValidateSet('single', 'net')][string]$Mode = 'net',
  [ValidateSet('Normal', 'Minimized')][string]$Win0 = 'Normal',      # window of side 0 / the single instance
  [ValidateSet('Normal', 'Minimized')][string]$Win1 = 'Normal',      # window of side 1
  [int]$Seconds = 80, [int]$ExitFrame = 3600,
  [int]$Lag = 0, [int]$Delay = 2, [int]$Rollback = 8,
  [string]$QuickVs = 'ryu,chu,cas,mor,1',
  [string]$Extra = '',     # extra env for every instance: 'K=V;K=V'
  [string]$Extra1 = '',    # extra env for side 1 only
  [string]$Exe = "$PSScriptRoot\..\build\tvc.exe",
  [string]$Out = "$PSScriptRoot\..\build\perf\out",
  [string]$TestHost = 'FRaccie@192.168.0.189',
  [string]$Key = "$env:USERPROFILE\.ssh\id_ed25519_umvc3test",
  [string]$Lock = 'D:\sfxt-re\tmp\testpc.lock',
  [int]$LoadThreads = 0,   # >0: artificial background load on TEST during the run (busy-loop threads at normal priority)
  [int]$Renderer = -1      # >=0: TVC_RENDERER for every instance (0 OpenGL, 1 Vulkan, 2 Direct3D 11); -1: tvc.ini
)
# Frame-time measurement of deterministic mode on the TEST PC (E:\tvc-test, scheduled task TvcEmberTest starts
# E:\tvc-test\launch.ps1 = tools\perf_launch.ps1;
# launch.ps1 in the desktop session): one instance (det, scripted input on both pads) or two netplay instances over
# 127.0.0.1, both booting straight into a Quick VS fight with varied scripted input. Every instance writes ftstat.txt
# (TVC_FTSTAT=1); netplay instances also netplay.log. Results: $Out\<Tag>_<A|B>.{ftstat.txt,netplay.log,err.txt,...}.
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Out | Out-Null
function Invoke-Test([string]$cmd) { $b = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($cmd)); ssh -i $Key -o BatchMode=yes $TestHost "pwsh -NoProfile -NonInteractive -EncodedCommand $b" }
$pat0 = @('30:A*', '20:R', '35:X*', '15:', '40:B*', '25:L', '30:Y*', '20:D', '45:A*', '10:U', '25:RA', '30:Z*')
$pat1 = @('40:B*', '25:L', '30:R*', '20:', '35:X*', '15:D', '30:A*', '20:U', '45:Y*', '10:R', '25:LA', '30:Z*')
function Script($pat) { $s = @('300:'); for ($i = 0; $i -lt 60; $i++) { $s += $pat }; $s -join ',' }
function KV([string]$s, $h) { foreach ($kv in ($s -split ';' | Where-Object { $_ })) { $k, $v = $kv -split '=', 2; $h[$k] = $v } }
$common = [ordered]@{ TVC_DET = '1'; TVC_DETNOLIVE = '1'; TVC_MUTE = '1'; TVC_FTSTAT = '1'; TVC_ERRLOG = 'err.txt'; TVC_QUICKVS = $QuickVs; TVC_NOGPUPREF = '1' }   # NOGPUPREF: no registry write / relaunch
if ($Renderer -ge 0) { $common.TVC_RENDERER = "$Renderer" }
KV $Extra $common
$insts = @()
if ($Mode -eq 'net') {
  foreach ($side in 0, 1) {
    $e = [ordered]@{ TVC_NET = '1'; TVC_NET_SIDE = "$side"; TVC_NET_PORT = "$(7100 + $side)"; TVC_NET_PEER = "127.0.0.1:$(7101 - $side)"
      TVC_NET_DELAY = "$Delay"; TVC_NET_ROLLBACK = "$Rollback"; TVC_NET_LAG = "$Lag"; TVC_NET_EXITFRAME = "$ExitFrame"; TVC_DETINPUT = (Script @($pat0, $pat1)[$side]) }
    if ($side -eq 1) { KV $Extra1 $e }
    $insts += [ordered]@{ Name = @('A', 'B')[$side]; Window = @($Win0, $Win1)[$side]; Env = $e }
  }
} else {
  $insts += [ordered]@{ Name = 'A'; Window = $Win0; Env = [ordered]@{ TVC_NET = '0'; TVC_DETINPUT = (Script $pat0); TVC_DETINPUT2 = (Script $pat1) } }
}
$cfg = [ordered]@{ Seconds = $Seconds; Common = $common; Instances = $insts }
$json = Join-Path $env:TEMP "tvc-launch-env-$PID.json"
$cfg | ConvertTo-Json -Depth 5 | Set-Content $json

# TEST PC sharing: wait while another project's agent holds a recent lock, or another game / a CI build keeps it busy.
# A game process running for more than 6 h is reported but not waited for (orphan of another project, left alone).
$probe = @(
  '$g = Get-Process tvc,umvc3,SFTK,SF4,SSFIV* -ErrorAction SilentlyContinue'
  '$live = $g | Where-Object { ((Get-Date) - $_.StartTime).TotalHours -lt 6 } | ForEach-Object Name'
  '$old = $g | Where-Object { ((Get-Date) - $_.StartTime).TotalHours -ge 6 } | ForEach-Object { "$($_.Name)/$($_.Id)" }'
  '$c = (Get-CimInstance Win32_Processor | Measure-Object LoadPercentage -Average).Average'
  '"$([int]$c)|$($live -join '','')|$($old -join '','')"'
) -join "`n"
for (;;) {
  while ((Test-Path $Lock) -and ((Get-Content $Lock -Raw) -notmatch '^tvc-perf') -and ((Get-Date) - (Get-Item $Lock).LastWriteTime).TotalHours -lt 3) { Write-Host "TEST lock held: $(Get-Content $Lock -Raw)"; Start-Sleep 30 }
  $cpu, $games, $orphans = "$(Invoke-Test $probe)" -split '\|', 3
  if (-not $games -and [int]$cpu -lt 30) { break }
  Write-Host "TEST busy (cpu $cpu%, games '$games'), waiting"; Start-Sleep 30
}
if ($orphans) { Write-Host "note: long-running game process on TEST (not ours, left alone): $orphans" }
Set-Content $Lock "tvc-perf $(Get-Date -Format o) $Tag"
try {
  scp -i $Key -o BatchMode=yes -q $Exe "${TestHost}:E:/tvc-test/bin/tvc.exe"
  scp -i $Key -o BatchMode=yes -q $json "${TestHost}:E:/tvc-test/launch-env.json"
  $loadPid = $null
  if ($LoadThreads -gt 0) {
    $burn = "1..$LoadThreads | ForEach-Object -Parallel { `$e = (Get-Date).AddSeconds($($Seconds + 60)); `$x = 0; while ((Get-Date) -lt `$e) { `$x++ } } -ThrottleLimit $LoadThreads"
    $enc = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($burn))
    $loadPid = "$(Invoke-Test "(Start-Process pwsh -ArgumentList '-NoProfile','-EncodedCommand','$enc' -PassThru -WindowStyle Hidden).Id")".Trim()
    Write-Host "background load: $LoadThreads busy threads, pid $loadPid"
  }
  Invoke-Test "Remove-Item E:\tvc-test\launch.done -ErrorAction SilentlyContinue; Start-ScheduledTask TvcEmberTest" | Out-Null
  $t0 = Get-Date
  do { Start-Sleep 3; $done = Invoke-Test 'Test-Path E:\tvc-test\launch.done' } while ("$done" -ne 'True' -and ((Get-Date) - $t0).TotalSeconds -lt $Seconds + 120)
  Invoke-Test 'Get-Content E:\tvc-test\launch.log' | ForEach-Object { "  $_" }
  if ($loadPid) { Invoke-Test "Stop-Process -Id $loadPid -Force -ErrorAction SilentlyContinue" | Out-Null; Write-Host "background load pid $loadPid stopped" }
} finally { Remove-Item $Lock -ErrorAction SilentlyContinue }
foreach ($inst in $insts) {
  $nm = $inst.Name
  foreach ($f in 'ftstat.txt', 'netplay.log', 'err.txt', 'dethash.txt', 'synctest.txt', 'synctest_cost.txt') {
    scp -i $Key -o BatchMode=yes -q "${TestHost}:E:/tvc-test/run/$nm/$f" "$Out\${Tag}_$nm.$f" 2>$null
  }
  "--- $Tag $nm ($($inst.Window))"
  if (Test-Path "$Out\${Tag}_$nm.ftstat.txt") { Get-Content "$Out\${Tag}_$nm.ftstat.txt" | Select-String '^fight' | Select-Object -Last 1 | ForEach-Object { $_.Line } }
  if (Test-Path "$Out\${Tag}_$nm.netplay.log") { Get-Content "$Out\${Tag}_$nm.netplay.log" | Select-String 'SUMMARY|DESYNC|^f=' | ForEach-Object { $_.Line } }
}
exit 0
