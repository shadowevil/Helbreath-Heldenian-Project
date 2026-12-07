"""O1: OS-specific code lives only in a small platform file (user, 2026-12-07, d-194 in
.claude/docs/decisions/naming-and-phase-r.md; coding-standards/language-use.md section 13): "Do both,
make it only happen when Windows is detected".

Meaning: first-party C++ uses the standard library and makes no OS calls (CLAUDE.md cross-platform
rules). Where the standard library cannot do the job, the OS call sits in one small platform file
behind a portable function, compiled only on its platform; callers never see an #ifdef or an OS type.

Checked on the ADDED text of a Write, Edit or MultiEdit to a first-party C++ file under sources/ that
is not a platform file (a `platform` folder, or a file whose name has a `platform` word: bot_platform.cpp,
platform_headers.h). Comments and string literals are blanked first; a token already in the replaced
text does not count. Kinds: include (OS header), winapi (Win32 call), wintype (Win32 type), msvc
(MSVC-only keyword), posix (POSIX-only call), ifdef (a platform macro in #if/#ifdef/#elif).
Not checkable: that a new platform file is compiled only on its platform, that the portable function
exists, and a Win32 name this list does not know.

classify() is pure; the live hook and the replay both call it.
"""
import re
from collections import Counter

from hooklib import cpp_text

RULE_ID = "O1"
PREFIX = "sources/"
EXTS = (".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hxx", ".inl", ".ipp")
# Third-party trees inside sources/ (anchored prefixes, lowercase) and any `vendor` folder.
THIRD_PARTY = ("sources/dependencies/sfml/", "sources/dependencies/sqlite/", "sources/dependencies/freetype/",
               "sources/dependencies/server/libs/", "sources/dependencies/server/includes/",
               "sources/dependencies/client/includes/", "sources/dependencies/shared/asio/",
               "sources/dependencies/shared/json.hpp", "sources/dependencies/sqlite3.h",
               "sources/dependencies/sqlite3ext.h")
_PLATFORM_NAME = re.compile(r"(^|_)platform(_|$)")

WIN_HEADERS = {"windows.h", "winsock2.h", "ws2tcpip.h", "winsock.h", "mmsystem.h", "shellapi.h", "shlobj.h",
               "direct.h", "io.h", "process.h", "conio.h", "tlhelp32.h", "psapi.h", "commdlg.h", "wininet.h",
               "winuser.h", "wingdi.h", "winbase.h", "windowsx.h", "dbghelp.h", "versionhelpers.h", "objbase.h",
               "mmreg.h", "dsound.h", "dinput.h", "d3d9.h", "ole2.h", "comdef.h", "intrin.h"}
POSIX_HEADERS = {"unistd.h", "dirent.h", "pthread.h", "dlfcn.h", "poll.h", "termios.h", "fcntl.h", "semaphore.h",
                 "ifaddrs.h", "netdb.h", "syslog.h", "libgen.h", "pwd.h", "grp.h"}
POSIX_HEADER_PREFIXES = ("sys/", "arpa/", "netinet/", "linux/")

