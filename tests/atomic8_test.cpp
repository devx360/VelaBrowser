#include <windows.h>
#include <stdio.h>
typedef unsigned __int64 Word;
extern "C" Word __atomic_load_8(const volatile void*, int);
extern "C" void __atomic_store_8(volatile void*, Word, int);
extern "C" Word __atomic_exchange_8(volatile void*, Word, int);
extern "C" bool __atomic_compare_exchange_8(volatile void*, void*, Word, int, int);
extern "C" Word __atomic_fetch_add_8(volatile void*, Word, int);
extern "C" Word __atomic_fetch_sub_8(volatile void*, Word, int);
extern "C" Word __atomic_fetch_and_8(volatile void*, Word, int);
extern "C" Word __atomic_fetch_or_8(volatile void*, Word, int);
extern "C" Word __atomic_fetch_xor_8(volatile void*, Word, int);
__declspec(align(8)) static volatile Word counter;
static DWORD WINAPI add(void*)
{
    for (unsigned i = 0; i < 50000; ++i) __atomic_fetch_add_8(&counter, 1, 5);
    return 0;
}
int main()
{
    __atomic_store_8(&counter, 0x123456789abcdef0ULL, 5);
    if (__atomic_load_8(&counter, 5) != 0x123456789abcdef0ULL) return 1;
    Word expected = 7;
    if (__atomic_compare_exchange_8(&counter, &expected, 9, 5, 5) || expected != 0x123456789abcdef0ULL) return 2;
    if (!__atomic_compare_exchange_8(&counter, &expected, 9, 5, 5) || __atomic_load_8(&counter, 5) != 9) return 3;
    if (__atomic_fetch_sub_8(&counter, 10, 5) != 9 || __atomic_load_8(&counter, 5) != ~Word(0)) return 4;
    if (__atomic_fetch_and_8(&counter, 0xf0, 5) != ~Word(0)) return 5;
    if (__atomic_fetch_or_8(&counter, 0x03, 5) != 0xf0) return 6;
    if (__atomic_fetch_xor_8(&counter, 0x0f, 5) != 0xf3) return 7;
    if (__atomic_exchange_8(&counter, 0, 5) != 0xfc) return 8;
    HANDLE threads[4];
    for (unsigned i = 0; i < 4; ++i) {
        threads[i] = CreateThread(NULL, 0, add, NULL, 0, NULL);
        if (!threads[i]) return 9;
    }
    if (WaitForMultipleObjects(4, threads, TRUE, INFINITE) != WAIT_OBJECT_0) return 10;
    for (unsigned i = 0; i < 4; ++i) CloseHandle(threads[i]);
    if (__atomic_load_8(&counter, 5) != 200000) return 11;
    puts("atomic8 value/CAS/wraparound/bitwise/four-thread increment PASS");
    return 0;
}
