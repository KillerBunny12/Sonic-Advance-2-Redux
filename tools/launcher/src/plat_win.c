// Windows-specific helpers for the launcher.
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <commdlg.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

static void w(const char *s, wchar_t *out, int cap) { MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap); }
static void u(const wchar_t *s, char *out, int cap) { WideCharToMultiByte(CP_UTF8, 0, s, -1, out, cap, NULL, NULL); }

void plat_exe_path(char *out, int cap)
{
    wchar_t p[MAX_PATH * 2];
    GetModuleFileNameW(NULL, p, MAX_PATH * 2);
    u(p, out, cap);
}

void plat_exe_dir(char *out, int cap)
{
    plat_exe_path(out, cap);
    char *s = strrchr(out, '\\');
    if (s) *s = 0;
}

int plat_exists(const char *path)
{
    wchar_t p[1024];
    w(path, p, 1024);
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

int plat_is_dir(const char *path)
{
    wchar_t p[1024];
    w(path, p, 1024);
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int plat_copy(const char *src, const char *dst)
{
    wchar_t a[1024], b[1024];
    w(src, a, 1024);
    w(dst, b, 1024);
    return CopyFileW(a, b, FALSE) ? 0 : -1;
}

int plat_move(const char *src, const char *dst)
{
    wchar_t a[1024], b[1024];
    w(src, a, 1024);
    w(dst, b, 1024);
    return MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) ? 0 : -1;
}

int plat_delete(const char *path)
{
    wchar_t p[1024];
    w(path, p, 1024);
    SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
    return DeleteFileW(p) ? 0 : -1;
}

static int rmtree_w(const wchar_t *dir)
{
    wchar_t pat[1100];
    _snwprintf(pat, 1100, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    int fails = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            wchar_t full[1100];
            _snwprintf(full, 1100, L"%ls\\%ls", dir, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                fails += rmtree_w(full);
            } else {
                SetFileAttributesW(full, FILE_ATTRIBUTE_NORMAL);
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    if (!RemoveDirectoryW(full)) fails++;
                } else if (!DeleteFileW(full))
                    fails++;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!RemoveDirectoryW(dir)) fails++;
    return fails;
}

static int rm_ext_w(const wchar_t *dir, const wchar_t *const *ext, int next)
{
    wchar_t pat[1100];
    _snwprintf(pat, 1100, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    int n = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t full[1100];
        _snwprintf(full, 1100, L"%ls\\%ls", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) n += rm_ext_w(full, ext, next);
            continue;
        }
        const wchar_t *dot = wcsrchr(fd.cFileName, L'.');
        for (int i = 0; dot && i < next; i++)
            if (!_wcsicmp(dot, ext[i])) {
                SetFileAttributesW(full, FILE_ATTRIBUTE_NORMAL);
                if (DeleteFileW(full)) n++;
                break;
            }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

int plat_delete_build_leftovers(const char *dir)
{
    static const wchar_t *const ext[] = { L".i", L".s" };
    wchar_t p[1024];
    w(dir, p, 1024);
    return rm_ext_w(p, ext, 2);
}

int plat_rmtree(const char *path)
{
    wchar_t p[1024];
    w(path, p, 1024);
    if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return 0;
    return rmtree_w(p) ? -1 : 0;
}

long long plat_free_space(const char *path)
{
    wchar_t p[1024];
    w(path, p, 1024);
    // walk up to an existing folder
    for (;;) {
        ULARGE_INTEGER fb;
        if (GetDiskFreeSpaceExW(p, &fb, NULL, NULL)) return (long long)fb.QuadPart;
        wchar_t *s = wcsrchr(p, L'\\');
        if (!s || s == p + 2) {
            if (s) s[1] = 0;
            ULARGE_INTEGER fb2;
            if (GetDiskFreeSpaceExW(p, &fb2, NULL, NULL)) return (long long)fb2.QuadPart;
            return -1;
        }
        *s = 0;
    }
}

int plat_writable(const char *dir)
{
    wchar_t p[1024];
    w(dir, p, 1024);
    // find the deepest existing parent and try to create a temp folder there
    wchar_t probe[1024];
    wcscpy(probe, p);
    while (GetFileAttributesW(probe) == INVALID_FILE_ATTRIBUTES) {
        wchar_t *s = wcsrchr(probe, L'\\');
        if (!s) return 0;
        *s = 0;
        if (wcslen(probe) == 2) wcscat(probe, L"\\");
    }
    wchar_t test[1100];
    _snwprintf(test, 1100, L"%ls\\~redux_write_test_%lu", probe, GetCurrentProcessId());
    if (!CreateDirectoryW(test, NULL)) return 0;
    RemoveDirectoryW(test);
    return 1;
}

long long plat_mtime(const char *path)
{
    wchar_t p[1024];
    w(path, p, 1024);
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &d)) return 0;
    return ((long long)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime;
}

int plat_cpu_count(void)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 2;
}

