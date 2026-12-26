#ifndef SP0RE_ARCH_H
#define SP0RE_ARCH_H

#include <stdint.h>
#include <stddef.h>
#include "sp0re_conf_internal.h"

#define SP0RE_DISABLE_IRQ() (void)0
#define SP0RE_ENABLE_IRQ() (void)0

#define SP0RE_ENTER_CRITICAL(primask) (void)0
#define SP0RE_EXIT_CRITICAL(primask) (void)0

static inline void sp0re_arch_default_idle_thread_func(void*)
{
    while (1) {

    }
}

static inline void sp0re_arch_init()
{

}

static inline void* sp0re_arch_thread_init_stack(
    void* func_ptr,
    void* func_arg,
    void* stack_buf,
    uint32_t stack_buf_capacity
)
{
    return NULL;
}

// Note: Triggers PendSV to schedule the execution of the threads.
static inline void sp0re_arch_reschedule()
{

}

#endif // SP0RE_ARCH_H
