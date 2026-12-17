#ifndef XC_XAM_NETWORK_H
#define XC_XAM_NETWORK_H
// Project-owned declarations, not a copied XDK/xkelib header. See
// docs/NETWORKING.md for export evidence and supported SDK version.
// Include after xtl.h and winsockx.h; used only by the XDK translation unit.
extern "C" {
__declspec(dllimport) LONG NTAPI XexGetModuleHandle(char*, HANDLE*);
__declspec(dllimport) LONG NTAPI XexGetProcedureAddress(HANDLE, DWORD, void*);
__declspec(dllimport) BOOL NTAPI XexCheckExecutablePrivilege(DWORD);
}
namespace xc_xam {
enum { caller = 2 }; // XNCALLER_SYSAPP: all handles use the same caller.
struct Api {
    int (WINAPI *wsa_startup)(int, WORD, WSADATA*, DWORD);
    int (WINAPI *wsa_cleanup)(int);
    int (WINAPI *net_startup)(int, const XNetStartupParams*, DWORD);
    int (WINAPI *net_cleanup)(int);
    SOCKET (WINAPI *socket_open)(int,int,int,int);
    int (WINAPI *socket_close)(int,SOCKET);
    int (WINAPI *socket_ioctl)(int,SOCKET,long,u_long*);
    int (WINAPI *socket_option)(int,SOCKET,int,int,const char*,int);
    int (WINAPI *socket_connect)(int,SOCKET,const sockaddr*,int);
    int (WINAPI *socket_select)(int,int,fd_set*,fd_set*,fd_set*,const timeval*);
    int (WINAPI *socket_peer)(int,SOCKET,sockaddr*,int*);
    int (WINAPI *last_error)(); // This export has NO caller argument.
    int (WINAPI *dns_lookup)(int,const char*,HANDLE,XNDNS**);
    int (WINAPI *dns_release)(int,XNDNS*);
    DWORD (WINAPI *local_address)(int,XNADDR*);
    DWORD (WINAPI *link_status)(int);
    int Load() {
        HANDLE module=NULL;
        char name[]="xam.xex";
        if(XexGetModuleHandle(name,&module)<0||!module)return ERROR_MOD_NOT_FOUND;
        // Resolve everything before startup; never call a missing export.
#define XC_EXPORT(member, ordinal) \
        if(XexGetProcedureAddress(module,ordinal,&member)<0||!member)return ERROR_PROC_NOT_FOUND
        XC_EXPORT(wsa_startup,36); XC_EXPORT(wsa_cleanup,2);
        XC_EXPORT(net_startup,80); XC_EXPORT(net_cleanup,52);
        XC_EXPORT(socket_open,3); XC_EXPORT(socket_close,4);
        XC_EXPORT(socket_ioctl,6); XC_EXPORT(socket_option,7);
        XC_EXPORT(socket_connect,12); XC_EXPORT(socket_select,15);
        XC_EXPORT(socket_peer,10); XC_EXPORT(last_error,27);
        XC_EXPORT(dns_lookup,67); XC_EXPORT(dns_release,68);
        XC_EXPORT(local_address,73); XC_EXPORT(link_status,75);
#undef XC_EXPORT
        return 0;
    }
};
// Verified against the installed xnet.lib's WSA/XNet startup overrides.
// Do not reuse xkelib syssock.h's older hard-coded version.
#if _XDK_VER != 21256
#error Audit the XNet startup version encoding for this SDK before building.
#endif
const DWORD sdk_version=0x20000000u|((DWORD)_XDK_VER<<8);
}
#endif
