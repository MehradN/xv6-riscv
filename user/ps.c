#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/pinfo.h"
#include "user/user.h"

#define PID_LEN  11
#define SIZE_LEN 21
#define NUM_LEN  8

void
print_pinfo(struct pinfo *p)
{
  char pid[PID_LEN] = "";
  itoa(p->pid, pid, PID_LEN);
  strpad(pid, PID_LEN - 1, ' ');

  char ppid[PID_LEN] = "";
  itoa(p->ppid, ppid, PID_LEN);
  strpad(ppid, PID_LEN - 1, ' ');

  char *state;
  switch (p->state) {
  case 1:
    state = "used     ";
    break;
  case 2:
    state = "sleeping ";
    break;
  case 3:
    state = "runnable ";
    break;
  case 4:
    state = "running  ";
    break;
  case 5:
    state = "zombie   ";
    break;
  default:
    state = "???      ";
    break;
  }

  char size[SIZE_LEN] = "";
  uitoa(p->sz, size, SIZE_LEN);
  strpad(size, SIZE_LEN - 1, ' ');

  char queue[NUM_LEN] = "";
  itoa(p->queue, queue, NUM_LEN);
  strpad(queue, NUM_LEN - 1, ' ');

  char wait[NUM_LEN] = "";
  itoa(p->wait_ticks, wait, NUM_LEN);
  strpad(wait, NUM_LEN - 1, ' ');

  char burst[NUM_LEN] = "";
  itoa(p->burst_time, burst, NUM_LEN);
  strpad(burst, NUM_LEN - 1, ' ');

  char conf[NUM_LEN] = "";
  itoa(p->confidence, conf, NUM_LEN);
  strpad(conf, NUM_LEN - 1, ' ');

  printf("%s %s %s %s %s %s %s %s %s\n", pid, ppid, state, size, queue, wait, burst, conf, p->name);
}

int
main(int argc, char *argv[])
{
  int max = NPROC;
  if (argc > 1) {
    max = atoi(argv[1]);
    if (max <= 0) {
      fprintf(2, "Error: <max> has to be an integer greater than 0!\n");
      exit(-1);
      return -1; // Unreachable
    }
  }

  uint buf_size = max * sizeof(struct pinfo);
  struct pinfo *buf = malloc(buf_size);

  if (buf == 0) {
    fprintf(2, "Error: out of memory!\nUse a lower <max> and try again!\n");
    exit(-1);
    return -1; // Unreachable
  }

  int count = getprocs(buf, max);

  if (count < 0) {
    fprintf(2, "Error: something went wrong!\n");
    free(buf);
    exit(-1);
    return -1; // Unreachable
  }

  printf("PID        PPID       STATE     SIZE                 QUEUE   WAIT    BURST   CONF    NAME\n");
  for (int i = 0; i < count; ++i)
    print_pinfo(&buf[i]);

  free(buf);
  exit(0);
}
