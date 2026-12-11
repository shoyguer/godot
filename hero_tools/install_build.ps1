# Copies the built editor and templates from bin/ into the Hero Shooter engine folder. Refuses while an
# executable from that folder runs. The previous files go to %LOCALAPPDATA%\hero_shooter_bench\installed_prev.
#
# Usage: powershell -File hero_tools\install_build.ps1 [-Suffix pgo]
#   -Suffix picks the builds of one extra_suffix (such as the PGO builds of hero_tools\build_pgo.ps1).

param([string]$Suffix = "")

# The branch (version.py) picks the folder: hero-4.7.2 or hero-4.8.
$is48 = (Get-Content (Join-Path $PSScriptRoot "..\version.py")) -match "^minor = 8"
$ver = if ($is48) { "4.8" } else { "4.7.2" }
$dst = if ($is48) { "C:\Software\Godot\Godot\Godot 4.8.0 - Hero Shooter" } else { "C:\Software\Godot\Godot\Godot 4.7.2 - Hero Shooter" }
New-Item -ItemType Directory -Force (Join-Path $dst "templates") | Out-Null
$bin = Join-Path (Split-Path $PSScriptRoot -Parent) "bin"
$running = Get-Process | Where-Object { $_.Path -and $_.Path.StartsWith($dst) }
if ($running) {
	"install skipped: in use by " + (($running | ForEach-Object { $_.ProcessName }) -join ", ")
	exit 1
}

$bak = if ($is48) { "$env:LOCALAPPDATA\hero_shooter_bench\installed_prev_48" } else { "$env:LOCALAPPDATA\hero_shooter_bench\installed_prev" }
New-Item -ItemType Directory -Force $bak | Out-Null
Copy-Item "$dst\*" $bak -Recurse -Force
$map = [ordered]@{
	"godot.windows.editor.x86_64.llvm.exe" = "Godot_v$ver-hero_win64.exe"
	"godot.windows.editor.x86_64.llvm.console.exe" = "Godot_v$ver-hero_win64_console.exe"
	"godot.windows.template_release.x86_64.llvm.exe" = "templates\windows_release_x86_64.exe"
	"godot.windows.template_release.x86_64.llvm.console.exe" = "templates\windows_release_x86_64_console.exe"
	"godot.windows.template_debug.x86_64.llvm.exe" = "templates\windows_debug_x86_64.exe"
	"godot.windows.template_debug.x86_64.llvm.console.exe" = "templates\windows_debug_x86_64_console.exe"
}
foreach ($k in $map.Keys) {
	$src = if ($Suffix) { $k -replace "\.llvm\.", ".llvm.$Suffix." } else { $k }
	Copy-Item (Join-Path $bin $src) (Join-Path $dst $map[$k]) -Force
}
"installed into $dst"
