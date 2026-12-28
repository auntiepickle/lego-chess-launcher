#ifndef _WIN32
#define _GNU_SOURCE
#endif
/* The few things that differ between Linux and Windows. Names are UTF-8. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#define SEP '\\'
typedef HANDLE Child;
static wchar_t *W(const char *s) { static wchar_t b[4][2048]; static int i; i = (i + 1) & 3; if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, b[i], 2048)) b[i][0] = 0; return b[i]; }
static FILE *xopen(const char *p, const char *m) { return _wfopen(W(p), W(m)); }
static int xmkdir(const char *p) { return CreateDirectoryW(W(p), NULL) || GetLastError() == ERROR_ALREADY_EXISTS; }
static int xunlink(const char *p) { return DeleteFileW(W(p)); }
static int xrename(const char *a, const char *b) { return MoveFileExW(W(a), W(b), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); }
static int xsync(FILE *f) { return !fflush(f) && FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(f))); }
static int xtrunc(FILE *f, uint64_t n) { fflush(f); return !_chsize_s(_fileno(f), (long long)n); }
#define fseeko _fseeki64
#define ftello _ftelli64
static double freespace(const char *p) { ULARGE_INTEGER a; return GetDiskFreeSpaceExW(W(p), &a, NULL, NULL) ? (double)a.QuadPart : 1e18; }
static double seconds(void) { return GetTickCount64() / 1000.; }
static void nap(void) { Sleep(300); }
static int listdir(const char *p, void (*f)(void *, const char *name, int isdir), void *u) {
    char q[2048]; WIN32_FIND_DATAW d; HANDLE h; snprintf(q, sizeof q, "%s\\*", p);
    if ((h = FindFirstFileW(W(q), &d)) == INVALID_HANDLE_VALUE) return 0;
    do { char n[1024]; WideCharToMultiByte(CP_UTF8, 0, d.cFileName, -1, n, sizeof n, NULL, NULL);
        /* links (the saved games) are not followed */
        if (strcmp(n, ".") && strcmp(n, "..") && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) f(u, n, !!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
    } while (FindNextFileW(h, &d));
    FindClose(h); return 1;
}
static void be_nice(void) {
    /* Everything started from here ends with this program, even if it is killed. */
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION l; HANDLE j = CreateJobObjectW(NULL, NULL);
    memset(&l, 0, sizeof l); l.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (j && SetInformationJobObject(j, JobObjectExtendedLimitInformation, &l, sizeof l)) AssignProcessToJobObject(j, GetCurrentProcess());
    SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
}
static int lockfile(const char *p) {    /* the system frees it when this program ends, however it ends */
    HANDLE h = CreateFileW(W(p), GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); return h != INVALID_HANDLE_VALUE;
}
static int held(const char *p) {        /* is another one holding it? */
    HANDLE h = CreateFileW(W(p), GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(h); return 0;
}
/* av: program and arguments. out: if not NULL, a pipe with what it prints. */
static int start(char **av, const char *cwd, FILE **out, Child *c) {
    static wchar_t cmd[16384]; wchar_t *q = cmd; int i; STARTUPINFOW s = { sizeof s }; PROCESS_INFORMATION p; HANDLE r = NULL, w = NULL, nul; SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    for (i = 0; av[i]; i++) q += swprintf(q, 2048, L"%ls\"%ls\"", i ? L" " : L"", W(av[i]));
    nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, 3, &sa, OPEN_EXISTING, 0, NULL);
    s.dwFlags = STARTF_USESTDHANDLES; s.hStdInput = nul; s.hStdOutput = s.hStdError = nul;
    if (out) { if (!CreatePipe(&r, &w, &sa, 1 << 20)) return 0; SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0); s.hStdOutput = w; }
    i = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS, NULL, cwd ? W(cwd) : NULL, &s, &p);
    CloseHandle(nul); if (w) CloseHandle(w);
    if (!i) { if (r) CloseHandle(r); return 0; }
    CloseHandle(p.hThread); *c = p.hProcess;
    if (out) *out = _fdopen(_open_osfhandle((intptr_t)r, _O_RDONLY | _O_BINARY), "rb");
    return 1;
}
static int finished(Child c, int wait, int *code) { DWORD x; if (WaitForSingleObject(c, wait ? INFINITE : 0) != WAIT_OBJECT_0) return 0; GetExitCodeProcess(c, &x); CloseHandle(c); *code = (int)x; return 1; }
static void kill_child(Child c) { int x; TerminateProcess(c, 1); finished(c, 1, &x); }
static void *lib(const char *n) { return (void *)LoadLibraryA(n); }
static void *sym(void *l, const char *n) { return (void *)GetProcAddress((HMODULE)l, n); }
#define VULKAN "vulkan-1.dll"
#define VKCALL __stdcall
#else
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>
#define SEP '/'
typedef pid_t Child;
static FILE *xopen(const char *p, const char *m) { char q[8]; snprintf(q, sizeof q, "%se", m); return fopen(p, q); }
static int xmkdir(const char *p) { return !mkdir(p, 0755) || errno == EEXIST; }
static int xunlink(const char *p) { return !unlink(p); }
static int xrename(const char *a, const char *b) {
    char d[2048]; int f; char *s; if (rename(a, b)) return 0;
    snprintf(d, sizeof d, "%s", b); if ((s = strrchr(d, '/'))) { *s = 0; if ((f = open(d, O_RDONLY | O_CLOEXEC)) >= 0) { fsync(f); close(f); } } return 1;
}
static int xsync(FILE *f) { return !fflush(f) && !fsync(fileno(f)); }
static int xtrunc(FILE *f, uint64_t n) { fflush(f); return !ftruncate(fileno(f), (off_t)n); }
static double freespace(const char *p) { struct statvfs s; return statvfs(p, &s) ? 1e18 : (double)s.f_bavail * s.f_frsize; }
static double seconds(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void nap(void) { usleep(300000); }
static int listdir(const char *p, void (*f)(void *, const char *name, int isdir), void *u) {
    DIR *d = opendir(p); struct dirent *e; if (!d) return 0;
    while ((e = readdir(d))) { char q[4096]; struct stat s;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(q, sizeof q, "%s/%s", p, e->d_name);
        if (!lstat(q, &s) && (S_ISDIR(s.st_mode) || S_ISREG(s.st_mode))) f(u, e->d_name, S_ISDIR(s.st_mode)); }
    closedir(d); return 1;
}
static void be_nice(void) { setpriority(PRIO_PROCESS, 0, 19); }
static int lockfile(const char *p) { int f = open(p, O_CREAT | O_RDWR | O_CLOEXEC, 0644); return f >= 0 && !flock(f, LOCK_EX | LOCK_NB); }
static int held(const char *p) { int f = open(p, O_RDWR | O_CLOEXEC), r; if (f < 0) return 0; r = flock(f, LOCK_EX | LOCK_NB); close(f); return !!r; }
static int start(char **av, const char *cwd, FILE **out, Child *c) {
    int p[2] = { -1, -1 }, n; pid_t me = getpid(); if (out && pipe2(p, O_CLOEXEC)) return 0;
    fflush(NULL);
    if ((*c = fork()) < 0) return 0;
    if (!*c) {
        prctl(PR_SET_PDEATHSIG, SIGKILL); if (getppid() != me) _exit(127);
        n = open("/dev/null", O_RDWR); dup2(n, 0); dup2(out ? p[1] : n, 1); dup2(n, 2);
        if (cwd && chdir(cwd)) _exit(127);
        execvp(av[0], av); _exit(127);
    }
    if (out) { close(p[1]); *out = fdopen(p[0], "rb"); }
    return 1;
}
static int finished(Child c, int wait, int *code) { int s; if (waitpid(c, &s, wait ? 0 : WNOHANG) != c) return 0; *code = WIFEXITED(s) ? WEXITSTATUS(s) : 128; return 1; }
static void kill_child(Child c) { int x; kill(c, SIGKILL); finished(c, 1, &x); }
static void *lib(const char *n) { return dlopen(n, RTLD_NOW); }
static void *sym(void *l, const char *n) { return dlsym(l, n); }
#define VULKAN "libvulkan.so.1"
#define VKCALL
#endif
