# Runs the bench export with the separate render thread under crash_catch.py, pinned to the E-cores,
# where the crash shows every time, and prints the symbolized crash stack.
#
# Usage: powershell -File hero_tools\catch_mt.ps1 [-Name pgomt] [-Affinity 0xF00]

param(
	[string]$Name = "pgomt",
	[string]$Affinity = "0xF00"
)

$bench = "$env:LOCALAPPDATA\hero_shooter_bench"
$exe = "$bench\export_$Name\hsbench.exe"
$log = "$bench\checks\catch_$Name.log"
$p = Start-Process -FilePath python -ArgumentList @("C:\Github\godot\hero_tools\crash_catch.py", "--symbols", "C:/Github/godot/bin", "--",
	$exe, "--audio-driver", "Dummy", "--", "--test-run", "--label=catch_$Name", "--out=$bench/results", "--mode=watch", "--map=tdm",
	"--team=6", "--seconds=40", "--settle=10") -PassThru -NoNewWindow -RedirectStandardOutput $log -RedirectStandardError "$log.err"
$game = $null
for ($i = 0; $i -lt 120 -and -not $game; $i++) { Start-Sleep -Seconds 1; $game = Get-Process hsbench -ErrorAction SilentlyContinue | Select-Object -First 1 }
if ($game) { $game.ProcessorAffinity = [IntPtr][Convert]::ToInt64($Affinity, 16) }
if (-not $p.WaitForExit(900000)) { Stop-Process -Id $p.Id -Force; Get-Process hsbench -ErrorAction SilentlyContinue | Stop-Process -Force; "timeout" }
Get-Content $log | Where-Object { $_ -notmatch "^BENCH" } | Select-Object -Last 60
