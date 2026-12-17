#pragma once

#include <JavaScriptCore/JSBase.h>

void xc_install_sw_and_cache_bindings(JSGlobalContextRef ctx, JSObjectRef global);
extern "C" void xc_cache_storage_clear_all(void);
