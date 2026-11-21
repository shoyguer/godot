"""Sampling profiler for a running Godot release build on Windows, with no extra install.

	python native_sampler.py --pid PID [--seconds 30] [--hz 200] [--thread main|busiest] [--depth 64] [--out RAW.json]
		[--image hsbench.exe=C:/Github/godot/bin/godot.windows.template_release.x86_64.llvm.exe]
	python native_sampler.py --report RAW.json [--image ...] [--top 60] [--filter TEXT]

The raw file keeps addresses and the module list, so it can be symbolized again after the game exits.

Suspends one thread of the process at a fixed rate, walks its stack with dbghelp (StackWalk64) and
symbolizes the frames from the PDB of the build (debug_symbols=yes). An exported game exe is its template
plus the pack, so --image points its symbols at the template exe, whose .pdb sits next to it.

Output: self time (leaf frame) and inclusive time (any frame) per function, as a share of the samples.
The thread stays suspended while its stack is read (well under a millisecond), so the game slows down a
little, evenly across the frame: shares stay right, absolute times do not.
"""
import argparse
import collections
import ctypes
import ctypes.wintypes as wt
import json
import os
import sys
import time

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
ntdll = ctypes.WinDLL("ntdll")

PROCESS_ALL_ACCESS = 0x1F0FFF
THREAD_ALL_ACCESS = 0x1F03FF
TH32CS_SNAPTHREAD = 0x00000004
CONTEXT_AMD64 = 0x00100000
CONTEXT_FULL = CONTEXT_AMD64 | 0x1 | 0x2 | 0x8
IMAGE_FILE_MACHINE_AMD64 = 0x8664


class M128A(ctypes.Structure):
	_fields_ = [("Low", ctypes.c_ulonglong), ("High", ctypes.c_longlong)]


class CONTEXT(ctypes.Structure):
	_fields_ = [
		("P1Home", ctypes.c_ulonglong), ("P2Home", ctypes.c_ulonglong), ("P3Home", ctypes.c_ulonglong),
		("P4Home", ctypes.c_ulonglong), ("P5Home", ctypes.c_ulonglong), ("P6Home", ctypes.c_ulonglong),
		("ContextFlags", wt.DWORD), ("MxCsr", wt.DWORD),
		("SegCs", wt.WORD), ("SegDs", wt.WORD), ("SegEs", wt.WORD), ("SegFs", wt.WORD), ("SegGs", wt.WORD),
		("SegSs", wt.WORD), ("EFlags", wt.DWORD),
		("Dr0", ctypes.c_ulonglong), ("Dr1", ctypes.c_ulonglong), ("Dr2", ctypes.c_ulonglong),
		("Dr3", ctypes.c_ulonglong), ("Dr6", ctypes.c_ulonglong), ("Dr7", ctypes.c_ulonglong),
		("Rax", ctypes.c_ulonglong), ("Rcx", ctypes.c_ulonglong), ("Rdx", ctypes.c_ulonglong),
		("Rbx", ctypes.c_ulonglong), ("Rsp", ctypes.c_ulonglong), ("Rbp", ctypes.c_ulonglong),
		("Rsi", ctypes.c_ulonglong), ("Rdi", ctypes.c_ulonglong), ("R8", ctypes.c_ulonglong),
		("R9", ctypes.c_ulonglong), ("R10", ctypes.c_ulonglong), ("R11", ctypes.c_ulonglong),
		("R12", ctypes.c_ulonglong), ("R13", ctypes.c_ulonglong), ("R14", ctypes.c_ulonglong),
		("R15", ctypes.c_ulonglong), ("Rip", ctypes.c_ulonglong),
		("FltSave", ctypes.c_byte * 512),
		("VectorRegister", M128A * 26), ("VectorControl", ctypes.c_ulonglong),
		("DebugControl", ctypes.c_ulonglong), ("LastBranchToRip", ctypes.c_ulonglong),
		("LastBranchFromRip", ctypes.c_ulonglong), ("LastExceptionToRip", ctypes.c_ulonglong),
		("LastExceptionFromRip", ctypes.c_ulonglong),
	]


