# bao-nx: one emulator run of the NRO in this PC's EmuDeck Ryujinx with this port's own data folder (C:\ryu-data\bao,
# made from EmuDeck's keys and firmware, its own empty SD). tools/run_ryujinx.ps1's run, pointed at this machine; the
# base's script is left as it is. Refuses to start while any Ryujinx runs (another port's run) or when the free commit
# memory is under -MinCommitGB; stops only the process it started; puts the SD's toml back after the run.
#   powershell -File tools/bao_run_ryujinx.ps1 -Seconds 300 -Name emu1 [-Toml <a bao-nx.toml with test keys>]
param([int]$Seconds = 240, [string]$Name = "emu", [string]$Toml = "", [double]$MinCommitGB = 8, [string]$Build = "switch")
$root = Split-Path -Parent $PSScriptRoot
$ryu = Join-Path $env:USERPROFILE "EmuDeck\EmulationStation-DE\Emulators\Ryujinx\Ryujinx.exe"
$data = "C:\ryu-data\bao"
# Ryujinx starts an NRO without argv: the app then takes REX_SWITCH_FALLBACK_EXE (app/CMakeLists.txt) as its own path.
$sd = Join-Path $data "sdcard\switch\bao-nx"
$nro = Join-Path $sd "bao-nx.nro"
$out = Join-Path $root "out\emu_runs\$Name"
if (Get-Process -Name Ryujinx -ErrorAction SilentlyContinue) { Write-Output "a Ryujinx is running (another port's?): not starting"; exit 2 }
$os = Get-CimInstance Win32_OperatingSystem
$freeCommit = $os.FreeVirtualMemory / 1MB
if ($freeCommit -lt $MinCommitGB) { Write-Output ("free commit memory {0:N1} GB < {1} GB: not starting" -f $freeCommit, $MinCommitGB); exit 3 }
$built = Join-Path $root "app\out\$Build\renut.nro"
if (-not (Test-Path $built)) { Write-Output "no NRO at $built"; exit 4 }
New-Item -ItemType Directory -Force $sd | Out-Null
Copy-Item $built $nro -Force
$sdToml = Join-Path $sd "bao-nx.toml"
$savedToml = Join-Path $root "out\emu_sd_toml_saved.toml"
if ($Toml) { if (Test-Path $sdToml) { Copy-Item $sdToml $savedToml -Force } else { Remove-Item $savedToml -ErrorAction SilentlyContinue }; Copy-Item $Toml $sdToml -Force }
New-Item -ItemType Directory -Force $out | Out-Null
$logs = Join-Path $sd "logs"
if (Test-Path $logs) { Remove-Item -Recurse -Force $logs }
$swRoot = Split-Path -Parent $sd
$rexLogs = @("banjo_profiler.log", "rex_profile.log", "rex_stderr.log", "rex_crash.log", "stall_dump")
foreach ($f in $rexLogs) { $p0 = Join-Path $swRoot $f; if (Test-Path $p0) { Remove-Item -Force $p0 } }
$started = Get-Date
$p = Start-Process -FilePath $ryu -ArgumentList @("-r", "`"$data`"", "`"$nro`"") -PassThru -WindowStyle Minimized `
     -RedirectStandardOutput (Join-Path $out "ryujinx_stdout.txt") -RedirectStandardError (Join-Path $out "ryujinx_stderr.txt")
Write-Output ("started Ryujinx pid {0} (free commit {1:N1} GB)" -f $p.Id, $freeCommit)
$deadline = (Get-Date).AddSeconds($Seconds)
while ((Get-Date) -lt $deadline -and -not $p.HasExited) { Start-Sleep -Seconds 3 }
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force; Write-Output "stopped pid $($p.Id) after $Seconds s" }
else { Write-Output "Ryujinx exited by itself (code $($p.ExitCode))" }
Start-Sleep -Seconds 2
if (Test-Path $logs) { Copy-Item -Recurse $logs (Join-Path $out "logs") -Force }
foreach ($f in $rexLogs) { $p0 = Join-Path $swRoot $f; if (Test-Path $p0) { Copy-Item $p0 (Join-Path $out $f) -Force } }
if ($Toml) { if (Test-Path $savedToml) { Copy-Item $savedToml $sdToml -Force; Remove-Item $savedToml } else { Remove-Item $sdToml -ErrorAction SilentlyContinue }; Write-Output "the SD's toml put back" }
Get-ChildItem $sd -Filter "*.png" -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $started } |
    Move-Item -Destination $out -Force
Get-ChildItem $out -Recurse | Select-Object FullName, Length
