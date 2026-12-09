#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "pinfo.h"

struct cpu cpus[NCPU];

struct proc proc[NPROC];

struct proc *initproc;

int nextpid = 1;
struct spinlock pid_lock;
struct spinlock cfs_lock;
uint64 cfs_min_vruntime = 0;
static uint64 nice_to_weight(int nice);

extern void forkret(void);
static void freeproc(struct proc *p);

extern char trampoline[]; // trampoline.S
extern uint ticks;

// helps ensure that wakeups of wait()ing
// parents are not lost. helps obey the
// memory model when using p->parent.
// must be acquired before any p->lock.
struct spinlock wait_lock;

#ifdef SCHEDULER_MLFQ
struct spinlock mlfq_lock;
static uint64 lcg_state = 123456789ULL;
static int rr_last_idx = NPROC - 1;

static int
lcg_rand100(void)
{
  acquire(&mlfq_lock);
  // LCG: x_{n+1} = (a * x_n + c) mod m, with m = 2^32 (Numerical Recipes params)
  lcg_state = (1664525ULL * lcg_state + 1013904223ULL) & 0xFFFFFFFFULL;
  int r = (int)((lcg_state >> 16) % 100);
  release(&mlfq_lock);
  return r;
}
#endif

// Allocate a page for each process's kernel stack.
// Map it high in memory, followed by an invalid
// guard page.
void
proc_mapstacks(pagetable_t kpgtbl)
{
  struct proc *p;

  for (p = proc; p < &proc[NPROC]; p++) {
    char *pa = kalloc();
    if (pa == 0)
      panic("kalloc");
    uint64 va = KSTACK((int)(p - proc));
    kvmmap(kpgtbl, va, (uint64)pa, PGSIZE, PTE_R | PTE_W);
  }
}

// initialize the proc table.
void
procinit(void)
{
  struct proc *p;

  initlock(&pid_lock, "nextpid");
  initlock(&wait_lock, "wait_lock");
#ifdef SCHEDULER_MLFQ
  initlock(&mlfq_lock, "mlfq_lock");
  initlock(&cfs_lock, "cfs_lock");

#endif
  for (p = proc; p < &proc[NPROC]; p++) {
    initlock(&p->lock, "proc");
    p->state = UNUSED;
    p->kstack = KSTACK((int)(p - proc));
  }
}

// Must be called with interrupts disabled,
// to prevent race with process being moved
// to a different CPU.
int
cpuid()
{
  int id = r_tp();
  return id;
}

// Return this CPU's cpu struct.
// Interrupts must be disabled.
struct cpu *
mycpu(void)
{
  int id = cpuid();
  struct cpu *c = &cpus[id];
  return c;
}

// Return the current struct proc *, or zero if none.
struct proc *
myproc(void)
{
  push_off();
  struct cpu *c = mycpu();
  struct proc *p = c->proc;
  pop_off();
  return p;
}

int
allocpid()
{
  int pid;

  acquire(&pid_lock);
  pid = nextpid;
  nextpid = nextpid + 1;
  release(&pid_lock);

  return pid;
}

// Look in the process table for an UNUSED proc.
// If found, initialize state required to run in the kernel,
// and return with p->lock held.
// If there are no free procs, or a memory allocation fails, return 0.
static struct proc *
allocproc(void)
{
  struct proc *p;

  for (p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state == UNUSED) {
      goto found;
    } else {
      release(&p->lock);
    }
  }
  return 0;

