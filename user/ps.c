#include "kernel/types.h"
#include "kernel/param.h"
#include "kernel/pinfo.h"
#include "user/user.h"

#define ERROR_MEMORY 
#define ERROR_FAILURE 
#define HEADER_TXT "PID PPID STATE    SIZE   NAME            \n"
#define LINE_LEN STRLEN(HEADER_TXT)
#define ST_PID 0
#define ST_PPID 4
#define ST_STATE 9
#define ST_SIZE 18
#define ST_NAME 25

const int default_max = NPROC;

int
main(int argc, char* argv[])
{
    int max = default_max;
    if (argc > 1) {
        max = atoi(argv[1]);
        if (max <= 0) {
            fprintf(2, "<max> has to be an integer greater than 0!\n");
            exit(-1);
            return -1; // Unreachable
        }
    }

    uint buf_size = max * sizeof (struct pinfo);
    struct pinfo* buf = malloc(buf_size);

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

    printf("PID PPID STATE    SIZE   NAME\n");

    exit(0);
}
