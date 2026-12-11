# A/B batch: the same release export of the bench copy, run with the official 4.7.2 template and with
# this branch's template. 12 bots TDM, fixed roster, P-cores and E-cores, interleaved (A, B, A, B...).
# Based on hero_shooter/tools/perf_bench/batch_baseline.ps1 (same load and power checks).
#
#   powershell -ExecutionPolicy Bypass -File hero_tools\batch_engine_ab.ps1 [-Tag eng0] [-Runs 3] [-Force]
#
# Exports (built beforehand):
#   %LOCALAPPDATA%\hero_shooter_bench\export\hsbench.exe       official template (sync_copy.py --export)
#   %LOCALAPPDATA%\hero_shooter_bench\export_own\hsbench.exe   this branch's template_release
param(
	[string]$Tag = "eng0",
	[int]$Runs = 3,
	[switch]$Force,
	[string]$OwnExe = "$env:LOCALAPPDATA\hero_shooter_bench\export_own\hsbench.exe",
	[string]$OffExe = "$env:LOCALAPPDATA\hero_shooter_bench\export\hsbench.exe",
	[string]$OffLabel = "off",
	[string]$OwnLabel = "own",
	# Extra bench args per side, space separated, such as "--noskillcore --nopilotcore".
	[string]$OffArgs = "",
	[string]$OwnArgs = ""
)

$bench = "C:\Github\hero_shooter\tools\perf_bench"
. (Join-Path $PSScriptRoot "deps_args.ps1")
$offExe = $OffExe
foreach ($exe in @($offExe, $OwnExe)) { if (-not (Test-Path $exe)) { Write-Output "missing export: $exe"; exit 1 } }
$results = (& $Python -c "import sys; sys.path.insert(0, r'$bench'); import common; print(common.RESULTS)").Trim()
New-Item -ItemType Directory -Force $results | Out-Null
$log = Join-Path $results "batch_$Tag.log"
function Log($m) { $line = "{0} {1}" -f (Get-Date -Format "HH:mm:ss"), $m; Add-Content $log $line; Write-Output $line }

# CPU time of every process over 5 s (the CPU counters of this machine are in Spanish).
$before = @{}; Get-Process | ForEach-Object { if ($_.CPU) { $before[$_.Id] = $_.CPU } }
Start-Sleep -Seconds 5
$used = 0.0; Get-Process | ForEach-Object { if ($_.CPU -and $before.ContainsKey($_.Id)) { $used += $_.CPU - $before[$_.Id] } }
$load = $used / 5.0 / [Environment]::ProcessorCount * 100.0
Log ("machine CPU load before the batch: {0:N1}% ({1:N2} cores)" -f $load, ($used / 5.0))
if ($load -gt 10 -and -not $Force) { Log "machine busy, batch not started (use -Force to run anyway)"; exit 1 }

$maxState = [Convert]::ToInt32(((powercfg /q SCHEME_CURRENT SUB_PROCESSOR PROCTHROTTLEMAX | Select-String "0x[0-9a-fA-F]{8}" | Select-Object -Last 2 | Select-Object -First 1).Matches[0].Value), 16)
$overlay = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\Power\User\PowerSchemes").ActiveOverlayAcPowerScheme
$plugged = (Get-CimInstance Win32_Battery | Select-Object -First 1).BatteryStatus -eq 2
Log ("power: processor max on AC {0}%, best performance mode {1}, on AC {2}" -f $maxState, ($overlay -eq "ded574b5-45a0-4f42-8737-46345c09c238"), $plugged)
if (($maxState -lt 100 -or $overlay -ne "ded574b5-45a0-4f42-8737-46345c09c238" -or -not $plugged) -and -not $Force) {
	Log "power not at full performance, batch not started (-Force runs anyway)"; exit 1
}

$game = @("--mode=watch", "--map=tdm", "--team=6", "--seconds=75", "--settle=25", "--roster=fixed")
function Run($label, $exe, $affinity, $extra) {
	if (Test-Path (Join-Path $results "$label.json")) { Log "$label already done"; return }
	$more = @($extra -split " " | Where-Object { $_ })
	$line = (& $Python (Join-Path $bench "run_bench.py") --label $label --exe $exe --exported --affinity $affinity --timeout 2400 --stall 900 -- @game @more |
		Select-String -Pattern "^BENCH live|FAIL|SCRIPT ERROR|Parse Error|^SYS " | Select-Object -First 3 |
		ForEach-Object { $_.Line.Substring(0, [Math]::Min(300, $_.Line.Length)) }) -join " || "
	Log $line
}
for ($i = 1; $i -le $Runs; $i++) {
	Run "${Tag}_${OffLabel}_p_$i" $offExe "0xFF" $OffArgs
	Run "${Tag}_${OwnLabel}_p_$i" $OwnExe "0xFF" $OwnArgs
	Run "${Tag}_${OffLabel}_e_$i" $offExe "0xF00" $OffArgs
	Run "${Tag}_${OwnLabel}_e_$i" $OwnExe "0xF00" $OwnArgs
}
Log "BATCH $Tag DONE"
& $Python (Join-Path $bench "compare.py") "${Tag}_${OffLabel}_p" "${Tag}_${OwnLabel}_p"
& $Python (Join-Path $bench "compare.py") "${Tag}_${OffLabel}_e" "${Tag}_${OwnLabel}_e"