found:
  p->pid = allocpid();
  p->state = USED;
  p->queue = 3;
  p->queue_enter_time = ticks;
  p->wait_ticks = 0;
  p->burst_time = 2;
  p->confidence = 50;
  p->quantum_ticks = 0;
  p->nice = 0;
  p->weight = nice_to_weight(0);
  acquire(&cfs_lock);
  p->vruntime = cfs_min_vruntime;
  release(&cfs_lock);
  p->cfs_ticks = 0;
  p->cfs_slice = CFS_MIN_GRAN;

  // Allocate a trapframe page.
  if ((p->trapframe = (struct trapframe *)kalloc()) == 0) {
    freeproc(p);
    release(&p->lock);
    return 0;
  }

  // An empty user page table.
  p->pagetable = proc_pagetable(p);
  if (p->pagetable == 0) {
    freeproc(p);
    release(&p->lock);
    return 0;
  }

  // Set up new context to start executing at forkret,
  // which returns to user space.
  memset(&p->context, 0, sizeof(p->context));
  p->context.ra = (uint64)forkret;
  p->context.sp = p->kstack + PGSIZE;

  return p;
}

// free a proc structure and the data hanging from it,
// including user pages.
// p->lock must be held.
static void
freeproc(struct proc *p)
{
  if (p->trapframe)
    kfree((void *)p->trapframe);
  p->trapframe = 0;
  if (p->pagetable)
    proc_freepagetable(p->pagetable, p->sz);
  p->pagetable = 0;
  p->sz = 0;
  p->pid = 0;
  p->name[0] = 0;
  p->chan = 0;
  p->killed = 0;
  p->xstate = 0;
  p->state = UNUSED;
}

// Create a user page table for a given process, with no user memory,
// but with trampoline and trapframe pages.
pagetable_t
proc_pagetable(struct proc *p)
{
  pagetable_t pagetable;

  // An empty page table.
  pagetable = uvmcreate();
  if (pagetable == 0)
    return 0;

  // map the trampoline code (for system call return)
  // at the highest user virtual address.
  // only the supervisor uses it, on the way
  // to/from user space, so not PTE_U.
  if (mappages(pagetable, TRAMPOLINE, PGSIZE, (uint64)trampoline,
               PTE_R | PTE_X) < 0) {
    uvmfree(pagetable, 0);
    return 0;
  }

  // map the trapframe page just below the trampoline page, for
  // trampoline.S.
  if (mappages(pagetable, TRAPFRAME, PGSIZE, (uint64)(p->trapframe),
               PTE_R | PTE_W) < 0) {
    uvmunmap(pagetable, TRAMPOLINE, 1, 0);
    uvmfree(pagetable, 0);
    return 0;
  }

  return pagetable;
}

// Free a process's page table, and free the
// physical memory it refers to.
void
proc_freepagetable(pagetable_t pagetable, uint64 sz)
{
  uvmunmap(pagetable, TRAMPOLINE, 1, 0);
  uvmunmap(pagetable, TRAPFRAME, 1, 0);
  uvmfree(pagetable, sz);
}

// Set up first user process.
void
userinit(void)
{
  struct proc *p;

  p = allocproc();
  initproc = p;

  p->cwd = namei("/");

  p->queue = 1;
  p->state = RUNNABLE;

  release(&p->lock);
}

// Grow or shrink user memory by n bytes.
// Return 0 on success, -1 on failure.
int
growproc(int n)
{
  uint64 sz;
  struct proc *p = myproc();

  sz = p->sz;
  if (n > 0) {
    if (sz + n > TRAPFRAME) {
      return -1;
    }
    if ((sz = uvmalloc(p->pagetable, sz, sz + n, PTE_W)) == 0) {
      return -1;
    }
  } else if (n < 0) {
    sz = uvmdealloc(p->pagetable, sz, sz + n);
  }
  p->sz = sz;
  return 0;
}

