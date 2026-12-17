#include <xtl.h>
#include "xbox_sqlite_vfs.h"
#include <sqlite3.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    sqlite3_file base;
    HANDLE hFile;
    int writable;
    int delete_on_close;
    char path[260];
} XboxSqliteFile;

static int xvfs_close(sqlite3_file* id)
{
    XboxSqliteFile* f = (XboxSqliteFile*)id;
    if (f->hFile && f->hFile != INVALID_HANDLE_VALUE) {
        CloseHandle(f->hFile);
        f->hFile = INVALID_HANDLE_VALUE;
    }
    if (f->delete_on_close && f->path[0]) {
        DeleteFileA(f->path);
        f->path[0] = 0;
    }
    return SQLITE_OK;
}

static int xvfs_read(sqlite3_file* id, void* buf, int amt, sqlite3_int64 offset)
{
    XboxSqliteFile* f = (XboxSqliteFile*)id;
    if (!f->hFile || f->hFile == INVALID_HANDLE_VALUE) return SQLITE_IOERR_READ;
    LONG hi = (LONG)(offset >> 32);
    DWORD pos = SetFilePointer(f->hFile, (LONG)(offset & 0xFFFFFFFF), &hi, FILE_BEGIN);
    if (pos == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) {
        memset(buf, 0, (size_t)amt);
        return SQLITE_IOERR_SHORT_READ;
    }
    DWORD got = 0;
    if (!ReadFile(f->hFile, buf, (DWORD)amt, &got, NULL))
        return SQLITE_IOERR_READ;
    if ((int)got == amt)
        return SQLITE_OK;
    memset((unsigned char*)buf + got, 0, (size_t)amt - (size_t)got);
    return SQLITE_IOERR_SHORT_READ;
}

static int xvfs_write(sqlite3_file* id, const void* buf, int amt, sqlite3_int64 offset)
{
    XboxSqliteFile* f = (XboxSqliteFile*)id;
    if (!f->hFile || f->hFile == INVALID_HANDLE_VALUE) return SQLITE_IOERR_WRITE;
    LONG hi = (LONG)(offset >> 32);
    DWORD pos = SetFilePointer(f->hFile, (LONG)(offset & 0xFFFFFFFF), &hi, FILE_BEGIN);
    if (pos == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR)
        return SQLITE_IOERR_WRITE;
    DWORD put = 0;
    if (!WriteFile(f->hFile, buf, (DWORD)amt, &put, NULL) || (int)put != amt)
        return SQLITE_IOERR_WRITE;
    return SQLITE_OK;
}

static int xvfs_truncate(sqlite3_file* id, sqlite3_int64 size)
{
    XboxSqliteFile* f = (XboxSqliteFile*)id;
    if (!f->hFile || f->hFile == INVALID_HANDLE_VALUE) return SQLITE_IOERR_TRUNCATE;
    LONG hi = (LONG)(size >> 32);
    DWORD pos = SetFilePointer(f->hFile, (LONG)(size & 0xFFFFFFFF), &hi, FILE_BEGIN);
    if (pos == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR)
        return SQLITE_IOERR_TRUNCATE;
    if (!SetEndOfFile(f->hFile))
        return SQLITE_IOERR_TRUNCATE;
    return SQLITE_OK;
}

static int xvfs_sync(sqlite3_file* id, int flags)
{
    (void)flags;
    XboxSqliteFile* f = (XboxSqliteFile*)id;
    if (!f->hFile || f->hFile == INVALID_HANDLE_VALUE)
        return SQLITE_IOERR_FSYNC;
    if (!f->writable)
        return SQLITE_OK;
    return FlushFileBuffers(f->hFile) ? SQLITE_OK : SQLITE_IOERR_FSYNC;
}

static int xvfs_filesize(sqlite3_file* id, sqlite3_int64* out_size)
{
    XboxSqliteFile* f = (XboxSqliteFile*)id;
    if (!f->hFile || f->hFile == INVALID_HANDLE_VALUE) return SQLITE_IOERR_FSTAT;
    DWORD hi = 0;
    DWORD lo = GetFileSize(f->hFile, &hi);
    if (lo == INVALID_FILE_SIZE && GetLastError() != NO_ERROR)
        return SQLITE_IOERR_FSTAT;
    *out_size = ((sqlite3_int64)hi << 32) | (sqlite3_int64)lo;
    return SQLITE_OK;
}

static int xvfs_lock(sqlite3_file* id, int eLock) { (void)id; (void)eLock; return SQLITE_OK; }
static int xvfs_unlock(sqlite3_file* id, int eLock) { (void)id; (void)eLock; return SQLITE_OK; }
static int xvfs_check_reserved(sqlite3_file* id, int* out) { (void)id; *out = 0; return SQLITE_OK; }
static int xvfs_file_control(sqlite3_file* id, int op, void* arg) { (void)id; (void)op; (void)arg; return SQLITE_NOTFOUND; }
static int xvfs_sector_size(sqlite3_file* id) { (void)id; return 4096; }
static int xvfs_device_chars(sqlite3_file* id) { (void)id; return 0; }

static const sqlite3_io_methods g_xboxIoMethods = {
    1,
    xvfs_close,
    xvfs_read,
    xvfs_write,
    xvfs_truncate,
    xvfs_sync,
    xvfs_filesize,
    xvfs_lock,
    xvfs_unlock,
    xvfs_check_reserved,
    xvfs_file_control,
    xvfs_sector_size,
    xvfs_device_chars,
    NULL, NULL, NULL, NULL, NULL, NULL
};

