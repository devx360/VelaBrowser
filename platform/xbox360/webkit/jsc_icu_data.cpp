#include "jsc_evaluation_bridge.h"
#include "bmalloc_heap.h"
#include <unicode/uclean.h>
#include <unicode/udata.h>
#include <cstdio>
#include <cstring>

// ICU retains this data pointer. Keep it alive for the whole title, including
// JSC helper-thread shutdown; JSGlobalContextRelease does not shut down ICU.
static void* commonData;
static bool ready;

extern "C" int xc_jsc_initialize_icu(xc_jsc_evaluation_log log)
{
    if (commonData) return ready ? 1 : 0;
    FILE* file = std::fopen("game:\\icudt74b.dat", "rb");
    if (!file) {
        log("icu-data missing game:\\icudt74b.dat pass=0\r\n");
        return 0;
    }
    if (std::fseek(file, 0, SEEK_END)) { std::fclose(file); return 0; }
    const long bytes = std::ftell(file);
    // Exact size of the pinned official release package. Reject an incomplete
    // copy before handing ICU a pointer-only (unbounded) data registration API.
    if (bytes != 30782896L || std::fseek(file, 0, SEEK_SET)) {
        std::fclose(file);
        log("icu-data invalid-size pass=0\r\n");
        return 0;
    }
    void* data = xc_bmalloc_aligned(16, bytes);
    if (!data) { std::fclose(file); log("icu-data oom pass=0\r\n"); return 0; }
    size_t count = std::fread(data, 1, bytes, file);
    bool readOK = count == static_cast<size_t>(bytes) && !std::ferror(file);
    std::fclose(file);
    auto* header = static_cast<const unsigned char*>(data);
    if (!readOK || header[2] != 0xda || header[3] != 0x27 || header[8] != 1
        || header[9] != 0 || header[10] != 2 || std::memcmp(header + 12, "CmnD", 4)) {
        xc_bmalloc_free(data);
        log("icu-data read-or-endian-format pass=0\r\n");
        return 0;
    }
    UErrorCode status = U_ZERO_ERROR;
    udata_setCommonData(data, &status);
    if (U_FAILURE(status)) {
        xc_bmalloc_free(data);
        log("icu-data registration pass=0\r\n");
        return 0;
    }
    commonData = data; // Registration succeeded: ICU now owns the lifetime contract.
    u_init(&status);
    ready = U_SUCCESS(status);
    char line[160];
    ::_snprintf(line, sizeof(line) - 1, "icu-data bytes=%ld endian=big status=%s pass=%u\r\n",
        bytes, u_errorName(status), U_SUCCESS(status) ? 1u : 0u);
    line[sizeof(line) - 1] = 0;
    log(line);
    return ready ? 1 : 0;
}
