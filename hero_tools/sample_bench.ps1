# Runs one bench match of an export and samples its main thread natively (StackWalk64 + the PDB of the
# template in bin/), then prints the report.
#
# Usage: powershell -File hero_tools\sample_bench.ps1 -Name port6 [-Affinity 0xFF] [-Seconds 40] [-Template <exe in bin/>]
#            [-BenchArgs "--nopilotcore"]

param(
	[string]$Name = "port6",
	[string]$Affinity = "0xFF",
	[int]$Seconds = 40,
	[int]$Top = 80,
	# The template the export was made with, for its PDB (llvm.pgo for the PGO builds).
	[string]$Template = "godot.windows.template_release.x86_64.llvm.exe",
	[string]$BenchArgs = "",
	# Full path of the template, when it is not in bin/ (e.g. the 4.7.2 builds kept elsewhere).
	[string]$TemplatePath = ""
)

. (Join-Path $PSScriptRoot "deps_args.ps1")
$bench = "$env:LOCALAPPDATA\hero_shooter_bench"
$exe = "$bench\export_$Name\hsbench.exe"
$out = "$bench\native\samp_$Name.native.json"
if (-not $TemplatePath) { $TemplatePath = "C:/Github/godot/bin/$Template" }
$image = "hsbench.exe=$TemplatePath"
$runner = Start-Process -FilePath $Python -ArgumentList (@("C:\Github\hero_shooter\tools\perf_bench\run_bench.py", "--label", "samp_$Name",
	"--exe", $exe, "--exported", "--affinity", $Affinity, "--timeout", "900", "--", "--mode=watch", "--map=tdm", "--team=6",
	"--seconds=75", "--settle=25", "--roster=fixed") + @($BenchArgs -split " " | Where-Object { $_ })) -PassThru -NoNewWindow
# Wait for the game, then past the load and the settle time.
$game = $null
for ($i = 0; $i -lt 180 -and -not $game; $i++) { Start-Sleep -Seconds 1; $game = Get-Process hsbench -ErrorAction SilentlyContinue | Select-Object -First 1 }
if (-not $game) { "game did not start"; exit 1 }
Start-Sleep -Seconds 45
& $Python C:\Github\godot\hero_tools\native_sampler.py --pid $game.Id --seconds $Seconds --out $out --image $image
$runner.WaitForExit()
& $Python C:\Github\godot\hero_tools\native_sampler.py --report $out --image $image --top $Top
