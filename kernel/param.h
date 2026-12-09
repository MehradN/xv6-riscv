#define NPROC       64                // maximum number of processes
#define NCPU        8                 // maximum number of CPUs
#define NOFILE      16                // open files per process
#define NFILE       100               // open files per system
#define NINODE      50                // maximum number of active i-nodes
#define NDEV        10                // maximum major device number
#define ROOTDEV     1                 // device number of file system root disk
#define MAXARG      32                // max exec arguments
#define MAXOPBLOCKS 10                // max # of blocks any FS op writes
#define LOGBLOCKS   (MAXOPBLOCKS * 3) // max data blocks in on-disk log
#define NBUF        (MAXOPBLOCKS * 3) // size of disk block cache
#define FSSIZE      2000              // size of file system in blocks
#define MAXPATH     128               // maximum file path name
#define USERSTACK   1                 // user stack pages
#define PNAMESZ     16                // size of proc::name
#define RR_QUANTUM       5            // time quantum for MLFQ queue 1 (ticks)
#define AGING_THRESHOLD  800          // wait ticks before promotion in MLFQ
#define CFS_LATENCY     12    // target latency in ticks
#define CFS_MIN_GRAN    2     // minimum granularity in ticks
#define VRUNTIME_SCALE  1000  // fixed-point scale for vruntime
