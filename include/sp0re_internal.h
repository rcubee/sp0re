#ifndef SP0RE_INTERNAL_H
#define SP0RE_INTERNAL_H

#include "sp0re.h"

extern sp0re_thread* volatile thread_running;
extern sp0re_thread* volatile thread_to_run;

// This function must be called inside context switch
void sp0re_schedule(void);

// This function must be called inside tick interrupt
void sp0re_tick_advance(void);

#endif // SP0RE_INTERNAL_H
