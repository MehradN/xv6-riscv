#ifndef PINFO_H
#define PINFO_H

#include "types.h"
#include "param.h"

struct pinfo {
  int pid;
  int ppid;
  int state;
  uint64 sz;
  char name[PNAMESZ];
  int queue;
  int wait_ticks;
  int burst_time;
  int confidence;
};

#endif // PINFO_H
