"""Splits the samples of a native_sampler file that pass through a native core into the core's own
native time and the GDScript it calls back (hero overrides, script hooks).

	python hero_tools/core_split.py RAW.native.json --image hsbench.exe=C:/Github/godot/bin/<template>.exe
		[--core HeroSkillLoadoutCore --core HeroBotPilot ...]

For each core: share of all samples with a frame of the core on the stack, and how much of it sits under
a GDScript call made from inside the core (deeper than the core's outermost frame). The GDScript part
runs the same with the core off, so the port's own section is the rest.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import native_sampler as ns  # noqa: E402

CORES = ["HeroSkillLoadoutCore", "HeroSkillCore", "HeroBotPilot", "HeroBodyCore", "HeroVitalsCore",
	"HeroAnimSyncCore", "HeroLedgeCore", "HeroMotionCore"]
SCRIPT_CALL = "GDScriptFunction::call"


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument("raw")
	parser.add_argument("--image", action="append", default=[])
	parser.add_argument("--core", action="append", default=[])
	args = parser.parse_args()
	with open(args.raw, encoding="utf-8") as f:
		data = json.load(f)
	ns.symbolize(data, args.image)
	total = max(data["samples"], 1)
	print("samples: %d" % total)
	print("%-24s %8s %8s %8s %8s" % ("core", "in core", "native", "script", "script%"))
	for core in args.core or CORES:
		inside = native = script = 0
		for frames, count in data["stacks"]:
			hits = [i for i, name in enumerate(frames) if core in name]
			if not hits:
				continue
			inside += count
			outer = max(hits)
			if any(SCRIPT_CALL in frames[i] for i in range(outer)):
				script += count
			else:
				native += count
		if inside:
			print("%-24s %7.2f%% %7.2f%% %7.2f%% %7.1f%%" % (core, 100.0 * inside / total, 100.0 * native / total,
				100.0 * script / total, 100.0 * script / inside))


if __name__ == "__main__":
	main()
