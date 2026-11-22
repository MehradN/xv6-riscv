#include "kernel/types.h"
#include "user/user.h"
#include "user/pipe_semaphore.h"

#define SLEEPING_C 9
#define RUNNING_C  3
#define ZOMBIE_C   3

struct test {
    const char* name;
    char** args;
};

char* test1[] = { "ps", 0 };
char* test2[] = { "ps", "5", 0 };
char* test3[] = { "ps", "-2", 0 };
const int test_count = 3;
const struct test tests[] = {
    { "Simple test", test1 },
    { "Cut-off test", test2 },
    { "Invalid arg test", test3 },
};

int
branch()
{
    int pid = fork();

    if (pid < 0) {
        fprintf(2, "Error: fork() failed!\n");
        exit(-1);
    }
    
    return pid;
}

#define BRANCH if (branch() == 0)

void
run_tests()
{
    for (int i = 0; i < test_count; ++i) {
        const struct test* t = &tests[i];
        
        printf("> Running test %d/%d: %s ( ", i + 1, test_count, t->name);
        for (char** arg = t->args; *arg != 0; ++arg)
            printf("%s ", *arg);
        printf(")\n");

        BRANCH {
            exec(t->args[0], t->args);
            fprintf(2, "Error: exec ps failed\n");
            exit(1);
        }

        wait(0);
    }
}

int
main(int argc, char *argv[])
{
    struct semaphore sleep;
    struct semaphore done;

    if (semaphore_init(&sleep) < 0 ||
        semaphore_init(&done) < 0) {
        fprintf(2, "Error: semaphore initialization failed\n");
        exit(1);
    }

    // sleeping
    for (int i = 0; i < SLEEPING_C; ++i) {
        BRANCH {
            semaphore_wait(&sleep);

            semaphore_close(&sleep);
            semaphore_close(&done);
            exit(0);
        }
    }

    // zombie
    for (int i = 0; i < ZOMBIE_C; ++i) {
        BRANCH {
            semaphore_close(&sleep);
            semaphore_close(&done);
            exit(0);
        }
    }

    // runnable / running
    int running_pids[RUNNING_C];
    for (int i = 0; i < RUNNING_C; ++i) {
        running_pids[i] = branch();
        if (running_pids[i] == 0) {
            semaphore_close(&sleep);
            semaphore_close(&done);

            volatile uint _ = 0;
            while (1)
                ++_;
            (void)_;
        }
    }

    pause(15);

    BRANCH {
        run_tests();
        semaphore_signal(&done);

        semaphore_close(&done);
        semaphore_close(&sleep);
        exit(0);
    }

    semaphore_wait(&done);

    for (int i = 0; i < SLEEPING_C; ++i)
        semaphore_signal(&sleep);

    semaphore_close(&sleep);
    semaphore_close(&done);

    for (int i = 0; i < RUNNING_C; ++i)
        kill(running_pids[i]);

    while (wait(0) >= 0);
    exit(0);
}
