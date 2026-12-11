# Collects the PGO profile: exports the bench copy with the instrumented template (bin/*.pgogen.exe),
# plays bot matches on every map (watch and play), then merges the .profraw files into one .profdata.
#
# Usage: powershell -File hero_tools\pgo_collect.ps1 [-Seconds 60] [-Copy <bench copy>] [-Editor <editor exe>] [-Out <file.profdata>]
# On 4.8 the defaults are the copy48 bench copy, the 4.8 editor in bin/ and hero48.profdata.

param(
	[int]$Seconds = 60,
	[string]$Copy = "",
	[string]$Editor = "",
	[string]$Out = ""
)

. (Join-Path $PSScriptRoot "deps_args.ps1")
$is48 = (Get-Content (Join-Path $PSScriptRoot "..\version.py")) -match "^minor = 8"

$bench = "$env:LOCALAPPDATA\hero_shooter_bench"
$dir = "$bench\pgo"
$raw = "$dir\raw"
New-Item -ItemType Directory -Force $raw | Out-Null
Remove-Item "$raw\*" -ErrorAction SilentlyContinue
if (-not $Copy) { $Copy = if ($is48) { "$bench\copy48" } else { "$bench\copy" } }
if (-not $Editor) { $Editor = if ($is48) { "C:\Github\godot\bin\godot.windows.editor.x86_64.llvm.console.exe" } else { "C:\Software\Godot\Godot\Godot_v4.7.2-stable_win64.exe\Godot_v4.7.2-stable_win64_console.exe" } }
if (-not $Out) { $Out = if ($is48) { "$dir\hero48.profdata" } else { "$dir\hero.profdata" } }
$llvm = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin"

& $Python C:\Github\godot\hero_tools\export_variant.py --name pgogen --template C:\Github\godot\bin\godot.windows.template_release.x86_64.llvm.pgogen.exe --copy $Copy --editor $Editor
if ($LASTEXITCODE -ne 0) { "export failed"; exit 1 }

# %p keeps one file per process, %m merges runs of the same binary into it.
$env:LLVM_PROFILE_FILE = "$raw\hero-%p.profraw"
$runs = @(
	@("--mode=watch", "--map=tdm"),
	@("--mode=watch", "--map=capture"),
	@("--mode=watch", "--map=payload"),
	@("--mode=watch", "--map=deathmatch"),
	@("--mode=play", "--map=tdm")
)
$i = 0
foreach ($run in $runs) {
	$i += 1
	& $Python C:\Github\hero_shooter\tools\perf_bench\run_bench.py --label "pgo_$i" --exe "$bench\export_pgogen\hsbench.exe" --exported `
		--affinity 0xFF --timeout 900 -- @run "--team=6" "--seconds=$Seconds" "--settle=15" | Select-Object -Last 1
}
Remove-Item Env:\LLVM_PROFILE_FILE

$files = Get-ChildItem "$raw\*.profraw"
"profiles: $($files.Count)"
& "$llvm\llvm-profdata.exe" merge -output="$Out" $files.FullName
"merged: $Out ($([math]::Round((Get-Item $Out).Length / 1MB, 1)) MB)"
