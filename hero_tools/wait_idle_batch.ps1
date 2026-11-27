# Waits until the owner leaves the PC (no keyboard or mouse input for -IdleMinutes and a CPU load under
# -MaxLoad percent), then runs the A/B benchmark batch. Stops waiting after -GiveUpHours.
#
# Usage: powershell -File hero_tools\wait_idle_batch.ps1 -Tag port5 -OffExe <exe> -OffLabel nc12 -OwnExe <exe> -OwnLabel port5

param(
	[string]$Tag = "port5",
	[string]$OffExe = "$env:LOCALAPPDATA\hero_shooter_bench\export_nc12\hsbench.exe",
	[string]$OffLabel = "nc12",
	[string]$OwnExe = "$env:LOCALAPPDATA\hero_shooter_bench\export_port5\hsbench.exe",
	[string]$OwnLabel = "port5",
	[int]$Runs = 3,
	[int]$IdleMinutes = 10,
	[double]$MaxLoad = 10.0,
	[double]$GiveUpHours = 12.0
)

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class IdleTime {
	[StructLayout(LayoutKind.Sequential)]
	struct LASTINPUTINFO { public uint cbSize; public uint dwTime; }
	[DllImport("user32.dll")]
	static extern bool GetLastInputInfo(ref LASTINPUTINFO info);
	public static double Seconds() {
		LASTINPUTINFO info = new LASTINPUTINFO();
		info.cbSize = (uint)Marshal.SizeOf(info);
		GetLastInputInfo(ref info);
		return ((uint)Environment.TickCount - info.dwTime) / 1000.0;
	}
}
"@

function Get-Load {
	$before = @{}; Get-Process | ForEach-Object { if ($_.CPU) { $before[$_.Id] = $_.CPU } }
	Start-Sleep -Seconds 5
	$used = 0.0; Get-Process | ForEach-Object { if ($_.CPU -and $before.ContainsKey($_.Id)) { $used += $_.CPU - $before[$_.Id] } }
	return $used / 5.0 / [Environment]::ProcessorCount * 100.0
}

$deadline = (Get-Date).AddHours($GiveUpHours)
$calm = 0
while ((Get-Date) -lt $deadline) {
	$idle = [IdleTime]::Seconds()
	# Builds and checks of this session (engine binaries in bin/, SCons) keep the batch waiting too.
	$busy = @(Get-Process | Where-Object { $_.ProcessName -like "godot.windows.*" -or $_.ProcessName -like "clang*" -or $_.ProcessName -like "lld*" }).Count -gt 0
	$calm = if ($busy) { 0 } else { $calm + 1 }
	# Three calm minutes in a row, so the gap between two builds or checks never starts the batch.
	if ($calm -ge 3 -and $idle -ge $IdleMinutes * 60) {
		$load = Get-Load
		if ($load -lt $MaxLoad) {
			"{0:HH:mm} idle {1:N0} min, load {2:N1}%: starting batch {3}" -f (Get-Date), ($idle / 60), $load, $Tag
			powershell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "batch_engine_ab.ps1") -Tag $Tag -Runs $Runs `
				-OffExe $OffExe -OffLabel $OffLabel -OwnExe $OwnExe -OwnLabel $OwnLabel
			exit $LASTEXITCODE
		}
	}
	Start-Sleep -Seconds 60
}
"gave up waiting after $GiveUpHours h"
exit 2
