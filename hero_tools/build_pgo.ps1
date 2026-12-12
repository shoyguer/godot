# Profile-guided builds of the release template (clang-cl, same options as hero_build.ps1).
#
#   -Stage gen : instrumented template (bin/*.pgogen.exe). Runs of it write .profraw files where
#                LLVM_PROFILE_FILE points (hero_tools/pgo_collect.ps1 sets it).
#   -Stage use : template built with the merged profile (bin/*.pgo.exe), -Profile <file.profdata>.
#
# Each stage has its own extra_suffix, so its objects never mix with the normal build. Runs at Idle
# priority, so the owner can keep using the PC.
#
# Usage: powershell -File hero_tools\build_pgo.ps1 -Stage gen|use [-Profile path] [-Target template_release] [-Jobs N]
#            [-KeyFrom <project>\.godot\export_credentials.cfg]
#
# -KeyFrom builds the template with the PCK encryption key saved in the export presets of a project. The key
# only goes to the environment of this process (SCRIPT_AES256_ENCRYPTION_KEY); it is never printed.

param(
	[ValidateSet("gen", "use")][string]$Stage = "gen",
	[string]$Profile = "$env:LOCALAPPDATA\hero_shooter_bench\pgo\hero.profdata",
	[string]$Target = "template_release",
	[int]$Jobs = 11,
	[string]$KeyFrom = ""
)

$ErrorActionPreference = "Stop"
[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
$llvm = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64"
$env:PATH = "$llvm\bin;$env:PATH"
Set-Location (Split-Path $PSScriptRoot -Parent)
. (Join-Path $PSScriptRoot "deps_args.ps1")

if ($Stage -eq "gen") {
	$suffix = "pgogen"
	$cc = "-fprofile-instr-generate"
	# SCons splits the flags on spaces, so the runtime goes through a copy on a path without spaces.
	$rt = "$env:LOCALAPPDATA\hero_shooter_bench\pgo\clang_rt.profile-x86_64.lib"
	if (-not (Test-Path $rt)) { Copy-Item "$llvm\lib\clang\19\lib\windows\clang_rt.profile-x86_64.lib" $rt }
	$link = $rt
} else {
	if (-not (Test-Path $Profile)) { throw "no profile at $Profile" }
	if ($Profile.Contains(" ")) { throw "the profile path must have no spaces (SCons splits the flags)" }
	$suffix = "pgo"
	$cc = "-fprofile-instr-use=$Profile -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled -Wno-backend-plugin"
	$link = ""
	# SCons does not see a new profile (same flags), and objects of two profiles do not link together
	# ("ProfileSummary: IDs have conflicting values"). A new profile drops every object of the pgo suffix.
	$stamp = "bin\obj\pgo_profile.stamp"
	$profileTime = (Get-Item $Profile).LastWriteTimeUtc.Ticks.ToString()
	if (-not (Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $profileTime) {
		Get-ChildItem bin\obj -Recurse -File | Where-Object { $_.Name -match "\.llvm\.pgo\." } | Remove-Item -Force
		Set-Content -Path $stamp -Value $profileTime -Encoding ascii
		"new profile: dropped the old pgo objects"
	}
}

if ($KeyFrom) {
	$keys = @(Select-String -Path $KeyFrom -Pattern '^script_encryption_key="([0-9a-fA-F]{64})"' |
		ForEach-Object { $_.Matches[0].Groups[1].Value.ToLower() } | Select-Object -Unique)
	if ($keys.Count -ne 1) { throw "expected one valid encryption key shared by the presets, found $($keys.Count)" }
	$env:SCRIPT_AES256_ENCRYPTION_KEY = $keys[0]
	"building with the encryption key of the export presets"
}

$start = Get-Date
& $Python -m SCons -j $Jobs platform=windows arch=x86_64 target=$Target `
	production=yes use_llvm=yes lto=thin d3d12=yes @DepsArgs `
	debug_symbols=yes debug_paths_relative=yes `
	progress=no warnings=no extra_suffix=$suffix "ccflags=$cc" "linkflags=$link"
$code = $LASTEXITCODE
"{0} {1} exit {2} in {3:N1} min" -f $Target, $suffix, $code, ((Get-Date) - $start).TotalMinutes
exit $code
