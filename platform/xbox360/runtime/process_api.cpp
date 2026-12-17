#include <xtl.h>
#include "process_api.h"

extern "C" int xc_runtime_thread_cpu_ns(long long* nanoseconds)
{
    if (!nanoseconds) return 0;
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0;
    unsigned __int64 kernelTicks = (static_cast<unsigned __int64>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
    unsigned __int64 userTicks = (static_cast<unsigned __int64>(user.dwHighDateTime) << 32) | user.dwLowDateTime;
    unsigned __int64 ticks = kernelTicks + userTicks;
    if (ticks < kernelTicks || ticks > 0x7fffffffffffffffULL / 100) return 0;
    *nanoseconds = static_cast<long long>(ticks * 100);
    return 1;
}

extern "C" void xc_runtime_physical_memory(unsigned long* total, unsigned long* available)
{
    MEMORYSTATUS status;
    ZeroMemory(&status, sizeof(status));
    status.dwLength = sizeof(status);
    GlobalMemoryStatus(&status);
    if (total) *total = status.dwTotalPhys;
    if (available) *available = status.dwAvailPhys;
}

extern "C" unsigned xc_fs_list_dir(const char* dir_path, void (*cb)(const char* name, void* ctx), void* ctx)
{
    if (!dir_path || !dir_path[0] || !cb) return 0;
    char pattern[300];
    size_t len = strlen(dir_path);
    if (len + 4 >= sizeof(pattern)) return 0;
    memcpy(pattern, dir_path, len);
    if (pattern[len - 1] != '\\' && pattern[len - 1] != '/')
        pattern[len++] = '\\';
    pattern[len++] = '*';
    pattern[len] = 0;

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    unsigned count = 0;
    do {
        if (strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0) {
            cb(fd.cFileName, ctx);
            ++count;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return count;
}
