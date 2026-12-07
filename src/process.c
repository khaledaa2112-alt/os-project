/*
 * process.c - Module 1: Process Creation and Management
 *
 * Demonstrates:
 *   1. fork()          : creating multiple child processes
 *   2. wait()/waitpid(): collecting exit status (normal exit vs. signal)
 *   3. exec()          : replacing a child's image with a new program
 *   4. Zombie process  : child terminated but not yet reaped
 *   5. Orphan process  : child whose parent terminated first
 */
#include "common.h"
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>

#define NUM_CHILDREN 3

static void section(const char *title)
{
    printf("\n========== %s ==========\n", title);
    fflush(stdout);   /* flush before fork() so output is not duplicated */
}

/* Decode and print how a child terminated */
static void report_status(pid_t pid, int status)
{
    if (WIFEXITED(status))
        printf("[Parent] Child %d exited normally, exit code = %d\n",
               pid, WEXITSTATUS(status));
    else if (WIFSIGNALED(status))
        printf("[Parent] Child %d was killed by signal %d (%s)\n",
               pid, WTERMSIG(status), strsignal(WTERMSIG(status)));
}

/* Run "ps" in a child process to show the state of a given PID */
static void show_process_state(pid_t target)
{
    char pidbuf[16];
    snprintf(pidbuf, sizeof pidbuf, "%d", target);

    pid_t pid = fork();
    CHECK(pid);
    if (pid == 0) {
        execlp("ps", "ps", "-o", "pid,ppid,stat,cmd", "-p", pidbuf, (char *)NULL);
        DIE("execlp ps");
    }
    CHECK(waitpid(pid, NULL, 0));
}

/* 1 + 2: create several children and collect their exit codes */
static void demo_fork_wait(void)
{
    section("1. fork() and wait()");
    printf("[Parent] PID = %d\n", getpid());

    for (int i = 0; i < NUM_CHILDREN; i++) {
        fflush(stdout);
        pid_t pid = fork();
        CHECK(pid);
        if (pid == 0) {
            printf("  [Child %d] PID = %d, PPID = %d\n", i, getpid(), getppid());
            exit(10 + i);                       /* distinct exit code per child */
        }
    }

    int status;
    pid_t done;
    while ((done = wait(&status)) > 0)
        report_status(done, status);
    if (errno != ECHILD)
        DIE("wait");

    /* A child terminated by a signal instead of exit() */
    fflush(stdout);
    pid_t pid = fork();
    CHECK(pid);
    if (pid == 0) {
        pause();                                /* wait until a signal arrives */
        exit(0);
    }
    CHECK(kill(pid, SIGTERM));
    CHECK(waitpid(pid, &status, 0));
    report_status(pid, status);
}

/* 3: exec replaces the child's program; the parent continues unchanged */
static void demo_exec(void)
{
    section("2. exec()");
    fflush(stdout);
    pid_t pid = fork();
    CHECK(pid);
    if (pid == 0) {
        printf("  [Child] PID = %d calling execlp(\"uname\", \"-sr\")\n", getpid());
        fflush(stdout);
        execlp("uname", "uname", "-sr", (char *)NULL);
        DIE("execlp uname");                    /* reached only if exec fails */
    }
    int status;
    CHECK(waitpid(pid, &status, 0));
    report_status(pid, status);
}

/* 4: child exits, parent delays wait() -> child is a zombie (STAT = Z) */
static void demo_zombie(void)
{
    section("3. Zombie process");
    fflush(stdout);
    pid_t pid = fork();
    CHECK(pid);
    if (pid == 0)
        exit(0);

    sleep(1);                                   /* child has exited, not reaped */
    printf("[Parent] Child %d terminated but not reaped yet:\n", pid);
    show_process_state(pid);

    CHECK(waitpid(pid, NULL, 0));
    printf("[Parent] After waitpid(), the zombie is removed:\n");
    show_process_state(pid);                    /* prints only the header */
}

/* 5: middle process exits, grandchild is adopted by init / a subreaper */
static void demo_orphan(void)
{
    section("4. Orphan process");
    fflush(stdout);
    pid_t middle = fork();
    CHECK(middle);
    if (middle == 0) {
        pid_t orphan = fork();
        CHECK(orphan);
        if (orphan == 0) {
            printf("  [Grandchild] PID = %d, PPID before = %d\n", getpid(), getppid());
            fflush(stdout);
            sleep(2);                           /* outlive the parent */
            printf("  [Grandchild] PID = %d, PPID after  = %d (adopted)\n",
                   getpid(), getppid());
            exit(0);
        }
        sleep(1);
        exit(0);                                /* parent of grandchild dies */
    }
    CHECK(waitpid(middle, NULL, 0));
    sleep(2);                                   /* let the orphan finish printing */
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);           /* line-buffered output */
    demo_fork_wait();
    demo_exec();
    demo_zombie();
    demo_orphan();
    printf("\n[Parent] All demonstrations completed.\n");
    return EXIT_SUCCESS;
}
