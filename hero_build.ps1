# Builds the Hero Shooter engine (Windows x86_64) with the options of the official 4.7.2 build.
#
# Official build (godot-build-scripts/build-windows/build.sh): MinGW GCC 13 with
#   production=yes debug_symbols=yes separate_debug_symbols=yes debug_paths_relative=yes use_mingw=yes d3d12=yes
#   angle_libs mesa_libs accesskit_sdk_path
# Here: clang-cl from VS BuildTools 2022 with the same options. Plain MSVC (cl.exe) is not used because the
# GDScript VM only gets computed-goto dispatch with GCC/Clang (modules/gdscript/gdscript_vm.cpp), and
# production=yes leaves LTO off for MSVC. ThinLTO matches what production=yes picks for LLVM on MinGW.
# separate_debug_symbols is MinGW-only; with clang-cl the symbols already go to a separate .pdb.
#
# Usage: powershell -File hero_build.ps1 [-Targets template_release,editor,template_debug] [-Jobs N]
# Deps: python misc/scripts/install_d3d12_sdk_windows.py, install_angle.py, install_accesskit.py (run from PowerShell).

param(
	[string[]]$Targets = @("template_release", "editor", "template_debug"),
	[int]$Jobs = 11
)

$ErrorActionPreference = "Stop"
$llvm = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin"
$env:PATH = "$llvm;$env:PATH"
Set-Location $PSScriptRoot
. (Join-Path $PSScriptRoot "hero_tools\deps_args.ps1")
# powershell -File passes "a,b" as one string, so split it here.
$Targets = $Targets | ForEach-Object { $_ -split "," } | Where-Object { $_ }

foreach ($target in $Targets) {
	$start = Get-Date
	& $Python -m SCons -j $Jobs platform=windows arch=x86_64 target=$target `
		production=yes use_llvm=yes lto=thin d3d12=yes @DepsArgs `
		debug_symbols=yes debug_paths_relative=yes `
		progress=no warnings=no
	if ($LASTEXITCODE -ne 0) { throw "scons failed for $target" }
	"{0} done in {1:N1} min" -f $target, ((Get-Date) - $start).TotalMinutes
}
