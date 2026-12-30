#include "sp0re.h"
#include "sp0re_arch.h"
#include <stddef.h>

static volatile sp0re_tick g_tick = 0U;

static sp0re_thread* threads[SP0RE_CONF_MAX_THREAD_COUNT];
static uint8_t thread_count;

sp0re_thread* volatile thread_running;
sp0re_thread* volatile thread_to_run;

static sp0re_thread idle_thread;
_Alignas(8) static uint8_t idle_thread_stack[SP0RE_CONF_IDLE_THREAD_STACK_CAPACITY];

static sp0re_mutex mutexes[SP0RE_CONF_MAX_MUTEX_COUNT];
static uint8_t mutex_count;

#ifdef SP0RE_USING_DEFAULT_IDLE_THREAD_FUNC
// Note: Definition of default idle thread function.
static void sp0re_default_idle_thread_func(void*)
{
    sp0re_arch_default_idle_thread_func(NULL);
}
#else
// Note: Forward declaration of the user-provided idle thread function.
void SP0RE_CONF_IDLE_THREAD_FUNC(void*);
#endif // SP0RE_USING_DEFAULT_IDLE_THREAD_FUNC

static void sp0re_thread_init(
    sp0re_thread* thread,
    sp0re_thread_priority priority,
    sp0re_thread_func_ptr func_ptr,
    void* func_arg,
    void* stack_buf,
    uint32_t stack_buf_capacity
)
{
    SP0RE_ASSERT(thread != NULL);
    SP0RE_ASSERT(func_ptr != NULL);
    SP0RE_ASSERT(stack_buf != NULL);
    SP0RE_ASSERT(stack_buf_capacity > 0U); // TODO: Calculate the minimal stack buffer capacity which makes sense.

    uint32_t* sp = (uint32_t*)sp0re_arch_thread_init_stack(
        func_ptr,
        func_arg,
        stack_buf,
        stack_buf_capacity
    );

    thread->sp = sp;

    thread->base_priority = priority;
    thread->priority = priority;

    thread->tick_to_wake_at = 0U;

    thread->blocked_on = NULL;
}

static void sp0re_init()
{
    sp0re_thread_init(
        &idle_thread,
        SP0RE_THREAD_PRIORITY_LOWEST,
        SP0RE_CONF_IDLE_THREAD_FUNC,
        NULL,
        idle_thread_stack,
        SP0RE_CONF_IDLE_THREAD_STACK_CAPACITY
    );

    sp0re_arch_init();
}

/* Note: Selects the thread to run.
 * This function is meant to be called inside PendSV, not before it.
 * The main purpose of enforcing this behavior reducing the number
 * of times the schedulee algorithm runs in situations where multiple
 * higher-priority interrupts use APIs which need to trigger the reschedule.
 */
__attribute__((used))
void sp0re_schedule()
{
    // Note: This section accesses scheduler shared state.

    thread_to_run = NULL;

    for (uint8_t thread_index = 0; thread_index < thread_count; ++thread_index) {
        sp0re_thread* thread = threads[thread_index];

        if (thread->tick_to_wake_at > g_tick) {
            // Note: Thread shoud sleep.
            continue;
        }

        if ((thread_to_run == NULL) || (thread->priority > thread_to_run->priority)) {
            thread_to_run = thread;
        }
    }

    if (thread_to_run == NULL) {
        thread_to_run = &idle_thread;
    }
}

/* Note: This method should be called inside critical section.
 * Wakes the thread and cancels blocking on a synchronization primitive.
 * TODO: Rename to something like prepare_for_wake?
 */
static inline void sp0re_thread_wake(sp0re_thread* thread)
{
    // Note: Access is not atomic.
    thread->tick_to_wake_at = g_tick;

    // Note: Stop blocking on any synchronization primitive.
    thread->blocked_on = NULL;
}

static inline void sp0re_thread_block_on_sync_prim(sp0re_thread* thread, void* sync_prim, sp0re_tick ticks)
{
    thread->tick_to_wake_at = ticks == SP0RE_TICK_MAX ? ticks : g_tick + ticks;
    thread->blocked_on = sync_prim;
}

// Note: Get the thread with the highest priority blocked on a given synchronization primitive.
static sp0re_thread* sp0re_get_highest_priority_waiter(void* sync_prim)
{
    sp0re_thread* highest_priority_waiter = NULL;

    for (uint8_t thread_index = 0U; thread_index < thread_count; ++thread_index) {
        sp0re_thread* thread = threads[thread_index];

        if (thread->blocked_on != sync_prim) {
            continue;
        }

        if ((highest_priority_waiter == NULL) ||
            (thread->priority > highest_priority_waiter->priority)) {
            highest_priority_waiter = thread;
        }
    }

    return highest_priority_waiter;
}

