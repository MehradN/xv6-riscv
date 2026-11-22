#include "user/user.h"
#include "pipe_semaphore.h"

int
semaphore_init(struct semaphore *s)
{
    return pipe(s->pipefd);
}

int
semaphore_signal(struct semaphore *s)
{
    char byte = 1;
    return write(s->pipefd[1], &byte, 1);
}

int
semaphore_wait(struct semaphore *s)
{
    char byte;
    return read(s->pipefd[0], &byte, 1);
}

void
semaphore_close(struct semaphore *s)
{
    close(s->pipefd[0]);
    close(s->pipefd[1]);

    s->pipefd[0] = -1;
    s->pipefd[1] = -1;
}
