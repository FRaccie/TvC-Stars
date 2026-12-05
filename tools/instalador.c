/* TvC Stars installer: stub exe + appended zip (+ 8-byte offset). Asks for a folder, extracts with Windows' tar.exe,
   creates desktop shortcuts and an uninstaller, then offers to run Preparar.bat. No game data is included. */
#define COBJMACROS
#define UNICODE
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdint.h>
#define APP L"TvC Stars"
static HWND busy;
static void show_busy(const wchar_t*t){busy=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,L"STATIC",t,WS_POPUP|WS_BORDER|WS_VISIBLE|SS_CENTER|SS_CENTERIMAGE,
 GetSystemMetrics(SM_CXSCREEN)/2-220,GetSystemMetrics(SM_CYSCREEN)/2-40,440,80,0,0,0,0);UpdateWindow(busy);}
static int pick_folder(wchar_t*out){IFileOpenDialog*d=0;if(FAILED(CoCreateInstance(&CLSID_FileOpenDialog,0,CLSCTX_INPROC_SERVER,&IID_IFileOpenDialog,(void**)&d)))return 0;
 DWORD o;IFileOpenDialog_GetOptions(d,&o);IFileOpenDialog_SetOptions(d,o|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);IFileOpenDialog_SetTitle(d,L"Elige dónde instalar TvC Stars (se creará una carpeta \"TvC Stars\")");
 int ok=0;if(SUCCEEDED(IFileOpenDialog_Show(d,0))){IShellItem*it=0;if(SUCCEEDED(IFileOpenDialog_GetResult(d,&it))){wchar_t*p=0;if(SUCCEEDED(IShellItem_GetDisplayName(it,SIGDN_FILESYSPATH,&p))){lstrcpyW(out,p);CoTaskMemFree(p);ok=1;}IShellItem_Release(it);}}
 IFileOpenDialog_Release(d);return ok;}
static void link(const wchar_t*lnk,const wchar_t*target,const wchar_t*dir,const wchar_t*desc){IShellLinkW*s=0;if(FAILED(CoCreateInstance(&CLSID_ShellLink,0,CLSCTX_INPROC_SERVER,&IID_IShellLinkW,(void**)&s)))return;
 IShellLinkW_SetPath(s,target);IShellLinkW_SetWorkingDirectory(s,dir);IShellLinkW_SetDescription(s,desc);IPersistFile*pf=0;
 if(SUCCEEDED(IShellLinkW_QueryInterface(s,&IID_IPersistFile,(void**)&pf))){IPersistFile_Save(pf,lnk,TRUE);IPersistFile_Release(pf);}IShellLinkW_Release(s);}
static int run_wait(wchar_t*cmd){STARTUPINFOW si={sizeof si};si.dwFlags=STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;PROCESS_INFORMATION pi;
 if(!CreateProcessW(0,cmd,0,0,FALSE,CREATE_NO_WINDOW,0,0,&si,&pi))return -1;WaitForSingleObject(pi.hProcess,INFINITE);DWORD rc=1;GetExitCodeProcess(pi.hProcess,&rc);CloseHandle(pi.hProcess);CloseHandle(pi.hThread);return (int)rc;}