WINAPI = """DeleteFile DeleteFileA DeleteFileW CreateFile CreateFileA CreateFileW CopyFile CopyFileA CopyFileW
MoveFile MoveFileA MoveFileW MoveFileEx CreateDirectory CreateDirectoryA CreateDirectoryW RemoveDirectory
GetFileAttributes GetFileAttributesA GetFileAttributesW SetFileAttributes GetFileSize GetFileSizeEx FindFirstFile
FindFirstFileA FindFirstFileW FindNextFile FindNextFileA FindNextFileW FindClose GetCurrentDirectory
SetCurrentDirectory GetModuleFileName GetModuleFileNameA GetModuleFileNameW GetModuleHandle GetModuleHandleA
GetModuleHandleW GetTempPath GetTempPathA GetTempPathW GetTempFileName GetEnvironmentVariable
SetEnvironmentVariable ExpandEnvironmentStrings GetCursorPos SetCursorPos ClientToScreen ScreenToClient
GetClientRect GetWindowRect SetWindowPos ShowWindow MoveWindow SetWindowText SetWindowTextA SetWindowTextW
GetForegroundWindow SetForegroundWindow GetActiveWindow FindWindow FindWindowA FindWindowW GetDesktopWindow
GetSystemMetrics GetAsyncKeyState GetKeyState GetKeyboardState MapVirtualKey SetCapture ReleaseCapture ShowCursor
GetDC ReleaseDC CreateCompatibleDC BitBlt StretchBlt MessageBox MessageBoxA MessageBoxW MessageBeep
ShellExecute ShellExecuteA ShellExecuteW ShellExecuteEx SHGetFolderPath SHGetKnownFolderPath
Sleep SleepEx GetTickCount GetTickCount64 timeGetTime timeBeginPeriod timeEndPeriod QueryPerformanceCounter
QueryPerformanceFrequency GetSystemTime GetLocalTime GetSystemTimeAsFileTime SystemTimeToFileTime
FileTimeToSystemTime GetSystemInfo GlobalMemoryStatusEx GetLastError SetLastError FormatMessage FormatMessageA
FormatMessageW CloseHandle DuplicateHandle CreateThread CreateRemoteThread ExitThread TerminateThread
GetCurrentThread GetCurrentThreadId GetCurrentProcess GetCurrentProcessId OpenProcess TerminateProcess
GetExitCodeProcess CreateProcess CreateProcessA CreateProcessW SetThreadPriority SetPriorityClass
SetThreadAffinityMask SwitchToThread CreateMutex CreateMutexA CreateMutexW CreateEvent CreateEventA CreateEventW
SetEvent ResetEvent WaitForSingleObject WaitForMultipleObjects CreateSemaphore CreateWaitableTimer
CreateWaitableTimerEx SetWaitableTimer SetWaitableTimerEx InitializeCriticalSection EnterCriticalSection
LeaveCriticalSection DeleteCriticalSection LoadLibrary LoadLibraryA LoadLibraryW GetProcAddress FreeLibrary
OutputDebugString OutputDebugStringA OutputDebugStringW IsDebuggerPresent DebugBreak
RegOpenKey RegOpenKeyEx RegCreateKey RegCreateKeyEx RegQueryValueEx RegSetValueEx RegCloseKey RegDeleteKey
WSAStartup WSACleanup WSAGetLastError closesocket ioctlsocket SetConsoleCtrlHandler SetConsoleTitle
SetConsoleTextAttribute GetStdHandle SetConsoleMode GetConsoleMode AllocConsole FreeConsole
wsprintf wsprintfA wsprintfW lstrcpy lstrcpyA lstrcpyW lstrcat lstrlen ZeroMemory CopyMemory MoveMemory FillMemory
SecureZeroMemory MultiByteToWideChar WideCharToMultiByte GetUserName GetComputerName GetVersionEx
VirtualAlloc VirtualFree VirtualProtect HeapAlloc HeapFree GetProcessHeap SendMessage SendMessageA SendMessageW
PostMessage PostMessageA PostMessageW PeekMessage GetMessage DispatchMessage TranslateMessage DefWindowProc
RegisterClass RegisterClassEx CreateWindow CreateWindowEx DestroyWindow PostQuitMessage SetTimer KillTimer
LoadIcon LoadCursor LoadImage SetCursor GetOpenFileName GetSaveFileName""".split()
WINTYPES = """POINT HWND HINSTANCE HMODULE HANDLE HDC HICON HKEY HBITMAP HBRUSH HCURSOR HMENU HRGN HFONT HGLOBAL
LPARAM WPARAM LRESULT LPCSTR LPSTR LPCWSTR LPWSTR LPVOID LPCVOID LPDWORD DWORD DWORD_PTR LONGLONG ULONGLONG
OVERLAPPED SYSTEMTIME FILETIME LARGE_INTEGER CRITICAL_SECTION WIN32_FIND_DATA WIN32_FIND_DATAA WIN32_FIND_DATAW
WSADATA SOCKET MSG WNDCLASS WNDCLASSEX PROCESS_INFORMATION STARTUPINFO SECURITY_ATTRIBUTES""".split()
MSVC = "__int64 __fastcall __stdcall __cdecl __declspec _TRUNCATE __forceinline __assume _MSC_VER".split()
POSIX_CALLS = """fork vfork execv execve execvp execl execlp mmap munmap mprotect dlopen dlsym dlclose usleep nanosleep
clock_nanosleep clock_gettime getpid getppid gettid kill waitpid pipe dup dup2 fcntl ioctl chmod fchmod chown mkfifo
opendir readdir closedir realpath getcwd chdir gethostname getenv_r sched_setaffinity sched_yield setsid daemon
pthread_create pthread_join pthread_mutex_lock pthread_setname_np pthread_setaffinity_np epoll_create epoll_wait
inet_pton inet_ntop setsockopt getsockopt""".split()
PLATFORM_MACROS = ("_WIN32", "_WIN64", "WIN32", "__linux__", "__unix__", "__APPLE__", "__MINGW32__", "__MINGW64__",
                   "__CYGWIN__", "__FreeBSD__", "_POSIX_VERSION")

