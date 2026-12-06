/* Precise waits for the frame pacers and the netplay session.
   Sleep(1) only sleeps ~1 ms while the process holds timeBeginPeriod(1); otherwise it rounds up to the 15.6 ms system
   tick. Windows 11 ignores that request for a process whose windows are minimized or fully occluded (power
   throttling), so a backgrounded game that paces with Sleep(1) loses whole frames. Here:
    - the process opts out of timer-resolution and execution-speed (EcoQoS) throttling and holds timeBeginPeriod(1);
    - waits use a per-thread high-resolution waitable timer (Windows 10 1803+), which is accurate to ~0.5 ms whatever
      the system timer resolution, and spin (YieldProcessor) for the last ~0.6 ms; Sleep(1) is only the fallback. */
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "hrtime.h"
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#define SPIN_MS 0.6
static double tick_ms;                              /* QPC ticks -> ms */
double hr_now_ms(void){LARGE_INTEGER q;QueryPerformanceCounter(&q);if(!tick_ms){LARGE_INTEGER f;QueryPerformanceFrequency(&f);tick_ms=1000.0/(double)f.QuadPart;}return (double)q.QuadPart*tick_ms;}
void hr_init(void){
 timeBeginPeriod(1);
 /* PROCESS_POWER_THROTTLING_STATE {Version=1, ControlMask, StateMask}: control EXECUTION_SPEED (1) and
    IGNORE_TIMER_RESOLUTION (4), state 0 = not throttled / keep honouring timeBeginPeriod when not visible */
 typedef BOOL(WINAPI*SPI)(HANDLE,int,LPVOID,DWORD);SPI spi=(SPI)(void*)GetProcAddress(GetModuleHandleA("kernel32.dll"),"SetProcessInformation");
 if(spi){struct{ULONG ver,ctl,state;}s={1,1|4,0};spi(GetCurrentProcess(),4/*ProcessPowerThrottling*/,&s,sizeof s);}}
static __thread HANDLE tmr;static __thread int tmr_ok;   /* 0 untried, 1 ok, -1 unavailable */
static HANDLE timer(void){if(!tmr_ok){tmr=CreateWaitableTimerExW(0,0,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);tmr_ok=tmr?1:-1;}return tmr_ok>0?tmr:0;}
static int arm(HANDLE t,double ms){LARGE_INTEGER due;due.QuadPart=-(LONGLONG)(ms*10000.0);if(due.QuadPart>-1)due.QuadPart=-1;return SetWaitableTimerEx(t,&due,0,0,0,0,0)!=0;}
void hr_wait_until(double t){for(;;){double left=t-hr_now_ms();if(left<=0)return;
  if(left>SPIN_MS+0.4){HANDLE h=timer();if(h&&arm(h,left-SPIN_MS)){WaitForSingleObject(h,INFINITE);continue;}if(left>2.0){Sleep(1);continue;}}
  YieldProcessor();}}
void hr_sleep(double ms){HANDLE h=timer();if(h&&arm(h,ms)){WaitForSingleObject(h,INFINITE);return;}Sleep(ms<1?1:(DWORD)ms);}
int hr_wait_event(HANDLE ev,double ms){HANDLE h=timer();
 if(h&&arm(h,ms)){HANDLE w[2]={ev,h};DWORD r=WaitForMultipleObjects(2,w,FALSE,INFINITE);if(r==WAIT_OBJECT_0)CancelWaitableTimer(h);return r==WAIT_OBJECT_0;}
 return WaitForSingleObject(ev,ms<1?1:(DWORD)ms)==WAIT_OBJECT_0;}
/* Thread boost (tvc.ini boost=1, default): the game (CPU) thread and the render thread join the MMCSS "Games" task
   (the multimedia scheduler keeps them ahead of normal background work) and run at above-normal priority, so other
   programs (browser, Discord, updates) cannot take their core away mid-frame. MMCSS registrations are reverted at exit. */
int cfg_boost=1;
typedef HANDLE(WINAPI*AVSET)(LPCWSTR,LPDWORD);typedef BOOL(WINAPI*AVREV)(HANDLE);
static HANDLE mm[8];static int nmm;static AVREV avrev;
static void mm_revert(void){for(int i=0;i<nmm;i++)if(mm[i]&&avrev)avrev(mm[i]);nmm=0;}
void hr_boost_thread(const char*who){{const char*e=getenv("TVC_BOOST");if(e)cfg_boost=atoi(e);}if(!cfg_boost)return;
 SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
 static AVSET avset;static int tried;if(!tried){tried=1;HMODULE m=LoadLibraryA("avrt.dll");if(m){avset=(AVSET)(void*)GetProcAddress(m,"AvSetMmThreadCharacteristicsW");avrev=(AVREV)(void*)GetProcAddress(m,"AvRevertMmThreadCharacteristics");}if(avset)atexit(mm_revert);}
 DWORD idx=0;HANDLE h=avset?avset(L"Games",&idx):0;if(h&&nmm<8)mm[nmm++]=h;
 fprintf(stderr,"[boost] %s thread: above normal%s\n",who,h?", MMCSS Games":" (MMCSS unavailable)");}
