# Runs one check scene of the bench copy at Idle priority with extra user args, and prints its CHECK lines.
#
# Usage: powershell -File hero_tools\run_one.ps1 -Scene res://tools/hero_core_check/skill_check.tscn -Name skill_ctl
#            [-UserArgs "--heroes=titan --control"] [-Window] [-TimeoutSec 900]

param(
	[Parameter(Mandatory = $true)][string]$Scene,
	[Parameter(Mandatory = $true)][string]$Name,
	[string]$UserArgs = "",
	[switch]$Window,
	[string]$Exe = "C:\Github\godot\bin\godot.windows.editor.x86_64.llvm.console.exe",
	[string]$Copy = "$env:LOCALAPPDATA\hero_shooter_bench\copy",
	[string]$OutDir = "$env:LOCALAPPDATA\hero_shooter_bench\checks",
	[int]$TimeoutSec = 900
)

[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$a = @()
if (-not $Window) { $a += "--headless" }
$a += @("--fixed-fps", "60", "--path", $Copy, "--audio-driver", "Dummy", $Scene, "--", "--test-run") + @($UserArgs -split " " | Where-Object { $_ })
$log = Join-Path $OutDir "$Name.log"
$start = Get-Date
$p = Start-Process -FilePath $Exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
try { $p.PriorityClass = 'Idle' } catch {}
if (-not $p.WaitForExit($TimeoutSec * 1000)) {
	Stop-Process -Id $p.Id -Force
	"{0}: TIMEOUT after {1}s" -f $Name, $TimeoutSec
}
"{0}: {1:N0}s" -f $Name, ((Get-Date) - $start).TotalSeconds
Select-String -Path $log -Pattern "CHECK" | ForEach-Object { "    " + $_.Line }
Select-String -Path $log, "$log.err" -Pattern "SCRIPT ERROR|Parse Error" | Select-Object -First 6 | ForEach-Object { "    ! " + $_.Line }
