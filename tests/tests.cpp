#include <iostream>
#include <gtest/gtest.h>
#include "sp0re.h"

static sp0re_thread stub_thread_running;
extern sp0re_thread* thread_running;

extern "C" void assert_handler(const char* s)
{
    std::cout << s << std::endl;
}

static void reset_thread_running()
{
    thread_running = &stub_thread_running;
    memset(thread_running, 0x00, sizeof(sp0re_thread));
}

TEST(Semaphore, Create) {
    reset_thread_running();

    sp0re_semaphore semaphore;

    sp0re_semaphore_create(&semaphore, 1);

    EXPECT_EQ(semaphore.count, 0);
    EXPECT_EQ(semaphore.count_max, 1);
}

TEST(Semaphore, Signal) {
    reset_thread_running();

    sp0re_semaphore semaphore;

    sp0re_semaphore_create(&semaphore, 1);

    sp0re_semaphore_signal(&semaphore);
    EXPECT_EQ(semaphore.count, 1);

    sp0re_semaphore_signal(&semaphore);
    EXPECT_EQ(semaphore.count, 1);
}

TEST(Semaphore, Wait) {
    reset_thread_running();

    sp0re_semaphore semaphore;

    sp0re_semaphore_create(&semaphore, 1);

    EXPECT_EQ(sp0re_semaphore_wait(&semaphore, 0), SP0RE_ERROR_TIMEOUT);
    EXPECT_EQ(semaphore.count, 0);

    sp0re_semaphore_signal(&semaphore);

    EXPECT_EQ(sp0re_semaphore_wait(&semaphore, 0), SP0RE_OK);
    EXPECT_EQ(semaphore.count, 0);

    EXPECT_EQ(sp0re_semaphore_wait(&semaphore, 0), SP0RE_ERROR_TIMEOUT);
    EXPECT_EQ(semaphore.count, 0);
}
