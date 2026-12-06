# Started by the TvcEmberTest scheduled task in the desktop session.
# launch-env.json: { "Seconds": 75, "Common": {K:V}, "Instances": [ { "Name": "A", "Window": "Normal|Minimized", "Env": {K:V} }, ... ] }
# Each instance runs in run\<Name> with a fresh NAND copy, DATA junction, bin\tvc.exe, base\tvc.ini + pads.
# Writes launch.pid (PIDs), stops only those PIDs after Seconds, then writes launch.done.
$dir = Split-Path $MyInvocation.MyCommand.Path
Remove-Item (Join-Path $dir 'launch.done'), (Join-Path $dir 'launch.pid') -ErrorAction SilentlyContinue
$cfg = Get-Content (Join-Path $dir 'launch-env.json') -Raw | ConvertFrom-Json
$log = Join-Path $dir 'launch.log'
"start $(Get-Date -Format o)" | Set-Content $log
$procs = @()
try {
  foreach ($inst in $cfg.Instances) {
    $d = Join-Path $dir "run\$($inst.Name)"
    New-Item -ItemType Directory -Force "$d\juego" | Out-Null
    if (-not (Test-Path "$d\juego\DATA")) { New-Item -ItemType Junction -Path "$d\juego\DATA" -Target (Join-Path $dir 'DATA') | Out-Null }
    if (-not (Test-Path "$d\pads")) { Copy-Item -Recurse (Join-Path $dir 'base\pads') "$d\pads" }
    Copy-Item (Join-Path $dir 'base\tvc.ini') "$d\tvc.ini" -Force
    Copy-Item (Join-Path $dir 'bin\tvc.exe') "$d\tvc.exe" -Force
    Remove-Item -Recurse -Force "$d\juego\nand" -ErrorAction SilentlyContinue
    Copy-Item -Recurse (Join-Path $dir 'base\nand') "$d\juego\nand"
    Get-ChildItem $d -File | Where-Object { $_.Extension -in '.txt', '.log' } | Remove-Item -ErrorAction SilentlyContinue
    foreach ($src in @($cfg.Common, $inst.Env)) { if ($src) { foreach ($p in $src.PSObject.Properties) { [Environment]::SetEnvironmentVariable($p.Name, [string]$p.Value, 'Process') } } }
    $ws = if ($inst.Window) { $inst.Window } else { 'Normal' }
    # started through cmd "start" (no stdio pipe through this script; the game writes err.txt itself via TVC_ERRLOG)
    $mn = if ($ws -eq 'Minimized') { '/min ' } else { '' }   # start /min hands the show state to the game window; /normal: priority class as when started by hand (tasks default to below normal)
    $cmdp = Start-Process -FilePath cmd.exe -ArgumentList "/c start `"`" /normal $mn tvc.exe juego\DATA\sys" -WorkingDirectory $d -PassThru -WindowStyle Hidden
    $tp = $null; for ($i = 0; $i -lt 100 -and -not $tp; $i++) { Start-Sleep -Milliseconds 50; $tp = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($cmdp.Id) AND Name='tvc.exe'" }
    if ($tp) { $procs += Get-Process -Id $tp.ProcessId } else { "no tvc.exe under cmd $($cmdp.Id)" | Add-Content $log }
    # Remove-Item, not SetEnvironmentVariable(name, $null): PowerShell turns $null into '' for a [string] parameter, which
    # can leave the variable defined (empty) for the next instance
    foreach ($src in @($cfg.Common, $inst.Env)) { if ($src) { foreach ($p in $src.PSObject.Properties) { Remove-Item "Env:$($p.Name)" -ErrorAction SilentlyContinue } } }
  }
  Set-Content (Join-Path $dir 'launch.pid') ($procs | ForEach-Object Id)
  $t0 = Get-Date
  while ((($procs | Where-Object { -not $_.HasExited }).Count -gt 0) -and ((Get-Date) - $t0).TotalSeconds -lt $cfg.Seconds) { Start-Sleep -Milliseconds 500 }
  foreach ($p in $procs) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force; "pid $($p.Id) stopped" | Add-Content $log } else { "pid $($p.Id) exit $($p.ExitCode)" | Add-Content $log } }
} catch { "error: $_" | Add-Content $log; foreach ($p in $procs) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force } } }
"done $(Get-Date -Format o)" | Add-Content $log
Set-Content (Join-Path $dir 'launch.done') 'done'