_NAMES = "|".join(sorted(set(WINAPI), key=len, reverse=True))
_CALL = re.compile(r"(?:(?<![\w.>:])|(?<![\w.>])::\s*)(?P<n>%s)\b\s*\(" % _NAMES)
_PCALL = re.compile(r"(?:(?<![\w.>:])|(?<![\w.>])::\s*)(?P<n>%s)\b\s*\(" % "|".join(sorted(set(POSIX_CALLS), key=len, reverse=True)))
_TYPE = re.compile(r"(?<![\w.>:])(?:::\s*)?\b(?P<n>%s)\b(?!\s*[:(])" % "|".join(sorted(set(WINTYPES), key=len, reverse=True)))
_MSVC = re.compile(r"(?<![\w])(?P<n>%s)\b" % "|".join(MSVC))
_INC = re.compile(r"^[ \t]*#[ \t]*include[ \t]*[<\"](?P<p>[^>\"\n]*)[>\"]", re.M)
_COND = re.compile(r"^[ \t]*#[ \t]*(?:if|ifdef|ifndef|elif)\b(?P<c>[^\n]*(?:\\\n[^\n]*)*)", re.M)
_MACRO = re.compile(r"(?<![\w])(?P<n>%s)(?![\w])" % "|".join(re.escape(m) for m in PLATFORM_MACROS))

MSG = ("O1: %s adds OS-specific code outside a platform file (%s). d-194: keep Windows and Linux at "
       "parity. An OS call (Windows API, POSIX-only call, OS header, platform #if) lives only in a small "
       "platform file behind a portable function, with an equivalent implementation for each platform; "
       "the caller sees no #ifdef and no OS type. Put the call in a *_platform.* file (or a platform/ "
       "folder), declare a portable function, and call that. See language-use.md section 13.")
MSG_PARITY = ("O1: %s adds a Windows-only branch with no counterpart (%s). d-194: keep Windows and Linux at "
              "parity; every platform-file branch under a Windows check needs an #else (or #elif) with the "
              "Linux/POSIX or standard C++ version doing the same job, so Windows cannot drift from the "
              "Linux port. See language-use.md section 13.")

_IF_WIN_POS = re.compile(r"^(?:ifdef\s+(?:_WIN32|_WIN64|WIN32)\b|if\s+(?:defined\s*\(?\s*(?:_WIN32|_WIN64|WIN32)\s*\)?|\(?\s*(?:_WIN32|_WIN64)\s*\)?)\s*$)")
_DIRECTIVE = re.compile(r"^[ \t]*#[ \t]*(?P<d>if|ifdef|ifndef|elif|else|endif)\b(?P<c>[^\n]*)", re.M)


def parity_tokens(text):
    """[('win_only', cond)] for each balanced `#ifdef _WIN32`-style block in `text` that has no #else
    or #elif at its level. A fragment whose block is not closed inside it is not judged."""
    if not text or len(text) > 400000:
        return []
    code = cpp_text.code_only(text)
    stack, out = [], []
    for m in _DIRECTIVE.finditer(code):
        d, c = m.group("d"), m.group("c").strip()
        if d in ("if", "ifdef", "ifndef"):
            win = bool(_IF_WIN_POS.match((d + " " + c).strip()))
            stack.append([win, False, (d + " " + c).strip()])
        elif d in ("elif", "else"):
            if stack:
                stack[-1][1] = True
        elif stack:
            win, has_else, cond = stack.pop()
            if win and not has_else:
                out.append(("win_only", cond[:40]))
    return out


def is_platform_file(rel):
    """True for a file in a `platform` folder or whose name has a `platform` word."""
    parts = rel.lower().split("/")
    stem = parts[-1].rsplit(".", 1)[0]
    return "platform" in parts[:-1] or bool(_PLATFORM_NAME.search(stem))


def applies(rel):
    """True for a first-party C++ file under sources/ (platform files included: they get the parity
    check, other files the OS-call check)."""
    if not rel:
        return False
    r = rel.replace("\\", "/").lower()
    if not (r.startswith(PREFIX) and r.endswith(EXTS)):
        return False
    return not ("/vendor/" in r or any(r.startswith(t) for t in THIRD_PARTY))