class ADDRESS64(ctypes.Structure):
	_fields_ = [("Offset", ctypes.c_ulonglong), ("Segment", wt.WORD), ("Mode", ctypes.c_int)]


class KDHELP64(ctypes.Structure):
	_fields_ = [("Thread", ctypes.c_ulonglong), ("ThCallbackStack", wt.DWORD), ("ThCallbackBStore", wt.DWORD),
		("NextCallback", wt.DWORD), ("FramePointer", wt.DWORD), ("KiCallUserMode", ctypes.c_ulonglong),
		("KeUserCallbackDispatcher", ctypes.c_ulonglong), ("SystemRangeStart", ctypes.c_ulonglong),
		("KiUserExceptionDispatcher", ctypes.c_ulonglong), ("StackBase", ctypes.c_ulonglong),
		("StackLimit", ctypes.c_ulonglong), ("BuildVersion", wt.DWORD), ("RetpolineStubFunctionTableSize", wt.DWORD),
		("RetpolineStubFunctionTable", ctypes.c_ulonglong), ("RetpolineStubOffset", wt.DWORD),
		("RetpolineStubSize", wt.DWORD), ("Reserved0", ctypes.c_ulonglong * 2)]


class STACKFRAME64(ctypes.Structure):
	_fields_ = [("AddrPC", ADDRESS64), ("AddrReturn", ADDRESS64), ("AddrFrame", ADDRESS64), ("AddrStack", ADDRESS64),
		("AddrBStore", ADDRESS64), ("FuncTableEntry", ctypes.c_void_p), ("Params", ctypes.c_ulonglong * 4),
		("Far", wt.BOOL), ("Virtual", wt.BOOL), ("Reserved", ctypes.c_ulonglong * 3), ("KdHelp", KDHELP64)]


class THREADENTRY32(ctypes.Structure):
	_fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ThreadID", wt.DWORD),
		("th32OwnerProcessID", wt.DWORD), ("tpBasePri", ctypes.c_long), ("tpDeltaPri", ctypes.c_long), ("dwFlags", wt.DWORD)]


class SYMBOL_INFO(ctypes.Structure):
	_fields_ = [("SizeOfStruct", wt.ULONG), ("TypeIndex", wt.ULONG), ("Reserved", ctypes.c_ulonglong * 2),
		("Index", wt.ULONG), ("Size", wt.ULONG), ("ModBase", ctypes.c_ulonglong), ("Flags", wt.ULONG),
		("Value", ctypes.c_ulonglong), ("Address", ctypes.c_ulonglong), ("Register", wt.ULONG),
		("Scope", wt.ULONG), ("Tag", wt.ULONG), ("NameLen", wt.ULONG), ("MaxNameLen", wt.ULONG),
		("Name", ctypes.c_char * 1024)]


