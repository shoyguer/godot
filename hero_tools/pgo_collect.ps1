# Collects the PGO profile: exports the bench copy with the instrumented template (bin/*.pgogen.exe),
# plays bot matches on every map (watch and play), then merges the .profraw files into one .profdata.
#
# Usage: powershell -File hero_tools\pgo_collect.ps1 [-Seconds 60]

param(
	[int]$Seconds = 60
)

$bench = "$env:LOCALAPPDATA\hero_shooter_bench"
$dir = "$bench\pgo"
$raw = "$dir\raw"
New-Item -ItemType Directory -Force $raw | Out-Null
Remove-Item "$raw\*" -ErrorAction SilentlyContinue
$llvm = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin"

python C:\Github\godot\hero_tools\export_variant.py --name pgogen --template C:\Github\godot\bin\godot.windows.template_release.x86_64.llvm.pgogen.exe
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
	python C:\Github\hero_shooter\tools\perf_bench\run_bench.py --label "pgo_$i" --exe "$bench\export_pgogen\hsbench.exe" --exported `
		--affinity 0xFF --timeout 900 -- @run "--team=6" "--seconds=$Seconds" "--settle=15" | Select-Object -Last 1
}
Remove-Item Env:\LLVM_PROFILE_FILE

$files = Get-ChildItem "$raw\*.profraw"
"profiles: $($files.Count)"
& "$llvm\llvm-profdata.exe" merge -output="$dir\hero.profdata" $files.FullName
"merged: $dir\hero.profdata ($([math]::Round((Get-Item "$dir\hero.profdata").Length / 1MB, 1)) MB)"
