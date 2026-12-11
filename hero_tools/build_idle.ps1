# Builds one engine target at Idle priority, so the owner can keep using the PC. Same options as
# hero_build.ps1. -KeepGoing lists every compile error in one pass (scons -k).
#
# Usage: powershell -File hero_tools\build_idle.ps1 -Target editor [-KeepGoing] [-Jobs N]

param(
	[string]$Target = "editor",
	[switch]$KeepGoing,
	[int]$Jobs = 11
)

$ErrorActionPreference = "Stop"
# Child processes (SCons, clang-cl, lld-link) inherit the Idle priority class.
[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
$llvm = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin"
$env:PATH = "$llvm;$env:PATH"
Set-Location (Split-Path $PSScriptRoot -Parent)
. (Join-Path $PSScriptRoot "deps_args.ps1")

$extra = @()
if ($KeepGoing) { $extra += "-k" }
$start = Get-Date
& $Python -m SCons -j $Jobs @extra platform=windows arch=x86_64 target=$Target `
	production=yes use_llvm=yes lto=thin d3d12=yes @DepsArgs `
	debug_symbols=yes debug_paths_relative=yes `
	progress=no warnings=no
$code = $LASTEXITCODE
"{0} exit {1} in {2:N1} min" -f $Target, $code, ((Get-Date) - $start).TotalMinutes
exit $code
