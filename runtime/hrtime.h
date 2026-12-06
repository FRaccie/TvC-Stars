#pragma once
/* Precise waits (hrtime.c): high-resolution waitable timer + short spin, immune to background timer throttling. */
#include <windows.h>
void hr_init(void);                       /* first thing in main: timeBeginPeriod(1) + opt out of power throttling */
double hr_now_ms(void);                   /* QPC time in ms */
void hr_wait_until(double t_ms);          /* return at QPC time t_ms (~0.05 ms late at most, spins the last 0.6 ms) */
void hr_sleep(double ms);                 /* plain sleep of ~ms (no spin), for periodic helper threads */
int hr_wait_event(HANDLE ev,double ms);    /* wait for ev or ms elapsed; 1 if ev was signalled */
void hr_boost_thread(const char*who);   /* call on the game and render threads (tvc.ini boost=0 disables) */
