# Runs the hero_core equivalence checks in the bench copy at Idle priority and prints each verdict line.
#
# Usage: powershell -File hero_tools\run_checks.ps1 [-Checks walk_check,trail_check] [-Exe path] [-TimeoutSec N]
#
# body_check is a bot match of the bench (tools/perf_bench/bench.tscn, watch mode, with a window) run
# with --bodycheck: every tick each body compares the answers of HeroBodyCore with the GDScript, and the
# walk tick up to the shove slide (HeroBodyCore.walk_prepare) with the GDScript of the move states.
# Verdict lines BODY_CHECK and WALK_CHECK.
# body2_check is the same kind of bot match run with --body2check: the native vitals, frame drawing and
# ledge cores (HeroVitalsCore, HeroAnimSyncCore, HeroLedgeCore) against the GDScript. Verdict BODY2_CHECK.
# skill_check starts the practice range and ticks two copies of each hero's loadout on the local body,
# one on the GDScript skill base and one on the native one (HeroSkillLoadoutCore, HeroSkillCore), with
# the same pad presses and locks, and compares states and answers every tick. Verdict SKILL_CHECK.
# tactics_check starts a bot match (capture map) and runs two extra BotTactics on each bot's pilot, one on
# the GDScript pick job and one on the native one (HeroBotTactics), with the same orders, budget and rolls,
# and compares their state after every step. Verdict TACTICS_CHECK.
# hands_check starts the same kind of bot match and runs two extra BotHands on each bot's pilot, one in
# GDScript and one on the native core (HeroBotHands), from the same pad, body, aim and rolls each step,
# and compares their state, answers and presses. Verdict HANDS_CHECK.
# rewind_check starts a bot match (capture map) and records two more time and skill trails per body each
# frame, one pair by the GDScript of TimeTrail/SkillTrail and one by HeroTimeTrail, and compares the rings
# bit for bit. Verdict REWIND_CHECK.
# drive_check starts a bot match (capture map) and runs each bot's BotPilot.drive() twice per frame, once in
# GDScript and once on the native core (HeroBotDrive), each side with its own hands, legs, aim, tactics and
# transit, from the same pilot variables, pad, body, squad hunt and rolls, and compares all of it. Verdict
# DRIVE_CHECK.

param(
	[string[]]$Checks = @("step_mount_check", "walk_check", "aim_check", "legs_check", "lod_check",
		"smoother_check", "trail_check", "swoosh_check", "pilot_check", "vitals_check", "skill_check",
		"tactics_check", "hands_check", "rewind_check", "drive_check"),
	[string]$Exe = "C:\Github\godot\bin\godot.windows.editor.x86_64.llvm.console.exe",
	[string]$Copy = "$env:LOCALAPPDATA\hero_shooter_bench\copy",
	[string]$OutDir = "$env:LOCALAPPDATA\hero_shooter_bench\checks",
	[int]$TimeoutSec = 900,
	# User args added after --test-run of the hero_core_check scenes, e.g. -ExtraArgs "--seed=5".
	[string[]]$ExtraArgs = @()
)

[System.Diagnostics.Process]::GetCurrentProcess().PriorityClass = 'Idle'
$Checks = $Checks | ForEach-Object { $_ -split "," } | Where-Object { $_ }
New-Item -ItemType Directory -Force $OutDir | Out-Null

foreach ($check in $Checks) {
	$scene = if ($check -eq "occluder_check") { "res://tools/map_check/occluder_check.tscn" } else { "res://tools/hero_core_check/$check.tscn" }
	$args = @("--headless")
	if ($check -ne "occluder_check") { $args += @("--fixed-fps", "60") }
	$args += @("--path", $Copy, $scene, "--", "--test-run")
	$args += $ExtraArgs
	if ($check -eq "body_check") {
		$out = $OutDir -replace "\\", "/"
		$args = @("--path", $Copy, "--audio-driver", "Dummy", "res://tools/perf_bench/bench.tscn", "--", "--test-run",
			"--mode=watch", "--settle=5", "--seconds=60", "--bodycheck", "--label=body_check", "--out=$out")
	}
	if ($check -eq "skill_check") {
		# The practice range with a window, as the bench runs; both skill bases tick on the local body.
		$args = @("--fixed-fps", "60", "--path", $Copy, "--audio-driver", "Dummy",
			"res://tools/hero_core_check/skill_check.tscn", "--", "--test-run")
	}
	if ($check -eq "body2_check") {
		$out = $OutDir -replace "\\", "/"
		$args = @("--path", $Copy, "--audio-driver", "Dummy", "res://tools/perf_bench/bench.tscn", "--", "--test-run",
			"--mode=watch", "--settle=5", "--seconds=60", "--body2check", "--label=body2_check", "--out=$out")
	}
	$log = Join-Path $OutDir "$check.log"
	$start = Get-Date
	$p = Start-Process -FilePath $Exe -ArgumentList $args -NoNewWindow -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
	try { $p.PriorityClass = 'Idle' } catch {}
	if (-not $p.WaitForExit($TimeoutSec * 1000)) {
		Stop-Process -Id $p.Id -Force
		"{0}: TIMEOUT after {1}s" -f $check, $TimeoutSec
		continue
	}
	$tag = ($check -replace "_check", "").ToUpper()
	$lines = Select-String -Path $log -Pattern "^[A-Z_]*CHECK" | ForEach-Object { $_.Line }
	"{0}: exit {1}, {2:N0}s" -f $check, $p.ExitCode, ((Get-Date) - $start).TotalSeconds
	$lines | Select-Object -Last 8 | ForEach-Object { "    $_" }
	$errors = Select-String -Path $log, "$log.err" -Pattern "SCRIPT ERROR|ERROR:" | Select-Object -First 4
	$errors | ForEach-Object { "    ! " + $_.Line }
}
