//
// Created by rezaamanlou on 12/9/26.
//


#include "kernel/types.h"
#include "user/user.h"

static volatile int sink;

struct result {
  int pid;
  int nice;
  int count;
};

int
main(int argc, char *argv[])
{
  printf("=== Test 1: setnice validation ===\n");
  if (setnice(getpid(), -21) == -1 && setnice(getpid(), 20) == -1 && setnice(99999, 0) == -1) {
    printf("Invalid setnice args properly rejected.\n");
  } else {
    printf("ERROR: invalid setnice args were accepted!\n");
  }

  printf("\n=== Test 2: CPU-bound fairness (nice=0 vs nice=5 for 300 ticks) ===\n");
  int pfd[2];
  if (pipe(pfd) < 0) {
    printf("pipe failed\n");
    exit(1);
  }

  int nices[2] = {0, 5};
  int duration = 300;
  int start = uptime();

  for (int i = 0; i < 2; i++) {
    int pid = fork();
    if (pid == 0) {
      close(pfd[0]);
      setnice(getpid(), nices[i]);
      int count = 0;
      while (uptime() - start < duration) {
        for (int k = 0; k < 10000; k++) {
          sink += k;
        }
        count++;
      }
      struct result r;
      r.pid = getpid();
      r.nice = nices[i];
      r.count = count;
      write(pfd[1], &r, sizeof(r));
      close(pfd[1]);
      exit(0);
    } else {
      setnice(pid, nices[i]);
    }
  }

  close(pfd[1]);
  struct result res[2];
  for (int i = 0; i < 2; i++) {
    read(pfd[0], &res[i], sizeof(res[i]));
  }
  close(pfd[0]);

  wait(0);
  wait(0);

  int c0 = 0, c5 = 0;
  for (int i = 0; i < 2; i++) {
    printf("child pid=%d nice=%d -> work_units=%d\n",
           res[i].pid, res[i].nice, res[i].count);
    if (res[i].nice == 0)
      c0 = res[i].count;
    else
      c5 = res[i].count;
  }

  if (c5 > 0) {
    int ratio_x100 = (int)(((uint64)c0 * 100) / (uint64)c5);
    printf("Ratio (nice=0 / nice=5) = %d.%d%d (expected ~3.06 under CFS, ~1.00 under RR)\n",
           ratio_x100 / 100, (ratio_x100 / 10) % 10, ratio_x100 % 10);
  }

  printf("=== cfstest finished ===\n");
  exit(0);
}