def tokens(text):
    """OS-specific tokens in `text` as [(kind, token)], comments and strings ignored."""
    if not text or len(text) > 400000:
        return []
    out = []
    for m in _INC.finditer(text):
        p = m.group("p").strip().lower().replace("\\", "/")
        if p in WIN_HEADERS or p in POSIX_HEADERS or p.startswith(POSIX_HEADER_PREFIXES):
            out.append(("include", p))
    code = cpp_text.code_only(text)
    for m in _COND.finditer(code):
        for mm in _MACRO.finditer(m.group("c")):
            out.append(("ifdef", mm.group("n")))
    # Blank preprocessor lines for the rest, so `#include <io.h>` text never matches a name.
    body = re.sub(r"^[ \t]*#[^\n]*(?:\\\n[^\n]*)*", lambda m: re.sub(r"[^\n]", " ", m.group(0)), code, flags=re.M)
    for m in _CALL.finditer(body):
        out.append(("winapi", m.group("n")))
    for m in _TYPE.finditer(body):
        out.append(("wintype", m.group("n")))
    for m in _MSVC.finditer(body):
        out.append(("msvc", m.group("n")))
    for m in _PCALL.finditer(body):
        out.append(("posix", m.group("n")))
    return out


def classify(rel, pairs):
    """The hit for one write, or None. `pairs` is [(new_text, old_text)]. Counts net-new tokens."""
    if not applies(rel):
        return None
    fn = parity_tokens if is_platform_file(rel.replace("\\", "/")) else tokens
    added = Counter()
    for new, old in pairs:
        added.update(Counter(fn(new)) - Counter(fn(old)))
    if not added:
        return None
    kinds = sorted({k for k, _ in added})
    samples = ["%s:%s" % kt for kt in sorted(added)][:4]
    return {"rule": RULE_ID, "path": rel.replace("\\", "/"), "n_added": sum(added.values()),
            "kinds": kinds, "samples": samples}


def message(hit):
    return (MSG_PARITY if hit["kinds"] == ["win_only"] else MSG) % (hit["path"], ", ".join(hit["samples"]))


