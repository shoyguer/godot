"""Reads a global (static) variable of a running build twice, to see how fast it changes.

	python read_global.py --pid PID --symbol "GDScript::name_cache_epoch" [--size 4] [--seconds 10]
		[--image hsbench.exe=C:/Github/godot/bin/godot.windows.template_release.x86_64.llvm.exe]

The address comes from the PDB of the image (debug_symbols=yes), relocated to where the exe is loaded.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import native_sampler as ns  # noqa: E402


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument("--pid", type=int, required=True)
	parser.add_argument("--symbol", required=True)
	parser.add_argument("--size", type=int, default=4)
	parser.add_argument("--seconds", type=float, default=10.0)
	parser.add_argument("--image", action="append", default=[])
	args = parser.parse_args()

	k32 = ns.k32
	k32.OpenProcess.restype = wt.HANDLE
	process = k32.OpenProcess(0x0010 | 0x0400, False, args.pid)  # VM_READ | QUERY_INFORMATION
	if not process:
		sys.exit("OpenProcess failed")
	modules = ns.list_modules(process)
	overrides = dict(item.partition("=")[::2] for item in args.image)
	overrides = {k.lower(): v for k, v in overrides.items()}
	dbg = ns._dbghelp()
	dbg.SymLoadModuleExW.restype = ctypes.c_ulonglong
	dbg.SymLoadModuleExW.argtypes = [wt.HANDLE, wt.HANDLE, wt.LPCWSTR, wt.LPCWSTR, ctypes.c_ulonglong, wt.DWORD, ctypes.c_void_p, wt.DWORD]
	dbg.SymFromNameW = dbg.SymFromName
	dbg.SymFromName.argtypes = [wt.HANDLE, ctypes.c_char_p, ctypes.POINTER(ns.SYMBOL_INFO)]
	dbg.SymSetOptions(0x2 | 0x40)
	fake = wt.HANDLE(0x5EEE)
	dbg.SymInitializeW(fake, None, False)
	exe = next(m for m in modules if m[2].lower().endswith(".exe"))
	image = overrides.get(os.path.basename(exe[2]).lower(), exe[2])
	dbg.SymLoadModuleExW(fake, None, image, None, exe[0], exe[1], None, 0)
	info = ns.SYMBOL_INFO()
	info.SizeOfStruct = 88
	info.MaxNameLen = 1000
	if not dbg.SymFromName(fake, args.symbol.encode(), ctypes.byref(info)):
		sys.exit("symbol not found: %s" % args.symbol)
	address = info.Address
	buf = ctypes.create_string_buffer(args.size)
	read = ctypes.c_size_t()

	def value():
		k32.ReadProcessMemory(process, ctypes.c_void_p(address), buf, args.size, ctypes.byref(read))
		return int.from_bytes(buf.raw, "little")

	first = value()
	time.sleep(args.seconds)
	second = value()
	print("%s at 0x%x: %d -> %d (%.1f per second)" % (args.symbol, address, first, second, (second - first) / args.seconds))


if __name__ == "__main__":
	main()
