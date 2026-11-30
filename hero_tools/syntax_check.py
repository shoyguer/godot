"""Checks C++ files of the engine for compile errors without building: clang-cl -fsyntax-only, at Idle priority,
with the flags of the editor build (compile_commands.json). A new file of a module borrows the flags of a
sibling file of the same folder.

	python hero_tools/syntax_check.py modules/hero_core/hero_body_core.cpp [more files...]

compile_commands.json comes from:
	python -m SCons compiledb=yes compiledb_gen_only=yes platform=windows arch=x86_64 target=editor
		production=yes use_llvm=yes lto=thin d3d12=yes debug_symbols=yes debug_paths_relative=yes
"""
import json
import os
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LLVM = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin"
IDLE = 0x00000040


def norm(path):
	return os.path.normcase(os.path.normpath(os.path.join(ROOT, path)))


def command_for(entries, target):
	sibling = None
	for entry in entries:
		path = norm(entry["file"])
		if path == target:
			return entry["command"], entry["file"]
		if sibling is None and os.path.dirname(path) == os.path.dirname(target):
			sibling = entry
	if sibling is None:
		return None, None
	return sibling["command"], sibling["file"]


def main():
	with open(os.path.join(ROOT, "compile_commands.json"), encoding="utf-8") as handle:
		entries = json.load(handle)
	failed = 0
	for name in sys.argv[1:]:
		target = norm(name)
		command, source = command_for(entries, target)
		if not command:
			print("%s: no flags found" % name)
			failed += 1
			continue
		args = shlex.split(command, posix=False)
		out = []
		skip = False
		for arg in args[1:]:
			if skip:
				skip = False
				continue
			if arg.startswith("/Fo") or arg in ("-flto=thin", "/Zi", "/FS"):
				continue
			if arg == "/c":
				skip = True
				continue
			out.append(arg)
		full = [os.path.join(LLVM, "clang-cl.exe"), "-fsyntax-only", "/c", os.path.relpath(target, ROOT)] + out
		result = subprocess.run(full, cwd=ROOT, capture_output=True, text=True, creationflags=IDLE)
		text = (result.stdout + result.stderr).strip()
		if result.returncode == 0:
			print("%s: ok" % name)
		else:
			failed += 1
			print("%s: FAILED\n%s" % (name, text))
	sys.exit(1 if failed else 0)


if __name__ == "__main__":
	main()
