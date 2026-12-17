#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "../platform/xbox360/network/boringssl_download.h"
static void trace(const char *s){fputs(s,stdout);}
static unsigned now(void){return GetTickCount();}
static int cancelled(void){return 0;}
int main(int argc,char **argv){
  WSADATA data;SOCKET s;struct sockaddr_in addr;XcTlsRequest request;XcTlsResult result;
  if(argc!=4||WSAStartup(MAKEWORD(2,2),&data))return 90;
  s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
  memset(&addr,0,sizeof(addr));addr.sin_family=AF_INET;
  addr.sin_port=htons((unsigned short)atoi(argv[1]));addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  if(connect(s,(struct sockaddr*)&addr,sizeof(addr)))return 91;
  request.socket=(int)s;request.host="localhost";request.path="/";
  request.ca_path=argv[2];request.port=(unsigned)atoi(argv[1]);
  request.trace=trace;request.now_ms=now;request.cancelled=cancelled;
  int ok=xc_boringssl_download(&request,&result);
  if(ok){FILE *f=fopen(argv[3],"wb");if(!f)return 92;fwrite(result.body,1,result.length,f);fclose(f);}
  xc_boringssl_download_free(&result);closesocket(s);WSACleanup();return ok?0:1;
}
