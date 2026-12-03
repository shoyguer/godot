"""For the samples of a native_sampler file that pass through a native core, groups the time by the core's
innermost own frame, split into native time and GDScript called back from there. Shows which core functions
still pay for script calls.

	python hero_tools/core_callbacks.py RAW.native.json --core HeroBotHands [--image NAME=PATH] [--top 25]
"""
import argparse
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import native_sampler as ns  # noqa: E402

SCRIPT_CALL = "GDScriptFunction::call"


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument("raw")
	parser.add_argument("--core", required=True)
	parser.add_argument("--image", action="append", default=[])
	parser.add_argument("--top", type=int, default=25)
	args = parser.parse_args()
	with open(args.raw, encoding="utf-8") as f:
		data = json.load(f)
	ns.symbolize(data, args.image)
	total = max(data["samples"], 1)
	inside = 0
	native = collections.Counter()
	script = collections.Counter()
	for frames, count in data["stacks"]:
		hits = [i for i, name in enumerate(frames) if args.core in name]
		if not hits:
			continue
		inside += count
		# Only the outermost entry into the core counts; script frames deeper than the innermost core frame
		# are callbacks made from that core frame.
		inner = min(hits)
		key = frames[inner]
		if any(SCRIPT_CALL in frames[i] for i in range(inner)):
			script[key] += count
		else:
			native[key] += count
	print("samples %d, in %s %d (%.1f%%)" % (total, args.core, inside, 100.0 * inside / total))
	keys = set(native) | set(script)
	rows = sorted(keys, key=lambda k: -(native[k] + script[k]))[:args.top]
	print("%7s %7s %7s  function" % ("all%", "native%", "script%"))
	for k in rows:
		a = native[k] + script[k]
		print("%6.1f%% %6.1f%% %6.1f%%  %s" % (100.0 * a / inside, 100.0 * native[k] / inside, 100.0 * script[k] / inside, k[:120]))


if __name__ == "__main__":
	main()