def _dbghelp():
	# The dbghelp of System32 reads PDBs of current toolsets well enough for function names.
	dll = ctypes.WinDLL("dbghelp", use_last_error=True)
	dll.SymInitializeW.argtypes = [wt.HANDLE, wt.LPCWSTR, wt.BOOL]
	dll.SymSetOptions.argtypes = [wt.DWORD]
	dll.SymFromAddr.argtypes = [wt.HANDLE, ctypes.c_ulonglong, ctypes.POINTER(ctypes.c_ulonglong), ctypes.POINTER(SYMBOL_INFO)]
	dll.SymFunctionTableAccess64.restype = ctypes.c_void_p
	dll.SymFunctionTableAccess64.argtypes = [wt.HANDLE, ctypes.c_ulonglong]
	dll.SymGetModuleBase64.restype = ctypes.c_ulonglong
	dll.SymGetModuleBase64.argtypes = [wt.HANDLE, ctypes.c_ulonglong]
	dll.SymRefreshModuleList.argtypes = [wt.HANDLE]
	dll.StackWalk64.argtypes = [wt.DWORD, wt.HANDLE, wt.HANDLE, ctypes.POINTER(STACKFRAME64), ctypes.c_void_p,
		ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
	return dll


def threads_of(pid):
	snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
	entry = THREADENTRY32()
	entry.dwSize = ctypes.sizeof(THREADENTRY32)
	found = []
	ok = k32.Thread32First(snap, ctypes.byref(entry))
	while ok:
		if entry.th32OwnerProcessID == pid:
			found.append(entry.th32ThreadID)
		ok = k32.Thread32Next(snap, ctypes.byref(entry))
	k32.CloseHandle(snap)
	return found


def thread_cpu(handle):
	c, e, kt, ut = wt.FILETIME(), wt.FILETIME(), wt.FILETIME(), wt.FILETIME()
	k32.GetThreadTimes(handle, ctypes.byref(c), ctypes.byref(e), ctypes.byref(kt), ctypes.byref(ut))
	return ((kt.dwHighDateTime << 32) | kt.dwLowDateTime) + ((ut.dwHighDateTime << 32) | ut.dwLowDateTime), \
		(c.dwHighDateTime << 32) | c.dwLowDateTime


def pick_thread(pid, mode):
	"""main: the oldest thread (Godot runs the main loop on it). busiest: most CPU over one second."""
	k32.OpenThread.restype = wt.HANDLE
	handles = {}
	for tid in threads_of(pid):
		h = k32.OpenThread(THREAD_ALL_ACCESS, False, tid)
		if h:
			handles[tid] = h
	if mode == "main":
		tid = min(handles, key=lambda t: thread_cpu(handles[t])[1])
	else:
		before = {t: thread_cpu(h)[0] for t, h in handles.items()}
		time.sleep(1.0)
		tid = max(handles, key=lambda t: thread_cpu(handles[t])[0] - before[t])
	for t, h in handles.items():
		if t != tid:
			k32.CloseHandle(h)
	return tid, handles[tid]


def sample(pid, seconds, hz, mode, depth):
	k32.OpenProcess.restype = wt.HANDLE
	process = k32.OpenProcess(PROCESS_ALL_ACCESS, False, pid)
	if not process:
		sys.exit("OpenProcess failed: %d" % ctypes.get_last_error())
	dbg = _dbghelp()
	dbg.SymSetOptions(0x2 | 0x4 | 0x10)  # SYMOPT_UNDNAME | DEFERRED_LOADS | LOAD_LINES off; FAIL_CRITICAL
	if not dbg.SymInitializeW(process, None, True):
		sys.exit("SymInitialize failed: %d" % ctypes.get_last_error())
	tid, thread = pick_thread(pid, mode)
	print("sampling thread %d of pid %d for %.0f s at %d Hz" % (tid, pid, seconds, hz))
	ctx_buf = ctypes.create_string_buffer(ctypes.sizeof(CONTEXT) + 16)
	addr = (ctypes.addressof(ctx_buf) + 15) & ~15
	ctx = CONTEXT.from_address(addr)
	table = ctypes.cast(dbg.SymFunctionTableAccess64, ctypes.c_void_p)
	base = ctypes.cast(dbg.SymGetModuleBase64, ctypes.c_void_p)
	stacks = collections.Counter()
	period = 1.0 / hz
	end = time.perf_counter() + seconds
	next_t = time.perf_counter()
	taken = 0
	while time.perf_counter() < end:
		if k32.SuspendThread(thread) == 0xFFFFFFFF:
			break
		try:
			ctx.ContextFlags = CONTEXT_FULL
			if not k32.GetThreadContext(thread, ctypes.c_void_p(addr)):
				continue
			frame = STACKFRAME64()
			frame.AddrPC.Offset, frame.AddrPC.Mode = ctx.Rip, 3
			frame.AddrFrame.Offset, frame.AddrFrame.Mode = ctx.Rbp, 3
			frame.AddrStack.Offset, frame.AddrStack.Mode = ctx.Rsp, 3
			pcs = []
			while len(pcs) < depth:
				if not dbg.StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, ctypes.byref(frame), ctypes.c_void_p(addr),
						None, table, base, None):
					break
				if frame.AddrPC.Offset == 0:
					break
				pcs.append(frame.AddrPC.Offset)
			stacks[tuple(pcs)] += 1
			taken += 1
		finally:
			k32.ResumeThread(thread)
		next_t += period
		wait = next_t - time.perf_counter()
		if wait > 0:
			time.sleep(wait)
		else:
			next_t = time.perf_counter()
	modules = list_modules(process)
	k32.CloseHandle(thread)
	k32.CloseHandle(process)
	return {"pid": pid, "thread": tid, "samples": taken, "seconds": seconds, "modules": modules,
		"stacks": [[["0x%x" % pc for pc in pcs], count] for pcs, count in stacks.most_common()]}


