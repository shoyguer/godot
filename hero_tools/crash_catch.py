"""Runs a program under a minimal debugger and prints the symbolized stack of the first crash.

	python crash_catch.py [--symbols C:/Github/godot/bin] -- <exe> [args...]

Catches access violations and other fatal exceptions (first chance for access violations, since
Godot's own handler may swallow the second chance), walks the faulting thread with StackWalk64 and
names the frames from the PDBs found next to the modules or in --symbols. Breakpoints and C++
exceptions handled by the program pass through untouched.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import native_sampler as ns  # noqa: E402

k32 = ns.k32
DEBUG_ONLY_THIS_PROCESS = 0x2
EXCEPTION_DEBUG_EVENT = 1
CREATE_PROCESS_DEBUG_EVENT = 3
EXIT_PROCESS_DEBUG_EVENT = 5
LOAD_DLL_DEBUG_EVENT = 6
DBG_CONTINUE = 0x00010002
DBG_EXCEPTION_NOT_HANDLED = 0x80010001
FATAL = {0xC0000005: "access violation", 0xC000001D: "illegal instruction", 0xC0000094: "integer divide by zero",
	0xC00000FD: "stack overflow", 0xC0000409: "stack buffer overrun", 0xC0000374: "heap corruption"}


class EXCEPTION_RECORD(ctypes.Structure):
	pass


EXCEPTION_RECORD._fields_ = [("ExceptionCode", wt.DWORD), ("ExceptionFlags", wt.DWORD),
	("ExceptionRecord", ctypes.POINTER(EXCEPTION_RECORD)), ("ExceptionAddress", ctypes.c_void_p),
	("NumberParameters", wt.DWORD), ("ExceptionInformation", ctypes.c_ulonglong * 15)]


class EXCEPTION_DEBUG_INFO(ctypes.Structure):
	_fields_ = [("ExceptionRecord", EXCEPTION_RECORD), ("dwFirstChance", wt.DWORD)]


class DEBUG_EVENT(ctypes.Structure):
	class _U(ctypes.Union):
		_fields_ = [("Exception", EXCEPTION_DEBUG_INFO), ("raw", ctypes.c_byte * 160)]
	_fields_ = [("dwDebugEventCode", wt.DWORD), ("dwProcessId", wt.DWORD), ("dwThreadId", wt.DWORD), ("u", _U)]


class STARTUPINFO(ctypes.Structure):
	_fields_ = [("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR), ("lpTitle", wt.LPWSTR),
		("dwX", wt.DWORD), ("dwY", wt.DWORD), ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD), ("dwXCountChars", wt.DWORD),
		("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD), ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD),
		("cbReserved2", wt.WORD), ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE), ("hStdOutput", wt.HANDLE),
		("hStdError", wt.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
	_fields_ = [("hProcess", wt.HANDLE), ("hThread", wt.HANDLE), ("dwProcessId", wt.DWORD), ("dwThreadId", wt.DWORD)]


def stack_of(process, thread_id, symbols):
	dbg = ns._dbghelp()
	dbg.SymSetOptions(0x2 | 0x10 | 0x40)
	dbg.SymInitializeW(process, symbols or None, True)
	dbg.SymRefreshModuleList(process)
	k32.OpenThread.restype = wt.HANDLE
	thread = k32.OpenThread(0x1F03FF, False, thread_id)
	buf = ctypes.create_string_buffer(ctypes.sizeof(ns.CONTEXT) + 16)
	addr = (ctypes.addressof(buf) + 15) & ~15
	ctx = ns.CONTEXT.from_address(addr)
	ctx.ContextFlags = ns.CONTEXT_FULL
	k32.GetThreadContext(thread, ctypes.c_void_p(addr))
	frame = ns.STACKFRAME64()
	frame.AddrPC.Offset, frame.AddrPC.Mode = ctx.Rip, 3
	frame.AddrFrame.Offset, frame.AddrFrame.Mode = ctx.Rbp, 3
	frame.AddrStack.Offset, frame.AddrStack.Mode = ctx.Rsp, 3
	table = ctypes.cast(dbg.SymFunctionTableAccess64, ctypes.c_void_p)
	base = ctypes.cast(dbg.SymGetModuleBase64, ctypes.c_void_p)
	info = ns.SYMBOL_INFO()
	info.SizeOfStruct = 88
	info.MaxNameLen = 1000
	line = ns.IMAGEHLP_LINEW64()
	line.SizeOfStruct = ctypes.sizeof(ns.IMAGEHLP_LINEW64)
	dbg.SymGetLineFromAddrW64.argtypes = [wt.HANDLE, ctypes.c_ulonglong, ctypes.POINTER(wt.DWORD), ctypes.POINTER(ns.IMAGEHLP_LINEW64)]
	disp = ctypes.c_ulonglong()
	off = wt.DWORD()
	frames = []
	while len(frames) < 48 and dbg.StackWalk64(0x8664, process, thread, ctypes.byref(frame), ctypes.c_void_p(addr), None, table, base, None):
		pc = frame.AddrPC.Offset
		if not pc:
			break
		name = "0x%x" % pc
		if dbg.SymFromAddr(process, pc, ctypes.byref(disp), ctypes.byref(info)):
			name = info.Name.decode("utf-8", "replace")
		where = ""
		if dbg.SymGetLineFromAddrW64(process, pc, ctypes.byref(off), ctypes.byref(line)):
			where = " @%s:%d" % (os.path.basename(line.FileName), line.LineNumber)
		frames.append(name + where)
	return frames


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--symbols", default="")
	parser.add_argument("command", nargs=argparse.REMAINDER)
	args = parser.parse_args()
	command = args.command[1:] if args.command and args.command[0] == "--" else args.command
	if not command:
		sys.exit("no command")

	si = STARTUPINFO()
	si.cb = ctypes.sizeof(si)
	pi = PROCESS_INFORMATION()
	cmdline = subprocess.list2cmdline(command)
	k32.CreateProcessW.argtypes = [wt.LPCWSTR, wt.LPWSTR, ctypes.c_void_p, ctypes.c_void_p, wt.BOOL, wt.DWORD, ctypes.c_void_p,
		wt.LPCWSTR, ctypes.POINTER(STARTUPINFO), ctypes.POINTER(PROCESS_INFORMATION)]
	if not k32.CreateProcessW(None, ctypes.create_unicode_buffer(cmdline), None, None, False, DEBUG_ONLY_THIS_PROCESS, None,
			None, ctypes.byref(si), ctypes.byref(pi)):
		sys.exit("CreateProcess failed: %d" % ctypes.get_last_error())

	event = DEBUG_EVENT()
	while k32.WaitForDebugEvent(ctypes.byref(event), 0xFFFFFFFF):
		status = DBG_CONTINUE
		if event.dwDebugEventCode == EXCEPTION_DEBUG_EVENT:
			record = event.u.Exception.ExceptionRecord
			code = record.ExceptionCode
			status = DBG_EXCEPTION_NOT_HANDLED
			if code in FATAL and (code == 0xC0000005 or not event.u.Exception.dwFirstChance):
				print("CRASH %s (0x%08x) at 0x%x, thread %d, %s chance" % (FATAL[code], code, record.ExceptionAddress or 0,
					event.dwThreadId, "first" if event.u.Exception.dwFirstChance else "second"))
				for index, frame in enumerate(stack_of(pi.hProcess, event.dwThreadId, args.symbols)):
					print("  #%02d %s" % (index, frame))
				k32.TerminateProcess(pi.hProcess, 1)
		elif event.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT:
			k32.ContinueDebugEvent(event.dwProcessId, event.dwThreadId, DBG_CONTINUE)
			break
		k32.ContinueDebugEvent(event.dwProcessId, event.dwThreadId, status)
	code = wt.DWORD()
	k32.GetExitCodeProcess(pi.hProcess, ctypes.byref(code))
	print("exit code %d" % code.value)


if __name__ == "__main__":
	main()
