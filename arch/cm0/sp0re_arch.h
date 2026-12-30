#ifndef SP0RE_ARCH_H
#define SP0RE_ARCH_H

#include <stdint.h>
#include <stddef.h>
#include "sp0re_internal.h"
#include "sp0re_conf_internal.h"

#define SP0RE_DISABLE_IRQ() asm volatile("CPSID i")
#define SP0RE_ENABLE_IRQ() asm volatile("CPSIE i")

// This macro also acts as a compiler barrier because of the "memory" clobber.
#define SP0RE_ENTER_CRITICAL(primask) \
    asm volatile( \
        "MRS %0, primask\n\t" \
        "CPSID i\n\t" \
        : /* outputs */ "=r" (primask) \
        : /* inputs */ \
        : /* clobbers */ "memory" \
    )

// This macro also acts as a compiler barrier because of the "memory" clobber.
#define SP0RE_EXIT_CRITICAL(primask) \
    asm volatile( \
        "MSR primask, %0\n\t" \
        : /* outputs */ \
        : /* inputs */ "r" (primask) \
        : /* clobbers */ "memory" \
    )

#define SCB_ICSR            0xE000ED04U
#define SCB_ICSR_PENDSVSET  (1U << 28)

#define SCB_SHPR3           0xE000ED20U
#define SCB_SHPR3_PRI_14    (0xFFU << 16)
#define SCB_SHPR3_PRI_15    (0xFFU << 24)

#define SYSTICK_CSR             0xE000E010U
#define SYSTICK_CSR_ENABLE      (1U << 0)
#define SYSTICK_CSR_TICKINT     (1U << 1)
#define SYSTICK_CSR_CLKSOURCE   (1U << 2)

#define SYSTICK_RVR         0xE000E014U
#define SYSTICK_RVR_RELOAD  0xFFFFFFU

#define SYSTICK_CVR 0xE000E018U

#define SYSTICK_RVR_RELOAD_VALUE ((SP0RE_CONF_CORE_CLK_HZ / SP0RE_CONF_TICK_RATE_HZ) - 1U)
_Static_assert((SYSTICK_RVR_RELOAD_VALUE >= 0x00000001U && SYSTICK_RVR_RELOAD_VALUE <= 0x00FFFFFFU), "SysTick RVR RELOAD value is out of range.");

__attribute__((naked))
static inline void sp0re_arch_default_idle_thread_func(void*)
{
    asm volatile(
        "thread_idle_func_loop:\n\t"
        "WFI\n\t"
        "B thread_idle_func_loop\n\t"
    );
}

static inline void sp0re_arch_init()
{
    // Set PendSV and SysTick system handler priority to the lowest possible.
    *(volatile uint32_t*)SCB_SHPR3 |= SCB_SHPR3_PRI_14 | SCB_SHPR3_PRI_15;

    *(volatile uint32_t*)SYSTICK_RVR = SYSTICK_RVR_RELOAD_VALUE;
    *(volatile uint32_t*)SYSTICK_CVR = 0U;
    *(volatile uint32_t*)SYSTICK_CSR = SYSTICK_CSR_ENABLE | SYSTICK_CSR_TICKINT | SYSTICK_CSR_CLKSOURCE;
}

static inline void* sp0re_arch_thread_init_stack(
    void* func_ptr,
    void* func_arg,
    void* stack_buf,
    uint32_t stack_buf_capacity
)
{
    /* Note:
     * In ARM Cortex-M0/M0+:
     * 1. The stack grows downward (full-descending allocation model)
     * 2. Pushing stores the register value at the newly decremented address (SP - 4)
     */

#ifdef DEBUG
    // Prefill the stack buffer with reset value.
    for (uint8_t* sp = (uint8_t*)stack_buf; sp < (uint8_t*)stack_buf + stack_buf_capacity; ++sp) {
        *sp = 0x5A;
    }
#endif

    // Stack pointer has to be 8 byte-aligned (round down if necessary).
    uint32_t* sp = (uint32_t*)(((uint32_t)stack_buf + stack_buf_capacity) & (~0x07U));

    /* Note: Cortex™-M0+ Devices, Generic User Guide, 2.3.6 Exception entry and return
     * On exception entry, the following registers are pushed onto the stack:
     * xPSR, PC, LR, R12, R3, R2, R1, R0
     */

    /* These registers are pushed by hardware on exception entry (stacking). */
    *(--sp) = 1U << 24; // PSR
    *(--sp) = (uint32_t)func_ptr; // PC (R15)
    *(--sp) = 0x0000000EU; // LR (R14)
    *(--sp) = 0x0000000CU; // R12
    *(--sp) = 0x00000003U; // R3
    *(--sp) = 0x00000002U; // R2
    *(--sp) = 0x00000001U; // R1
    *(--sp) = (uint32_t)func_arg; // R0 (AAPCS states that the first function argument should be put into R0)

    /* These registers are NOT pushed by hardware on exception entry. */
    *(--sp) = 0x0000000BU; // R11
    *(--sp) = 0x0000000AU; // R10
    *(--sp) = 0x00000009U; // R9
    *(--sp) = 0x00000008U; // R8
    *(--sp) = 0x00000007U; // R7
    *(--sp) = 0x00000006U; // R6
    *(--sp) = 0x00000005U; // R5
    *(--sp) = 0x00000004U; // R4

    return sp;
}