static void sp0re_recalculate_inherited_priority(sp0re_thread* thread);

static bool sp0re_is_sync_prim_mutex(void *sync_prim)
{
    return ((sp0re_mutex*)sync_prim >= mutexes) && ((sp0re_mutex*)sync_prim < (mutexes + mutex_count));
}

void sp0re_tick_advance()
{
    SP0RE_DISABLE_IRQ();

    // Note: Access is not atomic
    ++g_tick;

    // Note: Handle timeouts. // TODO: Waking up and timeout are handled in different places - change it?
    for (uint8_t thread_index = 0; thread_index < thread_count; ++thread_index) {
        sp0re_thread* thread = threads[thread_index];

        if (thread->tick_to_wake_at > g_tick || thread->blocked_on == NULL) {
            continue;
        }

        if (sp0re_is_sync_prim_mutex(thread->blocked_on)) {
            // Recalculate the inherited priority for the mutex owner.

            sp0re_thread* mutex_owner = ((sp0re_mutex*)thread->blocked_on)->owner;

            // This thread must be not blocked on the mutex while recalculating
            // the inherited priority for the mutex owner.
            thread->blocked_on = NULL;

            // The mutex owner could have its priority increased by this thread,
            // so priority recalculation is needed.
            sp0re_recalculate_inherited_priority(mutex_owner);
        } else {
            thread->blocked_on = NULL;
        }
    }

    SP0RE_ENABLE_IRQ();

    // TODO: Track the smallest tick_to_wake_at to reduce unnecessary reschedules.
    sp0re_reschedule();
}

void sp0re_thread_create(
    sp0re_thread* thread,
    sp0re_thread_priority priority,
    sp0re_thread_func_ptr func_ptr,
    void* func_arg,
    void* stack_buf,
    uint32_t stack_buf_capacity
)
{
    SP0RE_ASSERT(thread_count < SP0RE_CONF_MAX_THREAD_COUNT);

    sp0re_thread_init(
        thread,
        priority,
        func_ptr,
        func_arg,
        stack_buf,
        stack_buf_capacity
    );

    threads[thread_count++] = thread;
}

void sp0re_thread_destroy(sp0re_thread* thread)
{
    if (thread == NULL) {
        thread = thread_running;
    }

    SP0RE_ASSERT(thread != &idle_thread);
    SP0RE_ASSERT(thread->blocked_on == NULL); // TODO: Release resources automatically?

    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    // Note: Remove the thread from the global threads array.
    for (uint8_t thread_index = 0U; thread_index < thread_count; ++thread_index) {
        if (threads[thread_index] == thread) {
            threads[thread_index] = threads[--thread_count];

            break;
        }

        // Note: Assert if the thread was not found in the global threads array.
        SP0RE_ASSERT(thread_index != (thread_count - 1));
    }

    // Note: If the thread being destroyed is the thread running.
    if (thread == thread_running) {
        thread_running = NULL;

        sp0re_reschedule();
    }

    SP0RE_EXIT_CRITICAL(primask);
}

void sp0re_start()
{
    sp0re_init();

    sp0re_reschedule();
}

void sp0re_reschedule()
{
    sp0re_arch_reschedule();
}

sp0re_tick sp0re_get_tick()
{
    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    // Note: Access is not atomic.
    sp0re_tick tick = g_tick;

    SP0RE_EXIT_CRITICAL(primask);

    return tick;
}

void sp0re_sleep(sp0re_tick ticks)
{
    sp0re_sleep_until(sp0re_get_tick() + ticks);
}

void sp0re_sleep_until(sp0re_tick tick)
{
    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    // Note: Access is not atomic.
    thread_running->tick_to_wake_at = tick;

    SP0RE_EXIT_CRITICAL(primask);

    // Note: Schedule another thread to run
    sp0re_reschedule();
}

void sp0re_wake(sp0re_thread* thread)
{
    SP0RE_ASSERT(thread != NULL);

    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    sp0re_thread_wake(thread);

    // Reschedule if the thread woken up has higher priority than the tread running.
    if (thread->priority > thread_running->priority) {
        sp0re_reschedule();
    }

    SP0RE_EXIT_CRITICAL(primask);
}

void sp0re_semaphore_create(sp0re_semaphore* semaphore, uint8_t max_count)
{
    SP0RE_ASSERT(semaphore != NULL);

    semaphore->count = 0U;
    semaphore->count_max = max_count;
}

