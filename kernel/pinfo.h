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
};

#endif // PINFO_H