class MODULEINFO(ctypes.Structure):
	_fields_ = [("lpBaseOfDll", ctypes.c_void_p), ("SizeOfImage", wt.DWORD), ("EntryPoint", ctypes.c_void_p)]


def list_modules(process):
	"""[[base, size, path]] of every module loaded in the process."""
	psapi = ctypes.WinDLL("psapi")
	handles = (ctypes.c_void_p * 2048)()
	needed = wt.DWORD()
	psapi.EnumProcessModulesEx(process, handles, ctypes.sizeof(handles), ctypes.byref(needed), 3)
	found = []
	for i in range(min(needed.value // ctypes.sizeof(ctypes.c_void_p), 2048)):
		info = MODULEINFO()
		psapi.GetModuleInformation(process, ctypes.c_void_p(handles[i]), ctypes.byref(info), ctypes.sizeof(info))
		name = ctypes.create_unicode_buffer(1024)
		psapi.GetModuleFileNameExW(process, ctypes.c_void_p(handles[i]), name, 1024)
		found.append([info.lpBaseOfDll or 0, info.SizeOfImage, name.value])
	return found


class IMAGEHLP_LINEW64(ctypes.Structure):
	_fields_ = [("SizeOfStruct", wt.DWORD), ("Key", ctypes.c_void_p), ("LineNumber", wt.DWORD),
		("FileName", ctypes.c_wchar_p), ("Address", ctypes.c_ulonglong)]


def symbolize(data, image_overrides, lines_of=""):
	"""Replaces the raw addresses of data["stacks"] by function names. image_overrides maps a module file
	name (such as hsbench.exe) to the image whose PDB matches it (the template the export came from).
	With lines_of, leaf frames of functions whose name holds that text get their source line appended."""
	overrides = {}
	for item in image_overrides:
		name, _, path = item.partition("=")
		overrides[name.lower()] = path
	dbg = _dbghelp()
	dbg.SymLoadModuleExW.restype = ctypes.c_ulonglong
	dbg.SymLoadModuleExW.argtypes = [wt.HANDLE, wt.HANDLE, wt.LPCWSTR, wt.LPCWSTR, ctypes.c_ulonglong, wt.DWORD, ctypes.c_void_p, wt.DWORD]
	dbg.SymSetOptions(0x2 | 0x4 | 0x10 | 0x40)  # UNDNAME | DEFERRED_LOADS | LOAD_LINES | LOAD_ANYTHING
	dbg.SymGetLineFromAddrW64.argtypes = [wt.HANDLE, ctypes.c_ulonglong, ctypes.POINTER(wt.DWORD), ctypes.POINTER(IMAGEHLP_LINEW64)]
	fake = wt.HANDLE(0x5EED)
	dbg.SymInitializeW(fake, ";".join(sorted({os.path.dirname(p) for p in overrides.values()})) or None, False)
	for base, size, path in data.get("modules", []):
		image = overrides.get(os.path.basename(path).lower(), path)
		dbg.SymLoadModuleExW(fake, None, image, None, base, size, None, 0)
	info = SYMBOL_INFO()
	info.SizeOfStruct = 88  # sizeof(SYMBOL_INFO) in C, without the name buffer
	info.MaxNameLen = 1000
	disp = ctypes.c_ulonglong()
	modules = sorted(data.get("modules", []))
	names = {}

	def name_of(text):
		if not text.startswith("0x"):
			return text
		if text in names:
			return names[text]
		pc = int(text, 16)
		if dbg.SymFromAddr(fake, pc, ctypes.byref(disp), ctypes.byref(info)):
			names[text] = info.Name.decode("utf-8", "replace")
		else:
			owner = next((os.path.basename(p) for b, s, p in modules if b <= pc < b + s), "?")
			names[text] = "%s!0x%x" % (owner, pc)
		return names[text]

	def leaf_of(text):
		name = name_of(text)
		if not lines_of or lines_of not in name or not text.startswith("0x"):
			return name
		line = IMAGEHLP_LINEW64()
		line.SizeOfStruct = ctypes.sizeof(IMAGEHLP_LINEW64)
		off = wt.DWORD()
		if dbg.SymGetLineFromAddrW64(fake, int(text, 16), ctypes.byref(off), ctypes.byref(line)):
			return "%s @%s:%d" % (name, os.path.basename(line.FileName), line.LineNumber)
		return name

	merged = collections.Counter()
	for frames, count in data["stacks"]:
		if not frames:
			continue
		merged[(leaf_of(frames[0]),) + tuple(name_of(f) for f in frames[1:])] += count
	data["stacks"] = [[list(frames), count] for frames, count in merged.most_common()]


def report(data, top, filt):
	total = max(data["samples"], 1)
	self_c = collections.Counter()
	incl = collections.Counter()
	for frames, count in data["stacks"]:
		if not frames:
			continue
		self_c[frames[0]] += count
		for name in set(frames):
			incl[name] += count
	print("samples: %d" % total)
	print("\n== self ==")
	for name, count in self_c.most_common(top):
		if filt and filt not in name:
			continue
		print("%6.2f%%  %s" % (100.0 * count / total, name[:150]))
	print("\n== inclusive ==")
	for name, count in incl.most_common(top):
		if filt and filt not in name:
			continue
		print("%6.2f%%  %s" % (100.0 * count / total, name[:150]))


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--pid", type=int)
	parser.add_argument("--seconds", type=float, default=30.0)
	parser.add_argument("--hz", type=int, default=200)
	parser.add_argument("--thread", default="main", choices=["main", "busiest"])
	parser.add_argument("--depth", type=int, default=64)
	parser.add_argument("--image", action="append", default=[], help="NAME=PATH: symbols of module NAME come from image PATH")
	parser.add_argument("--symbolize", default="", help="symbolize a raw sample file again (needs its modules list)")
	parser.add_argument("--out", default="")
	parser.add_argument("--report", default="")
	parser.add_argument("--top", type=int, default=60)
	parser.add_argument("--filter", default="")
	parser.add_argument("--lines", default="", help="leaf frames of functions holding this text show their source line")
	args = parser.parse_args()
	if args.report:
		data = json.load(open(args.report, encoding="utf-8"))
		if args.symbolize or any(f.startswith("0x") for frames, _ in data["stacks"][:5] for f in frames):
			symbolize(data, args.image, args.lines)
		report(data, args.top, args.filter)
		return
	if not args.pid:
		sys.exit("--pid or --report needed")
	data = sample(args.pid, args.seconds, args.hz, args.thread, args.depth)
	# The raw file keeps the addresses, so a later --report can symbolize it with other images.
	if args.out:
		json.dump(data, open(args.out, "w", encoding="utf-8"))
		print("written", args.out)
	symbolize(data, args.image, args.lines)
	report(data, args.top, args.filter)


if __name__ == "__main__":
	main()