// Create a new process, copying the parent.
// Sets up child kernel stack to return as if from fork() system call.
int
kfork(void)
{
  int i, pid;
  struct proc *np;
  struct proc *p = myproc();

  // Allocate process.
  if ((np = allocproc()) == 0) {
    return -1;
  }

  // Copy user memory from parent to child.
  if (uvmcopy(p->pagetable, np->pagetable, p->sz) < 0) {
    freeproc(np);
    release(&np->lock);
    return -1;
  }
  np->sz = p->sz;

  // copy saved user registers.
  *(np->trapframe) = *(p->trapframe);

  // Cause fork to return 0 in the child.
  np->trapframe->a0 = 0;

  // increment reference counts on open file descriptors.
  for (i = 0; i < NOFILE; i++)
    if (p->ofile[i])
      np->ofile[i] = filedup(p->ofile[i]);
  np->cwd = idup(p->cwd);

  safestrcpy(np->name, p->name, sizeof(p->name));

  pid = np->pid;

  release(&np->lock);

  acquire(&wait_lock);
  np->parent = p;
  release(&wait_lock);

  acquire(&np->lock);
  np->state = RUNNABLE;
  release(&np->lock);

  return pid;
}

// Pass p's abandoned children to init.
// Caller must hold wait_lock.
void
reparent(struct proc *p)
{
  struct proc *pp;

  for (pp = proc; pp < &proc[NPROC]; pp++) {
    if (pp->parent == p) {
      pp->parent = initproc;
      wakeup(initproc);
    }
  }
}

// Exit the current process.  Does not return.
// An exited process remains in the zombie state
// until its parent calls wait().
void
kexit(int status)
{
  struct proc *p = myproc();

  if (p == initproc)
    panic("init exiting");

  // Close all open files.
  for (int fd = 0; fd < NOFILE; fd++) {
    if (p->ofile[fd]) {
      struct file *f = p->ofile[fd];
      fileclose(f);
      p->ofile[fd] = 0;
    }
  }

  begin_op();
  iput(p->cwd);
  end_op();
  p->cwd = 0;

  acquire(&wait_lock);

  // Give any children to init.
  reparent(p);

  // Parent might be sleeping in wait().
  wakeup(p->parent);

  acquire(&p->lock);

  p->xstate = status;
  p->state = ZOMBIE;

  release(&wait_lock);

  // Jump into the scheduler, never to return.
  sched();
  panic("zombie exit");
}

// Wait for a child process to exit and return its pid.
// Return -1 if this process has no children.
int
kwait(uint64 addr)
{
  struct proc *pp;
  int havekids, pid;
  struct proc *p = myproc();

  acquire(&wait_lock);

  for (;;) {
    // Scan through table looking for exited children.
    havekids = 0;
    for (pp = proc; pp < &proc[NPROC]; pp++) {
      if (pp->parent == p) {
        // make sure the child isn't still in exit() or swtch().
        acquire(&pp->lock);

        havekids = 1;
        if (pp->state == ZOMBIE) {
          // Found one.
          pid = pp->pid;
          if (addr != 0 &&
              copyout(p->pagetable, p->sz, addr, (char *)&pp->xstate,
                      sizeof(pp->xstate)) < 0) {
            release(&pp->lock);
            release(&wait_lock);
            return -1;
          }
          pp->parent = 0;
          freeproc(pp);
          release(&pp->lock);
          release(&wait_lock);
          return pid;
        }
        release(&pp->lock);
      }
    }

    // No point waiting if we don't have any children.
    if (!havekids || killed(p)) {
      release(&wait_lock);
      return -1;
    }

    // Wait for a child to exit.
    sleep_prepare(p); //DOC: wait-sleep
    release(&wait_lock);
    sleep();
    acquire(&wait_lock);
  }
}

// Per-CPU process scheduler.
// Each CPU calls scheduler() after setting itself up.
// Scheduler never returns.  It loops, doing:
//  - choose a process to run.
//  - swtch to start running that process.
//  - eventually that process transfers control
//    via swtch back to the scheduler.