sp0re_error sp0re_semaphore_wait(sp0re_semaphore* semaphore, sp0re_tick ticks)
{
    SP0RE_ASSERT(semaphore != NULL);

    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    if (semaphore->count) {
        --semaphore->count;

        SP0RE_EXIT_CRITICAL(primask);

        return SP0RE_OK;
    }

    if (ticks != 0U) {
        sp0re_thread_block_on_sync_prim(thread_running, semaphore, ticks);
    }

    thread_running->semaphore_acquired = false;

    if (ticks != 0U) {
        // Note: Wait for the signal or timeout.
        // The reschedule must occur before evaluating the mutex->owner or thread_running.
        sp0re_reschedule();
    }

    // TODO: Makes no sense to leave primask = 1, breaks the logic below
    SP0RE_EXIT_CRITICAL(primask);

    return thread_running->semaphore_acquired ? SP0RE_OK : SP0RE_ERROR_TIMEOUT;
}

void sp0re_semaphore_signal(sp0re_semaphore* semaphore)
{
    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    sp0re_thread* thread_to_wake = sp0re_get_highest_priority_waiter(semaphore);

    if (thread_to_wake) {
        thread_to_wake->semaphore_acquired = true;

        sp0re_thread_wake(thread_to_wake);

        // Reschedule if the thread blocked on the semaphore has higher priority than the tread running.
        if (thread_to_wake->priority > thread_running->priority) {
            sp0re_reschedule();
        }
    }
    else if (semaphore->count < semaphore->count_max) {
        ++(semaphore->count);
    }

    SP0RE_EXIT_CRITICAL(primask);
}

sp0re_mutex* sp0re_mutex_create()
{
    SP0RE_ASSERT(mutex_count < SP0RE_CONF_MAX_MUTEX_COUNT);

    sp0re_mutex* mutex = mutexes + mutex_count++;

    mutex->owner = NULL;

    return mutex;
}

sp0re_error sp0re_mutex_lock(sp0re_mutex* mutex, sp0re_tick ticks)
{
    SP0RE_ASSERT(mutex != NULL);

    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    if (mutex->owner == NULL) {
        /* Mutex is unlocked. */

        mutex->owner = thread_running;

        SP0RE_EXIT_CRITICAL(primask);

        return SP0RE_OK;
    }

    /* Mutex is locked. */

    if (ticks == 0U) {
        SP0RE_EXIT_CRITICAL(primask);

        return SP0RE_ERROR_TIMEOUT;
    }

    // Note: Block on the mutex.
    sp0re_thread_block_on_sync_prim(thread_running, mutex, ticks);

    // Note: Priority inheritance protocol.
    sp0re_thread* mutex_owner = mutex->owner;
    if (thread_running->priority > mutex_owner->priority) {
        sp0re_recalculate_inherited_priority(mutex_owner);
    }

    // The reschedule must occur before evaluating the mutex->owner or thread_running.
    sp0re_reschedule();

    // TODO: It makes no sense to exit with interrupts disabled (primask = 1)
    SP0RE_EXIT_CRITICAL(primask);

    return mutex->owner == thread_running ? SP0RE_OK : SP0RE_ERROR_TIMEOUT;
}

static void sp0re_recalculate_inherited_priority(sp0re_thread* thread)
{
    while (thread) {
        sp0re_thread_priority priority = thread->base_priority;

        for (sp0re_mutex* mutex = mutexes; mutex < mutexes + mutex_count; ++mutex) {
            if (mutex->owner != thread) {
                continue;
            }

            sp0re_thread* highest_priority_waiter = sp0re_get_highest_priority_waiter(mutex);
            if (highest_priority_waiter == NULL) {
                continue;
            }

            if (highest_priority_waiter->priority > priority) {
                priority = highest_priority_waiter->priority;
            }
        }

        bool priority_changed = thread->priority != priority;
        thread->priority = priority;

        // If the thread is blocked on on a mutex and its priority has changed,
        // the mutex owner may need to have its priority changed, too.
        if (sp0re_is_sync_prim_mutex(thread->blocked_on) && priority_changed) {
            thread = ((sp0re_mutex*)thread->blocked_on)->owner;
        }
        else {
            thread = NULL;
        }
    }
}

void sp0re_mutex_unlock(sp0re_mutex* mutex)
{
    SP0RE_ASSERT(mutex);
    SP0RE_ASSERT(mutex->owner == thread_running);

    uint32_t primask;
    SP0RE_ENTER_CRITICAL(primask);

    mutex->owner = NULL;

    sp0re_thread_priority priority_before = thread_running->priority;
    sp0re_recalculate_inherited_priority(thread_running);
    sp0re_thread_priority priority_after = thread_running->priority;

    // Pass the mutex ownership.
    sp0re_thread* highest_priority_waiter = sp0re_get_highest_priority_waiter(mutex);
    if (highest_priority_waiter != NULL) {
        mutex->owner = highest_priority_waiter;

        sp0re_thread_wake(highest_priority_waiter);
    }

    // Reschedule on lowering the priority of the thread running (important for PIP).
    if (priority_after < priority_before) {
        sp0re_reschedule();
    }

    SP0RE_EXIT_CRITICAL(primask);
}
