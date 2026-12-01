"""Run one build or compile command at a time, on half of the CPU threads (d-128).

Usage: python .claude/tools/build_slot.py <command> [args...]

Waits until no other build holds the slot, binds itself (and so its children) to half of the logical CPUs, runs
the command and exits with its exit code. The slot is an OS file lock on build/.build_slot: it is released when
this process ends, however it ends, and on Windows its children end with it (a job object). A WSL build is started
from Windows through this script too; WSL is already limited to half of the threads by its own configuration. A command run inside a slot takes it as given and does not wait again.
"""
import ctypes
import errno
import os
import pathlib
import shutil
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
LOCK = ROOT / "build" / ".build_slot"
POLL_SECONDS = 2
REPORT_SECONDS = 60


def try_lock(handle):
	try:
		if os.name == "nt":
			import msvcrt
			handle.seek(0)
			msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
		else:
			import fcntl
			fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
		return True
	except OSError as e:
		if e.errno not in (errno.EACCES, errno.EAGAIN, errno.EDEADLK):
			raise
		return False


def limit_this_process():
	"""Half of the CPUs, and on Windows a job that ends every child when this process ends."""
	half = max(1, (os.cpu_count() or 2) // 2)
	if os.name != "nt":
		os.sched_setaffinity(0, sorted(os.sched_getaffinity(0))[:half])
		return True
	kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
	kernel32.GetCurrentProcess.restype = ctypes.c_void_p
	kernel32.CreateJobObjectW.restype = ctypes.c_void_p
	kernel32.CreateJobObjectW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p]
	kernel32.SetInformationJobObject.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32]
	kernel32.AssignProcessToJobObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
	kernel32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
	me = kernel32.GetCurrentProcess()
	# JOBOBJECT_EXTENDED_LIMIT_INFORMATION (144 bytes on x64); LimitFlags is at offset 16, KILL_ON_JOB_CLOSE is 0x2000.
	info = (ctypes.c_byte * 144)()
	ctypes.c_uint32.from_buffer(info, 16).value = 0x2000
	job = kernel32.CreateJobObjectW(None, None)
	if not (job and kernel32.SetInformationJobObject(job, 9, info, 144)
	        and kernel32.AssignProcessToJobObject(job, me)
	        and kernel32.SetProcessAffinityMask(me, (1 << min(half, 63)) - 1)):
		print("build_slot: the limits could not be set, error", ctypes.get_last_error(), file=sys.stderr, flush=True)
		return False
	return True


def run(command, env=None):
	try:
		return subprocess.run(command, env=env).returncode
	except KeyboardInterrupt:
		return 130


def main():
	if len(sys.argv) < 2:
		print(__doc__)
		return 2
	program = shutil.which(sys.argv[1])
	if not program:
		print("build_slot: command not found:", sys.argv[1], file=sys.stderr)
		return 127
	command = [program, *sys.argv[2:]]
	if os.environ.get("HB_BUILD_SLOT"):
		return run(command)
	LOCK.parent.mkdir(exist_ok=True)
	with open(LOCK, "a+b") as handle:
		start = said = time.monotonic()
		while not try_lock(handle):
			time.sleep(POLL_SECONDS)
			if time.monotonic() - said >= REPORT_SECONDS:
				said = time.monotonic()
				print("build_slot: waited %d s for another build" % (said - start), file=sys.stderr, flush=True)
		if not limit_this_process():
			return 3
		# A reused MSBuild node would keep another process's CPU set and outlive the slot.
		env = dict(os.environ, HB_BUILD_SLOT="1", MSBUILDDISABLENODEREUSE="1")
		return run(command, env)


if __name__ == "__main__":
	sys.exit(main())
