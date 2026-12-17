#include <stdlib.h>
#include <string.h>

/*
 * Stage 4 HTML5-only fail-closed bridge for libxml2 symbols referenced by
 * XMLDocumentParserLibxml2.cpp. Stage 4 uses WebCore's genuine HTML5 parser
 * (HTMLDocumentParser), not libxml2. Full libxml2 can be linked in Stage 5/6
 * when XML/XHTML/SVG document parsing is exercised.
 */

typedef void (*xmlFreeFunc)(void*);
typedef void* (*xmlMallocFunc)(size_t);

xmlFreeFunc xmlFree = free;
xmlMallocFunc xmlMalloc = malloc;

void xmlInitParser(void) {}
void xmlFreeDoc(void* doc) { (void)doc; }
void xmlFreeParserCtxt(void* ctxt) { (void)ctxt; }
int xmlParseChunk(void* ctxt, const char* chunk, int size, int terminate) {
    (void)ctxt; (void)chunk; (void)size; (void)terminate;
    return -1;
}
void xmlStopParser(void* ctxt) { (void)ctxt; }
void* xmlGetPredefinedEntity(const unsigned char* name) { (void)name; return NULL; }
void* xmlGetDocEntity(void* doc, const unsigned char* name) { (void)doc; (void)name; return NULL; }
void xmlSAX2EntityDecl(void* ctx, const unsigned char* name, int type, const unsigned char* publicId, const unsigned char* systemId, unsigned char* content) {
    (void)ctx; (void)name; (void)type; (void)publicId; (void)systemId; (void)content;
}
void xmlSAX2StartDocument(void* ctx) { (void)ctx; }
void xmlSAX2EndDocument(void* ctx) { (void)ctx; }
void xmlSAX2InternalSubset(void* ctx, const unsigned char* name, const unsigned char* externalId, const unsigned char* systemId) {
    (void)ctx; (void)name; (void)externalId; (void)systemId;
}
int xmlParseContent(void* ctxt) { (void)ctxt; return -1; }
long xmlByteConsumed(void* ctxt) { (void)ctxt; return 0; }
void* xmlCtxtGetLastError(void* ctx) { (void)ctx; return NULL; }
void* xmlGetExternalEntityLoader(void) { return NULL; }
void xmlSetExternalEntityLoader(void* f) { (void)f; }
int xmlRegisterInputCallbacks(void* matchFunc, void* openFunc, void* readFunc, void* closeFunc) {
    (void)matchFunc; (void)openFunc; (void)readFunc; (void)closeFunc;
    return -1;
}
int xmlRegisterOutputCallbacks(void* matchFunc, void* openFunc, void* writeFunc, void* closeFunc) {
    (void)matchFunc; (void)openFunc; (void)writeFunc; (void)closeFunc;
    return -1;
}
void* xmlCreateMemoryParserCtxt(const char* buffer, int size) {
    (void)buffer; (void)size;
    return NULL;
}
void* xmlCreatePushParserCtxt(void* sax, void* user_data, const char* chunk, int size, const char* filename) {
    (void)sax; (void)user_data; (void)chunk; (void)size; (void)filename;
    return NULL;
}
int xmlCtxtUseOptions(void* ctxt, int options) {
    (void)ctxt; (void)options;
    return -1;
}
int xmlSwitchEncoding(void* ctxt, int enc) {
    (void)ctxt; (void)enc;
    return -1;
}
unsigned char* xmlStrdup(const unsigned char* cur) {
    size_t len;
    unsigned char* out;
    if (!cur) return NULL;
    len = strlen((const char*)cur);
    out = (unsigned char*)malloc(len + 1);
    if (out) memcpy(out, cur, len + 1);
    return out;
}
unsigned char* xmlStrndup(const unsigned char* cur, int len) {
    unsigned char* out;
    if (!cur || len < 0) return NULL;
    out = (unsigned char*)malloc((size_t)len + 1);
    if (out) {
        memcpy(out, cur, (size_t)len);
        out[len] = 0;
    }
    return out;
}
