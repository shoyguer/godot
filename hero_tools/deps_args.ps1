# Dot-source from the repo root: sets $DepsArgs, the SCons arguments for the build deps of this branch.
# 4.8 needs a newer AccessKit than 4.7.2; it lives in its own folder so both branches keep building
# (installed with LOCALAPPDATA=%LOCALAPPDATA%\GodotDeps48 and misc/scripts/install_accesskit.py).
# ANGLE stays on the 4.7.2 libraries (chromium/7219): the 4.8 ones (chromium/8118.1) were built with a newer MSVC
# STL than VS 2022 (14.44) has and do not link (__std_rotate, __std_max_element_*). They are in the 4.8 folder too,
# for when VS 2026 is installed. Mesa and the Agility SDK are the same versions in both branches.
$DepsArgs = @()
if ((Get-Content (Join-Path $PSScriptRoot "..\version.py")) -match "^minor = 8") {
	$deps48 = Join-Path $env:LOCALAPPDATA "GodotDeps48\Godot\build_deps"
	$DepsArgs = @("accesskit_sdk_path=$deps48\accesskit")
}

# The WindowsApps "python" alias can shadow the real one; use the Python install manager's when present.
$Python = "python"
$pyBin = Join-Path $env:LOCALAPPDATA "Python\bin\python.exe"
if (Test-Path $pyBin) { $Python = $pyBin }