void
scheduler(void)
{
  struct proc *p;
  struct cpu *c = mycpu();

  c->proc = 0;
  for (;;) {
    intr_on();
    intr_off();

#ifdef SCHEDULER_MLFQ
    int found = 0;

    // Queue 1: Round Robin (highest priority)
    acquire(&mlfq_lock);
    int rr_start = rr_last_idx;
    release(&mlfq_lock);

    for (int k = 0; k < NPROC; k++) {
      int idx = (rr_start + 1 + k) % NPROC;
      p = &proc[idx];
      acquire(&p->lock);
      if (p->state == RUNNABLE && p->queue == 1) {
        p->state = RUNNING;
        p->wait_ticks = 0;
        p->quantum_ticks = 0;
        c->proc = p;
        swtch(&c->context, &p->context);
        c->proc = 0;
        release(&p->lock);

        acquire(&mlfq_lock);
        rr_last_idx = idx;
        release(&mlfq_lock);

        found = 1;
        break;
      }
      release(&p->lock);
    }
    if (found)
      continue;

    // Queue 2: Approximate SJF (middle priority)
    int q2_idx[NPROC];
    int q2_burst[NPROC];
    int q2_conf[NPROC];
    int q2_count = 0;

    for (int i = 0; i < NPROC; i++) {
      p = &proc[i];
      acquire(&p->lock);
      if (p->state == RUNNABLE && p->queue == 2) {
        q2_idx[q2_count] = i;
        q2_burst[q2_count] = p->burst_time;
        q2_conf[q2_count] = p->confidence;
        q2_count++;
      }
      release(&p->lock);
    }

    if (q2_count > 0) {
      // Sort Queue 2 candidates by burst_time ascending
      for (int i = 1; i < q2_count; i++) {
        int key_idx = q2_idx[i];
        int key_burst = q2_burst[i];
        int key_conf = q2_conf[i];
        int j = i - 1;
        while (j >= 0 && q2_burst[j] > key_burst) {
          q2_idx[j + 1] = q2_idx[j];
          q2_burst[j + 1] = q2_burst[j];
          q2_conf[j + 1] = q2_conf[j];
          j--;
        }
        q2_idx[j + 1] = key_idx;
        q2_burst[j + 1] = key_burst;
        q2_conf[j + 1] = key_conf;
      }

      for (int i = 0; i < q2_count; i++) {
        if (i == q2_count - 1 || lcg_rand100() <= q2_conf[i]) {
          p = &proc[q2_idx[i]];
          acquire(&p->lock);
          if (p->state == RUNNABLE && p->queue == 2) {
            p->state = RUNNING;
            p->wait_ticks = 0;
            c->proc = p;
            swtch(&c->context, &p->context);
            c->proc = 0;
            release(&p->lock);
            found = 1;
            break;
          }
          release(&p->lock);
        }
      }
    }
    if (found)
      continue;

    // Queue 3: FCFS (lowest priority)
    int best_idx = -1;
    uint best_time = 0;

    for (int i = 0; i < NPROC; i++) {
      p = &proc[i];
      acquire(&p->lock);
      if (p->state == RUNNABLE && p->queue == 3) {
        if (best_idx == -1 || p->queue_enter_time < best_time) {
          best_idx = i;
          best_time = p->queue_enter_time;
        }
      }
      release(&p->lock);
    }

    if (best_idx != -1) {
      p = &proc[best_idx];
      acquire(&p->lock);
      if (p->state == RUNNABLE && p->queue == 3) {
        p->state = RUNNING;
        p->wait_ticks = 0;
        c->proc = p;
        swtch(&c->context, &p->context);
        c->proc = 0;
        found = 1;
      }
      release(&p->lock);
    }

    if (!found) {
      asm volatile("wfi");
    }

#elif defined(SCHEDULER_CFS)

    c->proc = 0;
    for (;;) {
      intr_on();

      struct proc *best = 0;
      uint64 best_vruntime = 0;
      int best_pid = 0;
      uint64 total_weight = 0;
      uint64 min_v = ~0ULL;
      int has_active = 0;

      for (p = proc; p < &proc[NPROC]; p++) {
        acquire(&p->lock);
        if (p->state == RUNNABLE || p->state == RUNNING) {
          uint64 w = p->weight ? p->weight : 1024;
          total_weight += w;
          if (!has_active || p->vruntime < min_v) {
            min_v = p->vruntime;
            has_active = 1;
          }
          if (p->state == RUNNABLE) {
            if (best == 0 ||
                p->vruntime < best_vruntime ||
                (p->vruntime == best_vruntime && p->pid < best_pid)) {
              best = p;
              best_vruntime = p->vruntime;
              best_pid = p->pid;
                }
          }
        }
        release(&p->lock);
      }

      if (has_active) {
        acquire(&cfs_lock);
        if (min_v > cfs_min_vruntime)
          cfs_min_vruntime = min_v;
        release(&cfs_lock);
      }

      int found = 0;
      if (best != 0) {
        acquire(&best->lock);
        if (best->state == RUNNABLE) {
          uint64 w = best->weight ? best->weight : 1024;
          uint64 tw = total_weight >= w ? total_weight : w;
          uint64 slice = (CFS_LATENCY * w) / tw;
          if (slice < CFS_MIN_GRAN)
            slice = CFS_MIN_GRAN;
          best->cfs_slice = (int)slice;
          best->cfs_ticks = 0;

          best->state = RUNNING;
          c->proc = best;
          swtch(&c->context, &best->context);

          c->proc = 0;
          found = 1;
        }
        release(&best->lock);
      }

      if (found == 0) {
        asm volatile("wfi");
      }
    }

#else
    int found = 0;
    for (p = proc; p < &proc[NPROC]; p++) {
      acquire(&p->lock);
      if (p->state == RUNNABLE) {
        p->state = RUNNING;
        c->proc = p;
        swtch(&c->context, &p->context);
        c->proc = 0;
        found = 1;
      }
      release(&p->lock);
    }
    if (found == 0) {
      asm volatile("wfi");
    }
#endif
  }
}


