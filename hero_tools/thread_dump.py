"""Prints the native stack of every thread of a running process once, symbolized from the build's PDB.
For hangs: run it on the stuck process before killing it.

	python hero_tools/thread_dump.py --pid N [--image hsbench.exe=C:/Github/godot/bin/<template>.exe] [--depth 40]
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import native_sampler as ns  # noqa: E402


def walk(process, dbg, tid, depth):
	k32 = ns.k32
	k32.OpenThread.restype = wt.HANDLE
	thread = k32.OpenThread(ns.THREAD_ALL_ACCESS, False, tid)
	if not thread:
		return []
	ctx_buf = ctypes.create_string_buffer(ctypes.sizeof(ns.CONTEXT) + 16)
	addr = (ctypes.addressof(ctx_buf) + 15) & ~15
	ctx = ns.CONTEXT.from_address(addr)
	table = ctypes.cast(dbg.SymFunctionTableAccess64, ctypes.c_void_p)
	base = ctypes.cast(dbg.SymGetModuleBase64, ctypes.c_void_p)
	pcs = []
	if k32.SuspendThread(thread) == 0xFFFFFFFF:
		k32.CloseHandle(thread)
		return []
	try:
		ctx.ContextFlags = ns.CONTEXT_FULL
		if k32.GetThreadContext(thread, ctypes.c_void_p(addr)):
			frame = ns.STACKFRAME64()
			frame.AddrPC.Offset, frame.AddrPC.Mode = ctx.Rip, 3
			frame.AddrFrame.Offset, frame.AddrFrame.Mode = ctx.Rbp, 3
			frame.AddrStack.Offset, frame.AddrStack.Mode = ctx.Rsp, 3
			while len(pcs) < depth:
				if not dbg.StackWalk64(ns.IMAGE_FILE_MACHINE_AMD64, process, thread, ctypes.byref(frame),
						ctypes.c_void_p(addr), None, table, base, None):
					break
				if frame.AddrPC.Offset == 0:
					break
				pcs.append(frame.AddrPC.Offset)
	finally:
		k32.ResumeThread(thread)
		k32.CloseHandle(thread)
	return pcs


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument("--pid", type=int, required=True)
	parser.add_argument("--depth", type=int, default=40)
	parser.add_argument("--image", action="append", default=[])
	parser.add_argument("--skip-idle", action="store_true", help="hide threads whose top frames are only waits")
	args = parser.parse_args()
	ns.k32.OpenProcess.restype = wt.HANDLE
	process = ns.k32.OpenProcess(ns.PROCESS_ALL_ACCESS, False, args.pid)
	if not process:
		sys.exit("OpenProcess failed: %d" % ctypes.get_last_error())
	dbg = ns._dbghelp()
	dbg.SymSetOptions(0x2 | 0x4 | 0x10)
	dbg.SymInitializeW(process, None, True)
	raw = [(tid, walk(process, dbg, tid, args.depth)) for tid in ns.threads_of(args.pid)]
	modules = ns.list_modules(process)
	ns.k32.CloseHandle(process)
	for tid, pcs in raw:
		data = {"stacks": [[["0x%x" % pc for pc in pcs], 1]], "modules": modules, "samples": 1}
		ns.symbolize(data, args.image)
		frames = data["stacks"][0][0] if data["stacks"] else []
		print("=== thread %d (%d frames)" % (tid, len(frames)))
		for name in frames:
			print("    " + name)


if __name__ == "__main__":
	main()