S = "sources/server/game.cpp"
H = "sources/client/dialog.h"
P = "sources/bot_host/bot_platform.cpp"
# (name, rel, [(new, old)], expected subset of the hit or None)
SELF_TEST = [
    ("windows.h include fires", S, [("#include <windows.h>\n", "")], {"kinds": ["include"]}),
    ("Windows.h mixed case fires", S, [('#include <Windows.h>\n', "")], {"kinds": ["include"]}),
    ("winsock2 fires", S, [("#include <winsock2.h>\n", "")], {"kinds": ["include"]}),
    ("posix header fires", S, [("#include <unistd.h>\n", "")], {"kinds": ["include"]}),
    ("sys header fires", S, [("#include <sys/stat.h>\n", "")], {"kinds": ["include"]}),
    ("DeleteFile fires", S, [("DeleteFile(path.c_str());\n", "")], {"kinds": ["winapi"]}),
    ("global-scope call fires", S, [("::Sleep(10);\n", "")], {"kinds": ["winapi"]}),
    ("spaced call fires", S, [("GetCursorPos (&p);\n", "")], {"kinds": ["winapi"]}),
    ("wsprintf fires", S, [("wsprintf(buf, fmt, a);\n", "")], {"kinds": ["winapi"]}),
    ("timeBeginPeriod fires", S, [("timeBeginPeriod(1);\n", "")], {"kinds": ["winapi"]}),
    ("QueryPerformanceCounter fires", S, [("QueryPerformanceCounter(&t);\n", "")], {"kinds": ["winapi"]}),
    ("POINT type fires", H, [("POINT m_pt;\n", "")], {"kinds": ["wintype"]}),
    ("HWND type fires", H, [("HWND m_wnd = nullptr;\n", "")], {"kinds": ["wintype"]}),
    ("DWORD type fires", S, [("DWORD t = 0;\n", "")], {"kinds": ["wintype"]}),
    ("__int64 fires", S, [("__int64 n = 0;\n", "")], {"kinds": ["msvc"]}),
    ("__fastcall fires", S, [("void __fastcall f();\n", "")], {"kinds": ["msvc"]}),
    ("_TRUNCATE fires", S, [("strncpy_s(a, b, c, _TRUNCATE);\n", "")], {"kinds": ["msvc"]}),
    ("usleep fires", S, [("usleep(1000);\n", "")], {"kinds": ["posix"]}),
    ("clock_nanosleep fires", S, [("clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, nullptr);\n", "")],
     {"kinds": ["posix"]}),
    ("ifdef _WIN32 fires", S, [("#ifdef _WIN32\nx();\n#endif\n", "")], {"kinds": ["ifdef"]}),
    ("if defined fires", S, [("#if defined(_WIN32) || defined(__linux__)\n#endif\n", "")], {"kinds": ["ifdef"]}),
    ("ifndef fires", S, [("#ifndef _WIN32\n#endif\n", "")], {"kinds": ["ifdef"]}),
    ("elif macro fires", S, [("#if A\n#elif __APPLE__\n#endif\n", "")], {"kinds": ["ifdef"]}),
    ("header file fires", H, [("void f() { Sleep(5); }\n", "")], {"kinds": ["winapi"]}),
    ("backslash path fires", "sources\\server\\game.cpp", [("Sleep(5);\n", "")],
     {"path": "sources/server/game.cpp"}),
    ("two kinds counted", S, [("#include <windows.h>\nSleep(1);\nSleep(2);\n", "")],
     {"n_added": 3, "kinds": ["include", "winapi"]}),
    ("new call beside an old one fires", S, [("Sleep(1);\nSleep(2);\n", "Sleep(1);\n")], {"n_added": 1}),
    ("code after a comment fires", S, [("/* x */ Sleep(1);\n", "")], {"kinds": ["winapi"]}),
    ("MultiEdit style pairs fire", S, [("int a;\n", "int b;\n"), ("Sleep(3);\n", "")], {"kinds": ["winapi"]}),
    ("dependencies/shared covered", "sources/dependencies/shared/net/socket.cpp", [("closesocket(s);\n", "")],
     {"kinds": ["winapi"]}),
    ("sfml_engine covered", "sources/sfml_engine/sfml_window.cpp", [("HWND h;\n", "")], {"kinds": ["wintype"]}),
    # --- must not fire
    ("member Sleep silent", S, [("timer.Sleep(5); p->Sleep(5);\n", "")], None),
    ("std qualified silent", S, [("std::Sleep(5);\n", "")], None),
    ("other namespace silent", S, [("hb::shared::platform::Sleep(5);\n", "")], None),
    ("name without call silent", S, [("int Sleep = 3; bool GetMessage = false;\n", "")], None),
    ("lowercase sleep silent", S, [("std::this_thread::sleep_for(ms); sleep(1);\n", "")], None),
    ("longer identifier silent", S, [("DeleteFiles(a); MySleep(1); GetTickCount_ms(2);\n", "")], None),
    ("POINT as member silent", S, [("m.POINT = 1; a->POINT = 2; x::POINT y;\n", "")], None),
    ("standard include silent", S, [("#include <filesystem>\n#include <chrono>\n#include <cstdint>\n", "")], None),
    ("project include silent", S, [('#include "platform_headers.h"\n#include "bot_platform.h"\n', "")], None),
    ("project net/ include silent", S, [('#include "net/net_constants.h"\n#include <net/x.h>\n', "")], None),
    ("platform_headers include silent", S, [('#include "platform_headers.h"\n', "")], None),
    ("string literal silent", S, [('log("call Sleep(5) and DeleteFile(x)");\n', "")], None),
    ("line comment silent", S, [("// DeleteFile(x) is Windows only\n", "")], None),
    ("block comment silent", S, [("/* #include <windows.h>\n POINT p; */\n", "")], None),
    ("raw string silent", S, [('auto s = R"(#include <windows.h>\nSleep(1);)";\n', "")], None),
    ("commented include silent", S, [("// #include <windows.h>\n", "")], None),
    ("commented ifdef silent", S, [("// #ifdef _WIN32\n", "")], None),
    ("ifdef other macro silent", S, [("#ifdef HB_TESTING\n#endif\n#ifndef WIN32_LEAN_AND_MEAN\n#endif\n", "")], None),
    ("macro outside conditional silent", S, [("int _WIN32_count = 0;\n", "")], None),
    ("old violation untouched silent", S, [("Sleep(1);\nint y = 2;\n", "Sleep(1);\nint y = 1;\n")], None),
    ("removing a violation silent", S, [("int y = 2;\n", "Sleep(1);\n")], None),
    ("platform file OS calls silent", "sources/bot_host/bot_platform.cpp", [("#include <windows.h>\nSleep(1);\n", "")], None),
    ("platform folder silent", "sources/server/platform/precise_sleep.cpp", [("timeBeginPeriod(1);\n", "")], None),
    ("updater_platform silent", "sources/auto_updater/updater_platform.h", [("#include <windows.h>\n", "")], None),
    # --- parity (platform files)
    ("win-only block in platform file fires", P, [("#ifdef _WIN32\nSleep(1);\n#endif\n", "")], {"kinds": ["win_only"]}),
    ("win-only if defined fires", P, [("#if defined(_WIN32)\nx();\n#endif\n", "")], {"kinds": ["win_only"]}),
    ("win-only in platform_headers fires", "sources/dependencies/shared/platform_headers.h",
     [("#ifdef _WIN32\nPOINT p;\n#endif\n", "")], {"kinds": ["win_only"]}),
    ("win-only in platform folder fires", "sources/server/platform/sleep.cpp",
     [("#if _WIN32\ny();\n#endif\n", "")], {"kinds": ["win_only"]}),
    ("inner win-only block inside an else-ed block fires", P,
     [("#ifdef _WIN32\n#ifdef _WIN64\na();\n#endif\nb();\n#else\nc();\n#endif\n", "")], {"n_added": 1}),
    ("win block with else silent", P, [("#ifdef _WIN32\nSleep(1);\n#else\nusleep(1);\n#endif\n", "")], None),
    ("win block with elif silent", P, [("#ifdef _WIN32\na();\n#elif defined(__linux__)\nb();\n#endif\n", "")], None),
    ("ifndef win block silent", P, [("#ifndef _WIN32\nusleep(1);\n#endif\n", "")], None),
    ("unclosed fragment silent", P, [("#ifdef _WIN32\nSleep(1);\n", "")], None),
    ("old win-only untouched silent", P, [("#ifdef _WIN32\na();\n#endif\nint y = 2;\n", "#ifdef _WIN32\na();\n#endif\nint y = 1;\n")], None),
    ("commented win-only silent", P, [("// #ifdef _WIN32\n// #endif\n", "")], None),
    ("non-windows conditional silent", P, [("#ifdef HB_X\na();\n#endif\n", "")], None),
    ("OS calls in platform file never fire", P, [("#include <windows.h>\nHWND h; DeleteFile(a); usleep(1);\n", "")], None),
    ("parity not judged outside platform files", S, [("#ifdef _WIN32\na();\n#endif\n", "")], {"kinds": ["ifdef"]}),
    ("platformer is not a platform file", "sources/client/platformer.cpp", [("Sleep(1);\n", "")], {"kinds": ["winapi"]}),
    ("sfml tree not covered", "sources/dependencies/SFML/include/x.h", [("#include <windows.h>\n", "")], None),
    ("sqlite tree not covered", "sources/dependencies/SQLite/sqlite3.c", [("#include <windows.h>\n", "")], None),
    ("vendor not covered", "sources/auto_updater/vendor/httplib.h", [("#include <winsock2.h>\n", "")], None),
    ("miniaudio not covered", "sources/dependencies/client/includes/miniaudio.h", [("#include <windows.h>\n", "")], None),
    ("build file not covered", "sources/client/Client.vcxproj", [("<ClCompile Include=\"Sleep(1)\"/>\n", "")], None),
    ("script not covered", "sources/build_tools/gen_build_id.py", [("import ctypes; ctypes.windll.kernel32.Sleep(1)\n", "")], None),
    ("outside sources not covered", "tools/x/main.cpp", [("Sleep(1);\n", "")], None),
    ("scratch copy not covered", ".claude/scratch/x/sources/server/a.cpp", [("Sleep(1);\n", "")], None),
    ("empty text silent", S, [("", "")], None),
    ("no pairs silent", S, [], None),
]


def run_self_test():
    """[(name, ok, detail)] for every case."""
    out = []
    for name, rel, pairs, want in SELF_TEST:
        hit = classify(rel, pairs)
        if want is None:
            ok = hit is None
        else:
            ok = hit is not None and all(hit.get(k) == v for k, v in want.items())
        if ok and hit is not None:
            message(hit)  # must format without raising
        out.append((name, ok, "" if ok else "got %r" % (hit,)))
    return out