// Switch to scheduler.  Must hold only p->lock
// and have changed proc->state. Saves and restores
// intena because intena is a property of this
// kernel thread, not this CPU. It should
// be proc->intena and proc->noff, but that would
// break in the few places where a lock is held but
// there's no process.
void
sched(void)
{
  int intena;
  struct proc *p = myproc();

  if (!holding(&p->lock))
    panic("sched p->lock");
  if (mycpu()->noff != 1)
    panic("sched locks");
  if (p->state == RUNNING)
    panic("sched RUNNING");
  if (intr_get())
    panic("sched interruptible");

  intena = mycpu()->intena;
  swtch(&p->context, &mycpu()->context);
  mycpu()->intena = intena;
}

// Give up the CPU for one scheduling round.
void
yield(void)
{
  struct proc *p = myproc();
  acquire(&p->lock);
  p->state = RUNNABLE;
  p->wait_ticks = 0;
  p->queue_enter_time = ticks;
  sched();
  release(&p->lock);
}

// A fork child's very first scheduling by scheduler()
// will swtch to forkret.
void
forkret(void)
{
  extern char userret[];
  static int first = 1;
  struct proc *p = myproc();

  // Still holding p->lock from scheduler.
  release(&p->lock);

  if (first) {
    first = 0;

    // File system initialization must be run in the context of a
    // regular process (e.g., because it calls sleep), and thus cannot
    // be run from main().
    fsinit(ROOTDEV);

    // We can invoke kexec() now that file system is initialized.
    // Put the return value (argc) of kexec into a0.
    p->trapframe->a0 = kexec("/init", (char *[]){"/init", 0});
    if (p->trapframe->a0 == -1) {
      panic("exec");
    }
  }

  // return to user space, mimicing usertrap()'s return.
  prepare_return();
  uint64 satp = MAKE_SATP(p->pagetable);
  uint64 trampoline_userret = TRAMPOLINE + (userret - trampoline);
  ((void (*)(uint64))trampoline_userret)(satp);
}

