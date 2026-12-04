# System requirements benchmark of the game as players get it: release export, 6 v 6 bots (watch mode, TDM),
# fixed roster, no frame cap. Each scenario sets the GPU (dedicated or integrated), the CPU cores the game may
# use (all, P-cores, E-cores, fewer cores, to stand in for weaker CPUs), the quality preset and the resolution.
# Idle priority for this script; the game runs as a foreground app (run_bench.py).
#
# Usage: powershell -File hero_tools\req_bench.ps1 [-Name final5] [-Runs 2] [-Seconds 60] [-Only max,rec]
#   Results: %LOCALAPPDATA%\hero_shooter_bench\results\req_<scenario>_<n>.json; summary at the end.

param(
	[string]$Name = "final5",
	[int]$Runs = 2,
	[int]$Seconds = 60,
	[string[]]$Only = @(),
	# Vulkan device index of each GPU (see "Using Device #N" in a run log).
	[int]$GpuDedicated = 0,
	[int]$GpuIntegrated = 1
)

[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
$bench = "$env:LOCALAPPDATA\hero_shooter_bench"
$exe = "$bench\export_$Name\hsbench.exe"
# Quality presets: 0 very low, 1 low, 2 medium, 3 high, 4 ultra (VideoAutoDetect.Preset).
# Affinity: 0xFFF all 12 threads, 0xFF the 4 P-cores (8 threads), 0xF00 the 4 E-cores, 0x0F 2 P-cores (4 threads).
$scenarios = [ordered]@{
	"max_4k_ultra"      = @{ gpu = $GpuDedicated;  aff = "0xFFF"; q = 4; res = "3840x2160" }
	"max_1440_ultra"    = @{ gpu = $GpuDedicated;  aff = "0xFFF"; q = 4; res = "2560x1440" }
	"rec_1080_ultra"    = @{ gpu = $GpuDedicated;  aff = "0xFFF"; q = 4; res = "1920x1080" }
	"rec_1080_high"     = @{ gpu = $GpuDedicated;  aff = "0xFFF"; q = 3; res = "1920x1080" }
	"rec_1080_high_e"   = @{ gpu = $GpuDedicated;  aff = "0xF00"; q = 3; res = "1920x1080" }
	"rec_1080_high_2p"  = @{ gpu = $GpuDedicated;  aff = "0x0F";  q = 3; res = "1920x1080" }
	"min_1080_low_igpu" = @{ gpu = $GpuIntegrated; aff = "0xFFF"; q = 1; res = "1920x1080" }
	"min_720_vlow_igpu" = @{ gpu = $GpuIntegrated; aff = "0xFFF"; q = 0; res = "1280x720" }
	"min_720_vlow_igpu_e" = @{ gpu = $GpuIntegrated; aff = "0xF00"; q = 0; res = "1280x720" }
	"min_1080_med_e"    = @{ gpu = $GpuDedicated;  aff = "0xF00"; q = 2; res = "1920x1080" }
}

foreach ($key in $scenarios.Keys) {
	if ($Only.Count -gt 0 -and -not ($Only -split "," -contains $key)) { continue }
	$s = $scenarios[$key]
	foreach ($i in 1..$Runs) {
		$label = "req_{0}_{1}" -f $key, $i
		if (Test-Path "$bench\results\$label.json") { "$label already done"; continue }
		python C:\Github\hero_shooter\tools\perf_bench\run_bench.py --label $label --exe $exe --exported `
			--affinity $s.aff --gpu $s.gpu --timeout 900 -- --mode=watch --map=tdm --team=6 --roster=fixed `
			"--seconds=$Seconds" "--settle=20" "--quality=$($s.q)" "--res=$($s.res)" "--fpscap=0" | Select-Object -Last 1 | ForEach-Object { $_.Substring(0, [Math]::Min(160, $_.Length)) }
	}
}

$sum = "$env:TEMP\req_bench_sum.py"; @"
import json, glob, os, re, collections
res = os.path.join(os.environ['LOCALAPPDATA'], 'hero_shooter_bench', 'results')
groups = collections.OrderedDict()
for path in sorted(glob.glob(os.path.join(res, 'req_*_[0-9].json'))):
    key = re.sub(r'_\d+\.json$', '', os.path.basename(path))[4:]
    groups.setdefault(key, []).append(json.load(open(path, encoding='utf-8')))
print('%-22s %3s %8s %8s %8s %8s %6s %s' % ('scenario', 'n', 'fps', '1%low', '0.1%low', 'tick ms', 'speed', 'gpu / viewport'))
for key, runs in groups.items():
    avg = lambda f: sum(f(r) for r in runs) / len(runs)
    r0 = runs[0]
    print('%-22s %3d %8.1f %8.1f %8.1f %8.2f %6.2f %s %s' % (key, len(runs), avg(lambda r: r['fps_avg']), avg(lambda r: r['fps_1pct_low']),
        avg(lambda r: r['fps_01pct_low']), avg(lambda r: r['physics_ms']['avg']), avg(lambda r: r['game_speed']),
        str(r0.get('gpu', ''))[:40], r0.get('window', '')))
"@ | Set-Content -Encoding utf8 $sum
python $sum
