#pragma once

#if defined(__cplusplus) && defined(BUILDING_WebCore__)
#include <wtf/Ref.h>
namespace WebCore {
class StorageNamespaceProvider;
}
Ref<WebCore::StorageNamespaceProvider> xc_create_xbox_storage_namespace_provider();
#endif

#ifdef __cplusplus
extern "C" {
#endif

void xc_localstorage_clear_all(void);
void xc_localstorage_set_path(const char* path);

#ifdef __cplusplus
}
#endif
