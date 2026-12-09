//
// Created by rezaamanlou on 12/9/26.
//


#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/pinfo.h"
#include "user/user.h"

static struct pinfo pbuf[NPROC];

int
get_proc_info(int target_pid, struct pinfo *out)
{
  int n = getprocs(pbuf, NPROC);
  if (n < 0)
    return -1;
  for (int i = 0; i < n; i++) {
    if (pbuf[i].pid == target_pid) {
      *out = pbuf[i];
      return 0;
    }
  }
  return -1;
}

static volatile int sink;

void
busy_work(int iters)
{
  for (int i = 0; i < iters; i++) {
    sink += i;
  }
}


int
main(int argc, char *argv[])
{
  struct pinfo info;

  printf("=== Test 1: Initial queue & setburst ===\n");
  if (get_proc_info(getpid(), &info) == 0) {
    printf("mlfqtest (pid=%d): queue=%d, burst=%d, conf=%d\n",
           info.pid, info.queue, info.burst_time, info.confidence);
  }

  if (setburst(getpid(), 10, 80) == 0 && get_proc_info(getpid(), &info) == 0) {
    printf("After setburst(10, 80): burst=%d, conf=%d\n",
           info.burst_time, info.confidence);
  }

  if (setburst(getpid(), -1, 50) == -1 && setburst(getpid(), 5, 150) == -1) {
    printf("Invalid setburst args properly rejected.\n");
  }

  printf("\n=== Test 2 & 3: Aging (Q3 -> Q2) & Approx SJF in Q2 ===\n");
  printf("Running blocker in Q3 for ~850 ticks (please wait ~8-10s)...\n");

  int pid_blocker = fork();
  if (pid_blocker == 0) {
    int start = uptime();
    while (uptime() - start < 850) {
      busy_work(10000);
    }
    printf("[blocker] done after %d ticks\n", uptime() - start);
    exit(0);
  }

  int pid_short = fork();
  if (pid_short == 0) {
    setburst(getpid(), 2, 85);
    busy_work(20000000);
    struct pinfo me;
    get_proc_info(getpid(), &me);
    printf("[short_job] pid=%d queue=%d burst=%d conf=%d finished at tick=%d\n",
           me.pid, me.queue, me.burst_time, me.confidence, uptime());
    exit(0);
  }

  int pid_long = fork();
  if (pid_long == 0) {
    setburst(getpid(), 100, 85);
    busy_work(20000000);
    struct pinfo me;
    get_proc_info(getpid(), &me);
    printf("[long_job]  pid=%d queue=%d burst=%d conf=%d finished at tick=%d\n",
           me.pid, me.queue, me.burst_time, me.confidence, uptime());
    exit(0);
  }

  wait(0);
  wait(0);
  wait(0);

  printf("\n=== mlfqtest finished ===\n");
  exit(0);
}
