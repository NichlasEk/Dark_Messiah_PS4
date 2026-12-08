/* Tiny Windows GUI launcher. No console, administrator rights or system Python needed. */
typedef unsigned long DWORD; typedef int BOOL; typedef void *HANDLE; typedef unsigned short WCHAR;
#define WINAPI __stdcall
__declspec(dllimport) DWORD WINAPI GetModuleFileNameW(HANDLE,WCHAR*,DWORD);
__declspec(dllimport) BOOL WINAPI CreateProcessW(const WCHAR*,WCHAR*,void*,void*,BOOL,DWORD,void*,const WCHAR*,void*,void*);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) void WINAPI ExitProcess(unsigned int);
__declspec(dllimport) int WINAPI MessageBoxW(HANDLE,const WCHAR*,const WCHAR*,unsigned int);
typedef struct { DWORD cb; WCHAR *reserved,*desktop,*title; DWORD x,y,xsize,ysize,xcount,ycount,fill,flags; unsigned short show,cbreserved; unsigned char *reserved2; HANDLE in,out,err; } STARTUP;
typedef struct { HANDLE process,thread; DWORD processid,threadid; } PROCESS;
static WCHAR base[8192],command[32768],python[8192];static STARTUP startup;static PROCESS process;
static int append(WCHAR *dst,int pos,const WCHAR *s){while(*s)dst[pos++]=*s++;dst[pos]=0;return pos;}
void main(void) {
 DWORD n=GetModuleFileNameW(0,base,8192);
 if(!n||n>=8000)ExitProcess(2);
 while(n&&base[n-1]!='\\')--n;base[n]=0;
 int p=append(python,0,base);append(python,p,L"runtime\\pythonw.exe");
 p=append(command,0,L"\"");p=append(command,p,python);p=append(command,p,L"\" \"");p=append(command,p,base);
 p=append(command,p,L"app\\app.py\" --bundle \"");p=append(command,p,base);p=append(command,p,L"bundle\" --node \"");
 p=append(command,p,base);append(command,p,L"node.exe\"");
 startup.cb=sizeof(startup);
 if(!CreateProcessW(python,command,0,0,0,0x08000000,0,base,&startup,&process)) {
  MessageBoxW(0,L"Could not start EutherPort. Extract the entire ZIP into one folder and try again.",L"EutherPort Desktop",0x10);ExitProcess(1);
 }
 CloseHandle(process.thread);CloseHandle(process.process);ExitProcess(0);
}