static volatile LONG g_xvfs_tmp_seq = 0;

static int xvfs_open(sqlite3_vfs* vfs, const char* name, sqlite3_file* id, int flags, int* out_flags)
{
    (void)vfs;
    XboxSqliteFile* f = (XboxSqliteFile*)id;
    memset(f, 0, sizeof(*f));
    f->hFile = INVALID_HANDLE_VALUE;

    char tmp_path[64];
    const char* open_path = name;
    if (!open_path || !open_path[0]) {
        CreateDirectoryA("game:\\tmp", NULL);
        LONG seq = InterlockedIncrement(&g_xvfs_tmp_seq);
        _snprintf(tmp_path, sizeof(tmp_path) - 1, "game:\\tmp\\sq%lu_%ld.tmp",
            (unsigned long)GetTickCount(), (long)seq);
        tmp_path[sizeof(tmp_path) - 1] = 0;
        open_path = tmp_path;
        flags |= SQLITE_OPEN_DELETEONCLOSE | SQLITE_OPEN_CREATE | SQLITE_OPEN_READWRITE;
    }

    int ro = (flags & SQLITE_OPEN_READONLY) != 0;
    DWORD access = ro ? GENERIC_READ : (GENERIC_READ | GENERIC_WRITE);
    DWORD disp = (flags & SQLITE_OPEN_CREATE) ? OPEN_ALWAYS : OPEN_EXISTING;
    HANDLE h = CreateFileA(open_path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return SQLITE_CANTOPEN;

    f->base.pMethods = &g_xboxIoMethods;
    f->hFile = h;
    f->writable = ro ? 0 : 1;
    f->delete_on_close = (flags & SQLITE_OPEN_DELETEONCLOSE) ? 1 : 0;
    _snprintf(f->path, sizeof(f->path) - 1, "%s", open_path);
    f->path[sizeof(f->path) - 1] = 0;
    if (out_flags) *out_flags = flags;
    return SQLITE_OK;
}

static int xvfs_delete(sqlite3_vfs* vfs, const char* name, int syncDir)
{
    (void)vfs; (void)syncDir;
    if (!name || !name[0]) return SQLITE_OK;
    if (DeleteFileA(name)) return SQLITE_OK;
    DWORD err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
        return SQLITE_IOERR_DELETE_NOENT;
    return SQLITE_IOERR_DELETE;
}

static int xvfs_access(sqlite3_vfs* vfs, const char* name, int flags, int* out_res)
{
    (void)vfs;
    if (!name || !name[0]) { *out_res = 0; return SQLITE_OK; }
    DWORD attr = GetFileAttributesA(name);
    if (attr == (DWORD)-1) {
        *out_res = 0;
        return SQLITE_OK;
    }
    if (flags == SQLITE_ACCESS_READWRITE)
        *out_res = (attr & FILE_ATTRIBUTE_READONLY) ? 0 : 1;
    else
        *out_res = 1;
    return SQLITE_OK;
}

static int xvfs_fullpathname(sqlite3_vfs* vfs, const char* name, int nOut, char* zOut)
{
    (void)vfs;
    if (!zOut || nOut <= 0) return SQLITE_OK;
    _snprintf(zOut, (size_t)(nOut - 1), "%s", name ? name : "");
    zOut[nOut - 1] = 0;
    return SQLITE_OK;
}

static int xvfs_randomness(sqlite3_vfs* vfs, int nByte, char* zOut)
{
    (void)vfs;
    DWORD seed = GetTickCount() ^ 0x5A3C9E1Du;
    for (int i = 0; i < nByte; ++i) {
        seed = seed * 1664525u + 1013904223u;
        zOut[i] = (char)(seed >> 24);
    }
    return nByte;
}

static int xvfs_sleep(sqlite3_vfs* vfs, int microseconds) { (void)vfs; Sleep(microseconds > 0 ? (DWORD)((microseconds + 999) / 1000) : 0u); return microseconds; }

static int xvfs_current_time(sqlite3_vfs* vfs, double* out_time)
{
    (void)vfs;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned __int64 ticks = ((unsigned __int64)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    double unix_sec = (double)((__int64)ticks - 116444736000000000LL) / 10000000.0;
    *out_time = 2440587.5 + unix_sec / 86400.0;
    return SQLITE_OK;
}

static sqlite3_vfs g_xboxVfs = {
    1,
    sizeof(XboxSqliteFile),
    260,
    NULL,
    "xbox360",
    NULL,
    xvfs_open,
    xvfs_delete,
    xvfs_access,
    xvfs_fullpathname,
    NULL, NULL, NULL, NULL,
    xvfs_randomness,
    xvfs_sleep,
    xvfs_current_time,
    NULL, NULL, NULL, NULL, NULL
};

static int g_vfs_registered = 0;

extern "C" int sqlite3_os_init(void)
{
    if (!g_vfs_registered) {
        if (sqlite3_vfs_register(&g_xboxVfs, 1) == SQLITE_OK)
            g_vfs_registered = 1;
    }
    return SQLITE_OK;
}

extern "C" int sqlite3_os_end(void)
{
    return SQLITE_OK;
}

extern "C" int xc_sqlite_register_xbox_vfs(void)
{
    if (g_vfs_registered)
        return 1;
    sqlite3_initialize();
    if (!g_vfs_registered && sqlite3_vfs_register(&g_xboxVfs, 1) == SQLITE_OK)
        g_vfs_registered = 1;
    return g_vfs_registered ? 1 : 0;
}
