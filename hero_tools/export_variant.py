"""Exports the bench copy of the game with a given release template, for A/B runs of engine builds.

	python export_variant.py --name nc [--template C:/Github/godot/bin/godot.windows.template_release.x86_64.llvm.exe]

Copies the template to %LOCALAPPDATA%/hero_shooter_bench/tpl_<name>/, points the "Windows Desktop"
preset of the bench copy at it, exports to %LOCALAPPDATA%/hero_shooter_bench/export_<name>/hsbench.exe with
the official 4.7.2 editor (the copy was imported with it), and puts the preset back. The bench copy comes
from hero_shooter/tools/perf_bench/sync_copy.py; this script never touches the game repository.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

BENCH = os.path.join(os.environ["LOCALAPPDATA"], "hero_shooter_bench")
COPY = os.path.join(BENCH, "copy")
GODOT = r"C:\Software\Godot\Godot\Godot_v4.7.2-stable_win64.exe\Godot_v4.7.2-stable_win64_console.exe"
DEFAULT_TEMPLATE = r"C:\Github\godot\bin\godot.windows.template_release.x86_64.llvm.exe"


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--name", required=True)
	parser.add_argument("--template", default=DEFAULT_TEMPLATE)
	parser.add_argument("--copy", default=COPY, help="bench copy to export (copy48 for the 4.8 engine)")
	parser.add_argument("--editor", default=GODOT, help="editor that imported the copy")
	args = parser.parse_args()
	copy = args.copy

	presets = os.path.join(copy, "export_presets.cfg")
	if not os.path.isfile(presets):
		sys.exit("No bench copy at %s (run sync_copy.py first)" % copy)
	tpl_dir = os.path.join(BENCH, "tpl_" + args.name)
	out_dir = os.path.join(BENCH, "export_" + args.name)
	os.makedirs(tpl_dir, exist_ok=True)
	os.makedirs(out_dir, exist_ok=True)
	template = os.path.join(tpl_dir, "windows_release_x86_64.exe")
	shutil.copyfile(args.template, template)

	original = open(presets, "rb").read()
	text = original.decode("utf-8")
	# The first custom_template/release line belongs to the "Windows Desktop" preset (preset.0).
	match = re.search(r'^\[preset\.(\d+)\]\n(?:(?!^\[).*\n)*?^name="Windows Desktop"$', text, re.M)
	if not match:
		sys.exit('no "Windows Desktop" preset')
	options = text.index("[preset.%s.options]" % match.group(1))
	end = text.find("\n[", options + 1)
	end = len(text) if end < 0 else end
	section, count = re.subn(r'^custom_template/release=".*"$', 'custom_template/release="%s"' % template.replace("\\", "/"),
		text[options:end], count=1, flags=re.M)
	if count != 1:
		sys.exit("custom_template/release not found")
	try:
		open(presets, "wb").write((text[:options] + section + text[end:]).encode("utf-8"))
		env = dict(os.environ, PCK_SPLIT="0")
		log = os.path.join(BENCH, "export_%s.log" % args.name)
		with open(log, "w") as handle:
			code = subprocess.run([args.editor, "--headless", "--path", copy, "--export-release", "Windows Desktop",
				os.path.join(out_dir, "hsbench.exe")], stdout=handle, stderr=subprocess.STDOUT, env=env).returncode
	finally:
		open(presets, "wb").write(original)
	if code != 0:
		sys.exit("export failed (%d), see %s" % (code, log))
	print("export:", os.path.join(out_dir, "hsbench.exe"))


if __name__ == "__main__":
	main()
