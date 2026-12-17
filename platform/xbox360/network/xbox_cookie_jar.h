#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Parse a Set-Cookie header (is_dom=0) or document.cookie assignment (is_dom=1)
 * for the given request/document URL and store/update/delete it in the jar.
 * Returns 1 if a cookie was stored/updated/deleted, 0 if ignored.
 */
int xc_cookie_jar_set(const char* url, const char* cookie_line, int is_dom);

/*
 * Build a "name1=val1; name2=val2" Cookie header string for the given URL.
 * When is_dom=1 (document.cookie), HttpOnly cookies are excluded.
 * Returns number of bytes written (excluding NUL).
 */
unsigned xc_cookie_jar_get(const char* url, int is_dom, char* out_buf, unsigned out_cap);

/* Delete a specific cookie by URL + name */
void xc_cookie_jar_delete(const char* url, const char* name);

/* Delete all cookies matching a hostname */
void xc_cookie_jar_delete_host(const char* host);

/* Clear all cookies in the jar */
void xc_cookie_jar_clear(void);

/* Total active cookies in the jar (for diagnostics/tests) */
unsigned xc_cookie_jar_count(void);

#ifdef __cplusplus
}
#endif
