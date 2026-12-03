# Starts the bench export with the separate render thread until its log stops growing before the match
# goes live, then dumps every thread's stack (thread_dump.py with the template's PDB) and ends the game.
# Idle priority, pinned to -Affinity (the E-cores stall more often).
#
# Usage: powershell -File hero_tools\mt_hang_catch.ps1 [-Name final2mt] [-Tries 4] [-Affinity 0xF00]
#            [-Template godot.windows.template_release.x86_64.llvm.pgo.exe] [-StallSec 45]

param(
	[string]$Name = "final2mt",
	[int]$Tries = 4,
	[string]$Affinity = "0xF00",
	[string]$Template = "godot.windows.template_release.x86_64.llvm.pgo.exe",
	[int]$StallSec = 45
)

[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
$bench = "$env:LOCALAPPDATA\hero_shooter_bench"
$exe = "$bench\export_$Name\hsbench.exe"
$out = "$bench\checks\mt_hang"
New-Item -ItemType Directory -Force $out | Out-Null
$image = "hsbench.exe=C:/Github/godot/bin/$Template"
foreach ($i in 1..$Tries) {
	$log = Join-Path $out "try_$i.log"
	$a = @("--audio-driver", "Dummy", "--", "--test-run", "--label=mthang_$i", "--out=$bench/results", "--mode=watch",
		"--map=tdm", "--team=6", "--seconds=20", "--settle=5", "--roster=fixed")
	$p = Start-Process -FilePath $exe -ArgumentList $a -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
	try { $p.PriorityClass = 'Idle' } catch {}
	try { $p.ProcessorAffinity = [IntPtr][Convert]::ToInt64($Affinity, 16) } catch {}
	$lastSize = -1; $lastChange = Get-Date; $verdict = "ended"
	while (-not $p.HasExited) {
		Start-Sleep -Seconds 2
		$size = (Get-Item $log).Length + (Get-Item "$log.err").Length
		if ($size -ne $lastSize) { $lastSize = $size; $lastChange = Get-Date }
		if (Select-String -Path $log -Pattern "BENCH live" -Quiet) { $verdict = "went live"; break }
		if (((Get-Date) - $lastChange).TotalSeconds -gt $StallSec) {
			$verdict = "STALLED, dumped to hang_$i.txt"
			python C:\Github\godot\hero_tools\thread_dump.py --pid $p.Id --image $image | Out-File -Encoding utf8 (Join-Path $out "hang_$i.txt")
			break
		}
	}
	if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
	"try {0}: {1}" -f $i, $verdict
	if ($verdict -like "STALLED*") { break }
}