// Register current process as waiting for wakeups on chan.
void
sleep_prepare(void *chan)
{
  struct proc *p = myproc();

  acquire(&p->lock);
  if (chan == 0)
    panic("sleep_prepare: zero chan");
  p->chan = chan;
  release(&p->lock);
}

// Put the thread to sleep.  Assumes sleep_prepare() was called before.
// If the channel registered by sleep_prepare() has been woken up in
// the meantime, do not go to sleep, and instead return immediately.
void
sleep(void)
{
  struct proc *p = myproc();

  acquire(&p->lock);
  if (p->chan != 0) {
    p->state = SLEEPING;
    sched();
  }
  release(&p->lock);
}

// Wake up all processes sleeping on channel chan.
void
wakeup(void *chan)
{
  struct proc *p;

  for (p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->chan == chan) {
      // If the process is waiting for wakeups on this channel,
      // signal that the wakeup happened by clearing p->chan.
      p->chan = 0;

      // If this waiting process has gotten so far as to actually
      // go to sleep, also set it back to RUNNING.
      if (p->state == SLEEPING) {
        acquire(&cfs_lock);
        if (p->vruntime < cfs_min_vruntime)
          p->vruntime = cfs_min_vruntime;
        release(&cfs_lock);
        p->state = RUNNABLE;
        p->wait_ticks = 0;
        p->queue_enter_time = ticks;
      }
    }
    release(&p->lock);
  }
}

