#pragma once

#include <JavaScriptCore/JSBase.h>

void xc_install_full_indexeddb(JSGlobalContextRef ctx, JSObjectRef global);
extern "C" void xc_idb_full_clear_all(void);
