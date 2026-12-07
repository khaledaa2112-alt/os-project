#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* Print the system error and terminate */
#define DIE(msg) do { perror(msg); exit(EXIT_FAILURE); } while (0)

/* For system calls that return -1 on failure (fork, exec, wait...) */
#define CHECK(call) do { if ((call) == -1) DIE(#call); } while (0)

/* For pthread functions that return an error code instead of -1 */
#define PCHECK(call) do { int _e = (call); if (_e) { \
    fprintf(stderr, "%s: %s\n", #call, strerror(_e)); \
    exit(EXIT_FAILURE); } } while (0)

#endif
