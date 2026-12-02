# Runs hero_tools/mt_repro with one engine, in one render thread mode, and prints the verdict and the
# race signatures it logged. Idle priority; optional CPU affinity (0xF00 = E-cores).
#
# Usage: powershell -File hero_tools\mt_repro_run.ps1 -Exe <console exe> -Name new_sep [-Mode separate|safe]
#            [-Tests all] [-Seconds 30] [-Affinity 0]

param(
	[Parameter(Mandatory = $true)][string]$Exe,
	[Parameter(Mandatory = $true)][string]$Name,
	[string]$Mode = "separate",
	[string]$Tests = "all",
	[int]$Seconds = 30,
	[long]$Affinity = 0
)

[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
$out = "$env:LOCALAPPDATA\hero_shooter_bench\checks\mt_repro"
New-Item -ItemType Directory -Force $out | Out-Null
$log = Join-Path $out "$Name.log"
$a = @("--path", "C:\Github\godot\hero_tools\mt_repro", "--render-thread", $Mode, "--audio-driver", "Dummy", "--",
	"--seconds=$Seconds", "--tests=$Tests")
$p = Start-Process -FilePath $Exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
try { $p.PriorityClass = 'Idle' } catch {}
if ($Affinity -ne 0) { try { $p.ProcessorAffinity = [IntPtr]$Affinity } catch {} }
if (-not $p.WaitForExit(($Seconds + 120) * 1000)) {
	Stop-Process -Id $p.Id -Force
	"{0}: HANG (killed)" -f $Name
}
$code = $p.ExitCode
$done = (Select-String -Path $log -Pattern "MT_REPRO done" | Select-Object -Last 1).Line
$empty = (Select-String -Path $log, "$log.err" -Pattern "is_empty").Count
$shader = (Select-String -Path $log, "$log.err" -Pattern "SHADER ERROR|Shader compilation failed").Count
$fatal = (Select-String -Path $log, "$log.err" -Pattern "FATAL|CrashHandler|Program crashed").Count
"{0}: exit {1}, done: {2}, is_empty {3}, shader errors {4}, fatal {5}" -f $Name, $code, ($done -ne $null), $empty, $shader, $fatal
if ($done) { "    $done" }
