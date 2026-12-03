"""Running processes by image name, without spawning anything (no tasklist, no wsl).
Windows: toolhelp snapshot plus QueryFullProcessImageNameW through ctypes. Elsewhere: /proc.
Every function fails open: an error returns what was found so far, or []."""
import os

TH32CS_SNAPPROCESS = 0x00000002
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000


def _windows(names):
    import ctypes
    from ctypes import wintypes

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                    ("th32ProcessID", wintypes.DWORD), ("th32DefaultHeapID", ctypes.c_size_t),
                    ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                    ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", ctypes.c_long),
                    ("dwFlags", wintypes.DWORD), ("szExeFile", ctypes.c_wchar * 260)]

    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    k32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    k32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    k32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
    k32.OpenProcess.restype = wintypes.HANDLE
    k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    k32.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR,
                                               ctypes.POINTER(wintypes.DWORD)]
    k32.CloseHandle.argtypes = [wintypes.HANDLE]

    out = []
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if not snap or snap == wintypes.HANDLE(-1).value:
        return out
    try:
        e = PROCESSENTRY32W()
        e.dwSize = ctypes.sizeof(PROCESSENTRY32W)
        ok = k32.Process32FirstW(snap, ctypes.byref(e))
        while ok:
            if e.szExeFile.lower() in names:
                path = ""
                h = k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, e.th32ProcessID)
                if h:
                    try:
                        buf = ctypes.create_unicode_buffer(1024)
                        size = wintypes.DWORD(1024)
                        if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)):
                            path = buf.value
                    finally:
                        k32.CloseHandle(h)
                out.append((int(e.th32ProcessID), path))
            ok = k32.Process32NextW(snap, ctypes.byref(e))
    finally:
        k32.CloseHandle(snap)
    return out


def _proc_fs(names):
    out = []
    for pid in os.listdir("/proc"):
        if not pid.isdigit():
            continue
        try:
            path = os.readlink("/proc/%s/exe" % pid)
        except OSError:
            continue
        if os.path.basename(path).lower() in names:
            out.append((int(pid), path))
    return out


def by_image(names):
    """[(pid, image path or '')] for processes whose image file name (lower-case) is in names."""
    names = {n.lower() for n in names}
    try:
        return _windows(names) if os.name == "nt" else _proc_fs(names)
    except Exception:
        return []


def under_root(found, root):
    """(inside, unknown): the processes whose image lies under root, and those with no readable path."""
    r = (root or "").replace("\\", "/").rstrip("/").lower()
    inside, unknown = [], []
    for pid, path in found:
        p = path.replace("\\", "/").lower()
        if not p:
            unknown.append((pid, ""))
        elif r and p.startswith(r + "/"):
            inside.append((pid, path.replace("\\", "/")))
    return inside, unknown
