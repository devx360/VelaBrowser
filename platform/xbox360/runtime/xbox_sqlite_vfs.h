#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Register the native Xbox 360 disk VFS ("xbox360") as SQLite3's default VFS. Returns 1 on success. */
int xc_sqlite_register_xbox_vfs(void);

#ifdef __cplusplus
}
#endif
