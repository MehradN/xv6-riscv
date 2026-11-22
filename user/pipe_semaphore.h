#ifndef PIPE_SEMAPHORE_H
#define PIPE_SEMAPHORE_H

struct semaphore {
    int pipefd[2];
};

int semaphore_init(struct semaphore *s);

int semaphore_signal(struct semaphore *s);

int semaphore_wait(struct semaphore *s);

void semaphore_close(struct semaphore *s);

#endif // PIPE_SEMAPHORE_H
