# Runs hero_tools/mt_repro until it hangs or crashes, up to -Runs times. On a hang it dumps every thread's
# stack (thread_dump.py) before killing the process. Idle priority.
#
# Usage: powershell -File hero_tools\mt_repro_hunt.ps1 -Exe <console exe> [-Tests proxy] [-Runs 6] [-Seconds 20]

param(
	[Parameter(Mandatory = $true)][string]$Exe,
	[string]$Tests = "all",
	[int]$Runs = 6,
	[int]$Seconds = 20,
	[string]$Mode = "separate",
	[long]$Affinity = 0
)

[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
$out = "$env:LOCALAPPDATA\hero_shooter_bench\checks\mt_repro"
New-Item -ItemType Directory -Force $out | Out-Null
foreach ($i in 1..$Runs) {
	$log = Join-Path $out "hunt_$i.log"
	$a = @("--path", "C:\Github\godot\hero_tools\mt_repro", "--render-thread", $Mode, "--audio-driver", "Dummy", "--",
		"--seconds=$Seconds", "--tests=$Tests")
	$p = Start-Process -FilePath $Exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
	try { $p.PriorityClass = 'Idle' } catch {}
	if ($Affinity -ne 0) { try { $p.ProcessorAffinity = [IntPtr]$Affinity } catch {} }
	if (-not $p.WaitForExit(($Seconds + 60) * 1000)) {
		"run {0}: HANG, dumping threads" -f $i
		# The console exe is a wrapper: the engine runs in its child process.
		$child = Get-CimInstance Win32_Process -Filter "ParentProcessId = $($p.Id)" | Select-Object -First 1
		$target = if ($child) { $child.ProcessId } else { $p.Id }
		python C:\Github\godot\hero_tools\thread_dump.py --pid $target | Out-File -Encoding utf8 (Join-Path $out "hang_$i.txt")
		if ($child) { Stop-Process -Id $child.ProcessId -Force -ErrorAction SilentlyContinue }
		Stop-Process -Id $p.Id -Force
		continue
	}
	$done = Select-String -Path $log -Pattern "MT_REPRO done" -Quiet
	$fatal = Select-String -Path $log, "$log.err" -Pattern "FATAL|CrashHandler|Program crashed" -Quiet
	"run {0}: exit {1}, done {2}, crash {3}" -f $i, $p.ExitCode, $done, $fatal
}