// Kill the process with the given pid.
// The victim won't exit until it tries to return
// to user space (see usertrap() in trap.c).
int
kkill(int pid)
{
  struct proc *p;

  if (pid == 0)
    return -1;

  for (p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->pid == pid) {
      p->killed = 1;
      if (p->state == SLEEPING) {
        // Wake process from sleep().
        p->state = RUNNABLE;
      }
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}

void
setkilled(struct proc *p)
{
  acquire(&p->lock);
  p->killed = 1;
  release(&p->lock);
}

int
killed(struct proc *p)
{
  int k;

  acquire(&p->lock);
  k = p->killed;
  release(&p->lock);
  return k;
}

// Copy to either a user address, or kernel address,
// depending on usr_dst.
// Returns 0 on success, -1 on error.
int
either_copyout(int user_dst, uint64 dst, void *src, uint64 len)
{
  struct proc *p = myproc();
  if (user_dst) {
    return copyout(p->pagetable, p->sz, dst, src, len);
  } else {
    memmove((char *)dst, src, len);
    return 0;
  }
}

// Copy from either a user address, or kernel address,
// depending on usr_src.
// Returns 0 on success, -1 on error.
int
either_copyin(void *dst, int user_src, uint64 src, uint64 len)
{
  struct proc *p = myproc();
  if (user_src) {
    return copyin(p->pagetable, p->sz, dst, src, len);
  } else {
    memmove(dst, (char *)src, len);
    return 0;
  }
}

// Print a process listing to console.  For debugging.
// Runs when user types ^P on console.
// No lock to avoid wedging a stuck machine further.
void
procdump(void)
{
  static char *states[] = {
    // clang-format off
    [UNUSED]    = "unused",
    [USED]      = "used",
    [SLEEPING]  = "sleep ",
    [RUNNABLE]  = "runble",
    [RUNNING]   = "run   ",
    [ZOMBIE]    = "zombie"
    // clang-format on
  };
  struct proc *p;
  char *state;

  printk("\n");
  for (p = proc; p < &proc[NPROC]; p++) {
    if (p->state == UNUSED)
      continue;
    if (p->state >= 0 && p->state < NELEM(states) && states[p->state])
      state = states[p->state];
    else
      state = "???";
#ifdef SCHEDULER_CFS
    printk("%d %s %s nice=%d vruntime=%ld", p->pid, state, p->name, p->nice, p->vruntime);
#else
    printk("%d %s %s", p->pid, state, p->name);
#endif
    printk("\n");
  }
}

int
kgetprocs(struct pinfo *buf, int max)
{
  int count = 0;
  for (int i = 0; i < NPROC && count < max; ++i) {
    struct proc *p = &proc[i];

    acquire(&p->lock);
    if (p->state == UNUSED) {
      release(&p->lock);
      continue;
    }
    struct pinfo *b = &buf[count++];
    b->pid = p->pid;
    b->state = p->state;
    b->sz = p->sz;
    safestrcpy(b->name, p->name, PNAMESZ);
    b->queue = p->queue;
    b->wait_ticks = p->wait_ticks;
    b->burst_time = p->burst_time;
    b->confidence = p->confidence;
    release(&p->lock);

    acquire(&wait_lock);
    if (p->parent == 0) {
      b->ppid = 0;
    } else {
      acquire(&p->parent->lock);
      b->ppid = p->parent->pid;
      release(&p->parent->lock);
    }
    release(&wait_lock);
  }
  return count;
}

int
ksetburst(int pid, int burst_time, int confidence)
{
  if (burst_time <= 0 || confidence < 0 || confidence > 100)
    return -1;

  if (pid == 0) {
    struct proc *p = myproc();
    acquire(&p->lock);
    p->burst_time = burst_time;
    p->confidence = confidence;
    release(&p->lock);
    return 0;
  }

  for (struct proc *p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state != UNUSED && p->pid == pid) {
      p->burst_time = burst_time;
      p->confidence = confidence;
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}

#ifdef SCHEDULER_MLFQ
void
mlfq_tick(uint cur_ticks)
{
  for (struct proc *p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state == RUNNABLE) {
      p->wait_ticks++;
      if (p->queue == 3 && p->wait_ticks >= AGING_THRESHOLD) {
        p->queue = 2;
        p->wait_ticks = 0;
        p->queue_enter_time = cur_ticks;
      } else if (p->queue == 2 && p->wait_ticks >= AGING_THRESHOLD) {
        p->queue = 1;
        p->wait_ticks = 0;
        p->queue_enter_time = cur_ticks;
      }
    }
    release(&p->lock);
  }
}

int
mlfq_should_yield(struct proc *p)
{
  int do_yield = 0;
  acquire(&p->lock);
  if (p->queue == 1) {
    p->quantum_ticks++;
    if (p->quantum_ticks >= RR_QUANTUM) {
      p->quantum_ticks = 0;
      do_yield = 1;
    }
  } else if (p->queue == 2) {
    do_yield = 1;
  } else {
    // Queue 3 (FCFS): non-preemptive on clock interrupt
    do_yield = 0;
  }
  release(&p->lock);
  return do_yield;
}
#endif


static const uint64 prio_to_weight[40] = {
  /* -20 .. -11 */ 88761, 71755, 56483, 46273, 36291, 29154, 23254, 18705, 14949, 11916,
  /* -10 ..  -1 */  9548,  7620,  6100,  4904,  3906,  3121,  2501,  1991,  1586,  1277,
  /*   0 ..   9 */  1024,   820,   655,   526,   423,   335,   272,   215,   172,   137,
  /*  10 ..  19 */   110,    87,    70,    56,    45,    36,    29,    23,    18,    15,
};

static uint64
nice_to_weight(int nice)
{
  if (nice < -20) nice = -20;
  if (nice > 19)  nice = 19;
  return prio_to_weight[nice + 20];
}

int
ksetnice(int pid, int nice)
{
  if (nice < -20 || nice > 19)
    return -1;

  struct proc *p;
  for (p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state != UNUSED && p->pid == pid) {
      p->nice = nice;
      p->weight = nice_to_weight(nice);
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}


int
cfs_should_yield(struct proc *p)
{
  int should = 0;
  acquire(&p->lock);
  uint64 w = p->weight ? p->weight : 1024;
  p->vruntime += (1024ULL * VRUNTIME_SCALE) / w;
  p->cfs_ticks++;
  if (p->cfs_ticks >= p->cfs_slice) {
    should = 1;
  }
  release(&p->lock);
  return should;
}