int plat_open_file(const char *title, char *out, int cap)
{
    wchar_t file[1024] = L"", t[256];
    w(title, t, 256);
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"GBA ROM (*.gba)\0*.gba\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = 1024;
    ofn.lpstrTitle = t;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return 0;
    u(file, out, cap);
    return 1;
}

int plat_pick_folder(const char *title, char *out, int cap)
{
    // Modern Explorer-style folder picker (IFileOpenDialog in folder mode)
    wchar_t t[256];
    w(title, t, 256);
    HRESULT hrc = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IFileOpenDialog *dlg = NULL;
    int ok = 0;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dlg))) {
        DWORD opts = 0;
        IFileOpenDialog_GetOptions(dlg, &opts);
        IFileOpenDialog_SetOptions(dlg, opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        IFileOpenDialog_SetTitle(dlg, t);
        IFileOpenDialog_SetOkButtonLabel(dlg, L"Install here");
        // start in the folder that is currently chosen (or the closest one that exists)
        if (out[0]) {
            wchar_t start[1024];
            w(out, start, 1024);
            while (GetFileAttributesW(start) == INVALID_FILE_ATTRIBUTES) {
                wchar_t *sl = wcsrchr(start, L'\\');
                if (!sl) break;
                *sl = 0;
                if (wcslen(start) == 2) wcscat(start, L"\\");
            }
            IShellItem *si = NULL;
            if (SUCCEEDED(SHCreateItemFromParsingName(start, NULL, &IID_IShellItem, (void **)&si))) {
                IFileOpenDialog_SetFolder(dlg, si);
                IShellItem_Release(si);
            }
        }
        if (SUCCEEDED(IFileOpenDialog_Show(dlg, NULL))) {
            IShellItem *res = NULL;
            if (SUCCEEDED(IFileOpenDialog_GetResult(dlg, &res))) {
                PWSTR path = NULL;
                if (SUCCEEDED(IShellItem_GetDisplayName(res, SIGDN_FILESYSPATH, &path))) {
                    u(path, out, cap);
                    CoTaskMemFree(path);
                    ok = 1;
                }
                IShellItem_Release(res);
            }
        }
        IFileOpenDialog_Release(dlg);
    }
    if (SUCCEEDED(hrc)) CoUninitialize();
    return ok;
}

void plat_open_url(const char *url)
{
    wchar_t p[1024];
    w(url, p, 1024);
    ShellExecuteW(NULL, L"open", p, NULL, NULL, SW_SHOWNORMAL);
}

void plat_open_folder(const char *path)
{
    wchar_t p[1024];
    w(path, p, 1024);
    ShellExecuteW(NULL, L"explore", p, NULL, NULL, SW_SHOWNORMAL);
}

