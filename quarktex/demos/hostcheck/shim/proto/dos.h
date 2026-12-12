#pragma once
#include <stdio.h>
#include <stdarg.h>
static inline long Output(void) { return 1; }
/* VPrintf: RawDoFmt with long arguments */
#define VPrintf(f, a) ((void) 0)
static inline void DateStamp(struct DateStamp *d) { d->ds_Days = d->ds_Minute = d->ds_Tick = 0; }
static inline void Delay(long t) { }