// Note: Triggers PendSV to schedule the execution of the threads.
static inline void sp0re_arch_reschedule()
{
    *(volatile uint32_t*)SCB_ICSR |= SCB_ICSR_PENDSVSET;
}

// Note: Performs the context switch.
__attribute__((naked))
void PendSV_Handler(void)
{
    // Note: This is a critical section which accesses the scheduler state.

    asm volatile (
        // TODO: Use UAL.
        // TODO: Modify the sequence so that only necessary parts of the context switch are inside critical section (does saving/restoring have to be?)
        // TODO: Early exit on thread_to_run = thread_running.
        "CPSID i\n\t" // Disable interrupts

        "BL sp0re_schedule\n\t" // Select the thread to run.

        /* if (thread_running) { */
        "LDR r0, =thread_running\n\t" // r0 holds &thread_running
        "LDR r1, [r0]\n\t" // r1 holds thread_running
        "CMP r1, #0\n\t"
        "BEQ thread_not_running\n\t"

        /* Note: Push r4-r11 to the thread's stack */

        "MRS r3, psp\n\t" // r3 holds psp

        "SUB r3, #32\n\t" // Note: Reserve space for {r4-r11}

        "STMIA r3!, {r4-r7}\n\t" // Note: Push {r4-r7}

        "MOV r4, r8\n\t"
        "MOV r5, r9\n\t"
        "MOV r6, r10\n\t"
        "MOV r7, r11\n\t"

        "STMIA r3!, {r4-r7}\n\t" // Note: Push {r8-r11}

        "SUB r3, #32\n\t"

        /* thread_running->sp = psp; */

        "STR r3, [r1, %[offsetof_sp]]\n\t"

        /* } */

        "thread_not_running:\n\t"

        /* thread_running = thread_to_run; */

        "LDR r1, =thread_to_run\n\t" // r1 holds &thread_to_run
        "LDR r2, [r1]\n\t" // r2 holds thread_to_run
        "STR r2, [r0]\n\t"

        /* psp = thread_to_run->sp */

        "LDR r0, [r2, %[offsetof_sp]]\n\t" // r0 holds thread_to_run->sp

        "ADD r0, #16\n\t"

        "LDMIA r0!, {r4-r7}\n\t" // Note: Pop {r8-r11}
        "MOV r8, r4 \n\t"
        "MOV r9, r5 \n\t"
        "MOV r10, r6 \n\t"
        "MOV r11, r7 \n\t"

        "SUB r0, #32\n\t"

        "LDMIA r0!, {r4-r7}\n\t" // Note: Pop {r4-r7}

        "ADD r0, #16\n\t"

        "MSR psp, r0\n\t"

        /* Note: Hardware will pop the remaining registers from the thread's stack using process stack pointer. */

        "CPSIE i\n\t" // Enable interrupts

        /* Note: Return to thread mode, use process stack pointer. */

        "LDR r0, =0xFFFFFFFD\n\t"
        "BX r0"

        : /* outputs */
        : /* inputs */      [offsetof_sp] "i" (offsetof(sp0re_thread, sp))
        : /* clobbers */    "memory" // TODO: Add other clobbers?
    );
}

void SysTick_Handler()
{
    sp0re_tick_advance();
}

#endif // SP0RE_ARCH_H
