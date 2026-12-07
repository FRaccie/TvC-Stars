param(
  [string]$Tag = 'run', [int]$Seconds = 900, [int]$ExitFrame = 7800,
  [int]$Lag = 0, [int]$Jitter = 0, [int]$Loss = 0, [int]$Delay = 2, [int]$Rollback = 8,
  [string]$Script0 = '',   # TVC_DETINPUT of side 0 (P1); default: the menu script that reaches a fight (Arcade)
  [string]$Script1 = '',   # TVC_DETINPUT of side 1 (P2); default: idle until VI 6000, then varied fight input
  [string]$Extra = '',     # extra env for both instances: 'K=V;K=V'
  [string]$Root = "$env:TEMP\tvc-netplay",
  [string]$Exe = "$PSScriptRoot\..\build\tvc.exe",
  [string]$Data = 'F:\TvC-Stars\juego\extract\DATA',
  [string]$Nand = '',   # only read/copied, never written; default: F:\TvC-Stars\build\TvC_Stars\game\nand, else ...\juego\nand (pre-rename install)
  [string]$Ini = 'F:\TvC-Stars\build\dettest\tvc.ini',
  [string]$Pads = 'F:\TvC-Stars\build\dettest\pads'
)
# Two netplay instances on this PC over 127.0.0.1 (ports 7100/7101), deterministic, muted, minimized, scripted input.
# Each gets its own test dir ($Root\A, $Root\B) with a fresh NAND copy. Kills only the PIDs it started.
# Logs: $Root\out\<Tag>_{A,B}.{netplay.log,modelog.txt,err.txt}. Simulated lag/jitter/loss apply on each sender.
$ErrorActionPreference = 'Stop'
if (-not $Nand) { $Nand = @('F:\TvC-Stars\build\TvC_Stars\game\nand', 'F:\TvC-Stars\build\TvC_Stars\juego\nand') | Where-Object { Test-Path $_ } | Select-Object -First 1 }
New-Item -ItemType Directory -Force "$Root\out" | Out-Null
if (-not $Script0) { $Script0 = '400:,20:S,100:,20:S,100:,20:S,100:,1500:A*,300:S*,600:A*,300:S*,600:A*,300:S*,3000:A*' }
if (-not $Script1) {
  $pat = @('40:B*','25:L','30:R*','20:','35:X*','15:D','30:A*','20:U','45:Y*','10:R','25:LA','30:Z*')
  $segs = @('6000:'); for ($i = 0; $i -lt 30; $i++) { $segs += $pat }; $Script1 = $segs -join ','
}
$procs = @()
foreach ($side in 0, 1) {
  $d = "$Root\" + @('A', 'B')[$side]
  New-Item -ItemType Directory -Force "$d\game" | Out-Null
  if (-not (Test-Path "$d\game\DATA")) { New-Item -ItemType Junction -Path "$d\game\DATA" -Target $Data | Out-Null }
  if (-not (Test-Path "$d\pads")) { Copy-Item -Recurse $Pads "$d\pads" }
  Copy-Item $Ini "$d\tvc.ini" -Force
  Copy-Item $Exe "$d\tvc.exe" -Force
  Remove-Item -Recurse -Force "$d\game\nand" -ErrorAction SilentlyContinue
  Copy-Item -Recurse $Nand "$d\game\nand"
  Remove-Item "$d\netplay.log", "$d\modelog.txt" -ErrorAction SilentlyContinue
  $env:TVC_DET = '1'; $env:TVC_DETNOLIVE = '1'; $env:TVC_MODELOG = '1'; $env:TVC_MUTE = '1'
  Remove-Item env:TVC_DETFAST, env:TVC_AUTOPRESS -ErrorAction SilentlyContinue
  $env:TVC_NET = '1'; $env:TVC_NET_SIDE = "$side"; $env:TVC_NET_PORT = "$(7100 + $side)"; $env:TVC_NET_PEER = "127.0.0.1:$(7101 - $side)"
  $env:TVC_NET_DELAY = "$Delay"; $env:TVC_NET_ROLLBACK = "$Rollback"; $env:TVC_NET_LAG = "$Lag"; $env:TVC_NET_JITTER = "$Jitter"
  $env:TVC_NET_LOSS = "$Loss"; $env:TVC_NET_EXITFRAME = "$ExitFrame"
  $env:TVC_DETINPUT = @($Script0, $Script1)[$side]
  foreach ($kv in ($Extra -split ';' | Where-Object { $_ })) { $k, $v = $kv -split '=', 2; Set-Item "env:$k" $v }
  $procs += Start-Process -FilePath "$d\tvc.exe" -ArgumentList 'game\DATA\sys' -WorkingDirectory $d -RedirectStandardError "$d\err.txt" -RedirectStandardOutput "$d\out.txt" -PassThru -WindowStyle Minimized
}
$t0 = Get-Date
while ((($procs | Where-Object { -not $_.HasExited }).Count -gt 0) -and ((Get-Date) - $t0).TotalSeconds -lt $Seconds) { Start-Sleep -Milliseconds 1000 }
foreach ($p in $procs) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force; "killed $($p.Id) (timeout)" } else { "pid $($p.Id) exit code $($p.ExitCode)" } }
Start-Sleep -Milliseconds 500
foreach ($n in 'A', 'B') { foreach ($f in 'netplay.log', 'modelog.txt', 'err.txt') { if (Test-Path "$Root\$n\$f") { Copy-Item -Force "$Root\$n\$f" "$Root\out\${Tag}_$n.$f" } } }
"run $Tag done in $([int]((Get-Date) - $t0).TotalSeconds)s"
foreach ($n in 'A', 'B') { "--- $n"; Get-Content "$Root\out\${Tag}_$n.netplay.log" -ErrorAction SilentlyContinue | Select-String 'SUMMARY|DESYNC|WARNING|cannot|failed|: mode 2|connected|exit at' | ForEach-Object { $_.Line } }