int plat_run_hidden(const char *cmdline, const char *cwd, const char *path_prepend, plat_line_fn cb, void *ud,
                    volatile int *cancel)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    // environment: PATH with the toolchain first
    wchar_t *env = NULL;
    static wchar_t old[16384];
    int restore = 0;
    if (path_prepend) {
        wchar_t pre[2048];
        w(path_prepend, pre, 2048);
        DWORD n = GetEnvironmentVariableW(L"PATH", old, 16384);
        if (n == 0 || n >= 16384) old[0] = 0;
        size_t need = wcslen(pre) + wcslen(old) + 2;
        wchar_t *np = malloc(need * sizeof(wchar_t));
        _snwprintf(np, need, L"%ls;%ls", pre, old);
        SetEnvironmentVariableW(L"PATH", np);
        free(np);
        restore = 1;
    }

    wchar_t cmd[8192], dir[1024];
    w(cmdline, cmd, 8192);
    if (cwd) w(cwd, dir, 1024);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, env, cwd ? dir : NULL, &si, &pi);
    CloseHandle(wr);
    if (restore) SetEnvironmentVariableW(L"PATH", old);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    char buf[4096], line[4096];
    int ll = 0;
    DWORD got;
    int stop = 0;
    while (ReadFile(rd, buf, sizeof(buf), &got, NULL) && got > 0) {
        for (DWORD i = 0; i < got; i++) {
            char c = buf[i];
            if (c == '\r') continue;
            if (c == '\n' || ll == (int)sizeof(line) - 1) {
                line[ll] = 0;
                if (cb && !stop) stop = cb(line, ud);
                ll = 0;
                if (c == '\n') continue;
            }
            line[ll++] = c;
        }
        if ((cancel && *cancel) || stop) {
            // kill the whole tree (make spawns children)
            char k[64];
            snprintf(k, sizeof(k), "taskkill /F /T /PID %lu", pi.dwProcessId);
            plat_run_hidden(k, NULL, NULL, NULL, NULL, NULL);
            break;
        }
    }
    if (ll && cb) {
        line[ll] = 0;
        cb(line, ud);
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

void *plat_spawn(const char *exe, const char *cwd)
{
    wchar_t cmd[1100], dir[1024], e[1024];
    w(exe, e, 1024);
    _snwprintf(cmd, 1100, L"\"%ls\"", e);
    w(cwd, dir, 1024);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(e, cmd, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) return NULL;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

int plat_wait(void *h, int ms) { return WaitForSingleObject((HANDLE)h, (DWORD)ms) == WAIT_OBJECT_0; }
void plat_close(void *h) { CloseHandle((HANDLE)h); }

void plat_self_delete(const char *exe, const char *dir_if_empty)
{
    // A running exe can't delete itself: a copy in the temp folder waits for this process to end,
    // then deletes the exe and the install folder if it ended up empty.
    wchar_t tmp[MAX_PATH], copy[MAX_PATH + 64], e[1024], d[1024], cmd[3072];
    w(exe, e, 1024);
    w(dir_if_empty, d, 1024);
    if (!GetTempPathW(MAX_PATH, tmp)) return;
    _snwprintf(copy, MAX_PATH + 64, L"%lsRedux Launcher uninstall.exe", tmp);
    if (!CopyFileW(e, copy, FALSE)) return;
    _snwprintf(cmd, 3072, L"\"%ls\" --finish-uninstall %lu \"%ls\" \"%ls\"", copy, GetCurrentProcessId(), e, d);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (CreateProcessW(copy, cmd, NULL, NULL, FALSE, 0, NULL, tmp, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

int plat_finish_uninstall(const char *pid, const char *exe, const char *dir)
{
    wchar_t e[1024], d[1024], sub[1100];
    w(exe, e, 1024);
    w(dir, d, 1024);
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)strtoul(pid, NULL, 10));
    if (h) {
        WaitForSingleObject(h, 30000);
        CloseHandle(h);
    }
    for (int i = 0; i < 50 && GetFileAttributesW(e) != INVALID_FILE_ATTRIBUTES; i++) {
        if (DeleteFileW(e)) break;
        Sleep(100);
    }
    _snwprintf(sub, 1100, L"%ls\\launcher", d);
    RemoveDirectoryW(sub);
    RemoveDirectoryW(d);
    return 0;
}

int plat_rename_self(const char *exe)
{
    char old[1100];
    snprintf(old, sizeof(old), "%s.old", exe);
    wchar_t a[1100], b[1100];
    w(exe, a, 1100);
    w(old, b, 1100);
    DeleteFileW(b);
    return MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
}

void plat_message(const char *title, const char *text)
{
    wchar_t t[256], m[2048];
    w(title, t, 256);
    w(text, m, 2048);
    MessageBoxW(NULL, m, t, MB_OK | MB_ICONWARNING);
}

/* ---------------- WinHTTP download ---------------- */

typedef struct {
    FILE *f;
    char *buf;
    size_t len, cap;
} Sink;

static int net_fetch(const char *url, const wchar_t *headers, Sink *sink, net_progress_fn cb, void *ud, char *err, int errlen)
{
    wchar_t wurl[2048];
    w(url, wurl, 2048);
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[2048];
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) { snprintf(err, errlen, "Bad URL"); return -1; }

    HINTERNET s = WinHttpOpen(L"ReduxLauncher/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"ReduxLauncher/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { snprintf(err, errlen, "No internet (WinHttpOpen %lu)", GetLastError()); return -1; }
    WinHttpSetTimeouts(s, 15000, 15000, 30000, 60000);
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                    : NULL;
    int ret = -1;
    if (!r) { snprintf(err, errlen, "Connection failed (%lu)", GetLastError()); goto done; }
    if (!WinHttpSendRequest(r, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, NULL)) {
        snprintf(err, errlen, "Couldn't connect, check your internet connection (%lu)", GetLastError());
        goto done;
    }
    DWORD status = 0, sz = sizeof(status);
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &sz, NULL);
    if (status == 404) { snprintf(err, errlen, "Not found (404). Is the repository public?"); goto done; }
    if (status == 403) { snprintf(err, errlen, "GitHub refused the request (403), try again later"); goto done; }
    if (status != 200) { snprintf(err, errlen, "Server answered %lu", status); goto done; }
    wchar_t lenbuf[64];
    DWORD lsz = sizeof(lenbuf);
    long long total = -1;
    if (WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, NULL, lenbuf, &lsz, NULL)) total = _wtoi64(lenbuf);
    long long got = 0;
    static char buf[1 << 16];
    for (;;) {
        DWORD n = 0;
        if (!WinHttpReadData(r, buf, sizeof(buf), &n)) { snprintf(err, errlen, "Download interrupted (%lu)", GetLastError()); goto done; }
        if (n == 0) break;
        if (sink->f) {
            if (fwrite(buf, 1, n, sink->f) != n) { snprintf(err, errlen, "Disk full?"); goto done; }
        } else {
            if (sink->len + n + 1 > sink->cap) {
                sink->cap = (sink->len + n + 1) * 2;
                sink->buf = realloc(sink->buf, sink->cap);
            }
            memcpy(sink->buf + sink->len, buf, n);
            sink->len += n;
            sink->buf[sink->len] = 0;
        }
        got += n;
        if (cb && cb(got, total, ud)) { snprintf(err, errlen, "Cancelled"); goto done; }
    }
    if (total >= 0 && got != total) { snprintf(err, errlen, "Download incomplete"); goto done; }
    ret = 0;
done:
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ret;
}

int net_download(const char *url, const char *dest, net_progress_fn cb, void *ud, char *err, int errlen)
{
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.part", dest);
    wchar_t wt[1100];
    w(tmp, wt, 1100);
    Sink sk = { 0 };
    sk.f = _wfopen(wt, L"wb");
    if (!sk.f) { snprintf(err, errlen, "Can't write %s", tmp); return -1; }
    int r = net_fetch(url, NULL, &sk, cb, ud, err, errlen);
    fclose(sk.f);
    if (r == 0 && plat_move(tmp, dest) != 0) { snprintf(err, errlen, "Can't move download into place"); r = -1; }
    if (r != 0) DeleteFileW(wt);
    return r;
}

int net_get(const char *url, int api, char **out, char *err, int errlen)
{
    Sink sk = { 0 };
    int r = net_fetch(url, api ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28" : NULL, &sk,
                      NULL, NULL, err, errlen);
    if (r != 0) { free(sk.buf); *out = NULL; return r; }
    if (!sk.buf) sk.buf = calloc(1, 1);
    *out = sk.buf;
    return 0;
}