int WINAPI wWinMain(HINSTANCE h,HINSTANCE p,PWSTR a,int n){(void)h;(void)p;(void)a;(void)n;CoInitializeEx(0,COINIT_APARTMENTTHREADED);
 if(MessageBoxW(0,L"Se instalará TvC Stars, el port nativo para PC de Tatsunoko vs. Capcom: Ultimate All-Stars.\n\n"
  L"Este instalador NO incluye el juego: después necesitarás tu propia copia (versión europea, ISO/RVZ/WBFS).\n"
  L"Ocupa unos 850 MB (más unos 3 GB tras preparar el juego).\n\n¿Continuar?",APP,MB_OKCANCEL|MB_ICONINFORMATION)!=IDOK)return 0;
 wchar_t base[MAX_PATH*2],dst[MAX_PATH*2],me[MAX_PATH],tmp[MAX_PATH],zip[MAX_PATH],cmd[MAX_PATH*4];
 if(!pick_folder(base))return 0;swprintf(dst,MAX_PATH*2,L"%ls\\TvC Stars",base);
 /* the zip appended to this exe */
 GetModuleFileNameW(0,me,MAX_PATH);FILE*f=_wfopen(me,L"rb");if(!f){MessageBoxW(0,L"No se pudo leer el instalador.",APP,MB_ICONERROR);return 1;}
 _fseeki64(f,-8,SEEK_END);uint64_t off=0;fread(&off,8,1,f);_fseeki64(f,0,SEEK_END);int64_t end=_ftelli64(f)-8;
 if(off==0||(int64_t)off>=end){fclose(f);MessageBoxW(0,L"El instalador está dañado (descárgalo de nuevo).",APP,MB_ICONERROR);return 1;}
 GetTempPathW(MAX_PATH,tmp);swprintf(zip,MAX_PATH,L"%lsTvC_Stars_setup.zip",tmp);FILE*o=_wfopen(zip,L"wb");if(!o){fclose(f);return 1;}
 show_busy(L"Instalando TvC Stars...\nEsto tarda alrededor de un minuto.");
 _fseeki64(f,(int64_t)off,SEEK_SET);static char buf[1<<20];int64_t left=end-(int64_t)off;while(left>0){size_t c=fread(buf,1,left>(int64_t)sizeof buf?sizeof buf:(size_t)left,f);if(!c)break;fwrite(buf,1,c,o);left-=(int64_t)c;}
 fclose(f);fclose(o);
 SHCreateDirectoryExW(0,dst,0);wchar_t sys[MAX_PATH];GetSystemDirectoryW(sys,MAX_PATH);
 swprintf(cmd,MAX_PATH*4,L"\"%ls\\tar.exe\" -x -f \"%ls\" -C \"%ls\" --strip-components=1",sys,zip,dst);int rc=run_wait(cmd);DeleteFileW(zip);
 if(busy)DestroyWindow(busy);
 wchar_t chk[MAX_PATH*2];swprintf(chk,MAX_PATH*2,L"%ls\\Preparar.bat",dst);
 if(rc!=0||GetFileAttributesW(chk)==INVALID_FILE_ATTRIBUTES){MessageBoxW(0,L"No se pudieron copiar los archivos. Comprueba que hay espacio libre y permisos en la carpeta elegida.",APP,MB_ICONERROR);return 1;}
 /* uninstaller */
 {wchar_t un[MAX_PATH*2];swprintf(un,MAX_PATH*2,L"%ls\\Desinstalar.bat",dst);FILE*u=_wfopen(un,L"wb");if(u){fputs("@echo off\r\nchcp 65001 >nul\r\n"
  "echo Se borrara TvC Stars de esta carpeta, incluidas las partidas guardadas y capturas.\r\nchoice /m \"Continuar\"\r\nif errorlevel 2 exit /b\r\n"
  "del \"%USERPROFILE%\\Desktop\\TvC Stars - Preparar.lnk\" \"%USERPROFILE%\\Desktop\\TvC Stars - Jugar.lnk\" \"%USERPROFILE%\\Desktop\\TvC Stars - Online.lnk\" 2>nul\r\n"
  "cd /d \"%~dp0..\"\r\nstart \"\" /b cmd /c rmdir /s /q \"%~dp0\"\r\n",u);fclose(u);}}
 /* desktop shortcuts */
 wchar_t desk[MAX_PATH],l[MAX_PATH*2],t[MAX_PATH*2],wd[MAX_PATH*2];SHGetFolderPathW(0,CSIDL_DESKTOPDIRECTORY,0,0,desk);
 swprintf(l,MAX_PATH*2,L"%ls\\TvC Stars - Preparar.lnk",desk);link(l,chk,dst,L"Monta el juego a partir de tu copia");
 swprintf(wd,MAX_PATH*2,L"%ls\\TvC_Stars",dst);
 swprintf(l,MAX_PATH*2,L"%ls\\TvC Stars - Jugar.lnk",desk);swprintf(t,MAX_PATH*2,L"%ls\\Jugar.bat",wd);link(l,t,wd,L"Jugar a TvC Stars");
 swprintf(l,MAX_PATH*2,L"%ls\\TvC Stars - Online.lnk",desk);swprintf(t,MAX_PATH*2,L"%ls\\Jugar_online.bat",wd);link(l,t,wd,L"Jugar online");
 if(MessageBoxW(0,L"Instalado. En el escritorio tienes los accesos «TvC Stars - Preparar», «Jugar» y «Online».\n\n"
  L"Ahora hay que preparar el juego con tu copia (ISO/RVZ/WBFS). ¿Hacerlo ahora?",APP,MB_YESNO|MB_ICONINFORMATION)==IDYES)
  ShellExecuteW(0,L"open",chk,0,dst,SW_SHOWNORMAL);
 return 0;}
