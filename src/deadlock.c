/*
 * deadlock.c - Module 3: Deadlock and Deadlock Prevention
 *
 * Demonstrates:
 *   1. Deadlock     : two threads acquire two locks in opposite order.
 *                     Runs in a child process; the parent detects that the
 *                     child made no progress (watchdog) and terminates it.
 *   2. Prevention A : global lock ordering -> breaks the CIRCULAR WAIT condition
 *   3. Prevention B : trylock with back-off  -> breaks the HOLD AND WAIT condition
 *
 * Scenario for 2 and 3: concurrent bank transfers between accounts in both
 * directions. Correctness check: the total balance must never change.
 */
#include "common.h"
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include <signal.h>
#include <sched.h>
#include <time.h>
#include <sys/wait.h>

#define WATCHDOG_SEC      3
#define NUM_ACCOUNTS      5
#define NUM_WORKERS       4
#define TRANSFERS         200000
#define INITIAL_BALANCE   1000

static double now_sec(void)
{
    struct timespec ts;
    CHECK(clock_gettime(CLOCK_MONOTONIC, &ts));
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* ===================== Part 1: deadlock demonstration ===================== */

static pthread_mutex_t lock_A = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t lock_B = PTHREAD_MUTEX_INITIALIZER;

static void *thread_1(void *arg)
{
    (void)arg;
    PCHECK(pthread_mutex_lock(&lock_A));
    printf("  [Thread 1] holds lock A, waiting for lock B...\n");
    sleep(1);                                   /* give thread 2 time to take B */
    PCHECK(pthread_mutex_lock(&lock_B));        /* blocks forever */
    printf("  [Thread 1] acquired both locks\n");
    PCHECK(pthread_mutex_unlock(&lock_B));
    PCHECK(pthread_mutex_unlock(&lock_A));
    return NULL;
}

static void *thread_2(void *arg)
{
    (void)arg;
    PCHECK(pthread_mutex_lock(&lock_B));
    printf("  [Thread 2] holds lock B, waiting for lock A...\n");
    sleep(1);
    PCHECK(pthread_mutex_lock(&lock_A));        /* blocks forever */
    printf("  [Thread 2] acquired both locks\n");
    PCHECK(pthread_mutex_unlock(&lock_A));
    PCHECK(pthread_mutex_unlock(&lock_B));
    return NULL;
}

static void demo_deadlock(void)
{
    printf("\n========== 1. Deadlock (opposite lock order) ==========\n");
    fflush(stdout);

    pid_t child = fork();
    CHECK(child);
    if (child == 0) {                           /* child: create the deadlock */
        pthread_t t1, t2;
        PCHECK(pthread_create(&t1, NULL, thread_1, NULL));
        PCHECK(pthread_create(&t2, NULL, thread_2, NULL));
        PCHECK(pthread_join(t1, NULL));
        PCHECK(pthread_join(t2, NULL));
        printf("  [Child] finished without deadlock\n");
        exit(EXIT_SUCCESS);
    }

    /* parent: watchdog - poll the child until it exits or the timeout passes */
    int status;
    for (int i = 0; i < WATCHDOG_SEC * 10; i++) {
        pid_t r = waitpid(child, &status, WNOHANG);
        CHECK(r);
        if (r == child) {
            printf("[Watchdog] Child finished normally (no deadlock this run)\n");
            return;
        }
        usleep(100000);
    }

    printf("[Watchdog] No progress after %d seconds -> DEADLOCK detected\n", WATCHDOG_SEC);
    printf("[Watchdog] Thread states of the blocked process:\n");
    fflush(stdout);
    char pidbuf[16];
    snprintf(pidbuf, sizeof pidbuf, "%d", child);
    pid_t ps = fork();
    CHECK(ps);
    if (ps == 0) {
        execlp("ps", "ps", "-L", "-o", "pid,lwp,stat,wchan:20,cmd", "-p", pidbuf,
               (char *)NULL);
        DIE("execlp ps");
    }
    CHECK(waitpid(ps, NULL, 0));

    CHECK(kill(child, SIGKILL));
    CHECK(waitpid(child, &status, 0));
    printf("[Watchdog] Deadlocked process %d terminated (signal %d)\n",
           child, WTERMSIG(status));
}

/* ============ Parts 2-3: bank transfers with deadlock prevention ============ */

typedef struct {
    int             id;
    long            balance;
    pthread_mutex_t lock;
} account_t;

static account_t   accounts[NUM_ACCOUNTS];
static atomic_long retries = 0;

typedef void (*transfer_fn)(account_t *, account_t *, long);

/* Prevention A: always lock the account with the smaller id first.
 * A global order on resources makes a cycle in the wait-for graph impossible. */
static void transfer_ordered(account_t *from, account_t *to, long amount)
{
    account_t *first  = from->id < to->id ? from : to;
    account_t *second = from->id < to->id ? to   : from;

    PCHECK(pthread_mutex_lock(&first->lock));
    PCHECK(pthread_mutex_lock(&second->lock));
    from->balance -= amount;
    to->balance   += amount;
    PCHECK(pthread_mutex_unlock(&second->lock));
    PCHECK(pthread_mutex_unlock(&first->lock));
}

/* Prevention B: never wait for the second lock while holding the first.
 * If the second lock is busy, release the first, yield, and retry. */
static void transfer_trylock(account_t *from, account_t *to, long amount)
{
    for (;;) {
        PCHECK(pthread_mutex_lock(&from->lock));
        int r = pthread_mutex_trylock(&to->lock);
        if (r == 0)
            break;                              /* got both locks */
        if (r != EBUSY) {
            fprintf(stderr, "pthread_mutex_trylock: %s\n", strerror(r));
            exit(EXIT_FAILURE);
        }
        PCHECK(pthread_mutex_unlock(&from->lock));  /* give up what we hold */
        atomic_fetch_add(&retries, 1);
        sched_yield();                          /* back off */
    }
    from->balance -= amount;
    to->balance   += amount;
    PCHECK(pthread_mutex_unlock(&to->lock));
    PCHECK(pthread_mutex_unlock(&from->lock));
}

typedef struct {
    transfer_fn  fn;
    unsigned int seed;
} worker_arg_t;

static void *worker(void *arg)
{
    worker_arg_t *w = arg;
    for (int i = 0; i < TRANSFERS; i++) {
        int a = rand_r(&w->seed) % NUM_ACCOUNTS;
        int b = rand_r(&w->seed) % NUM_ACCOUNTS;
        if (a == b)
            continue;
        w->fn(&accounts[a], &accounts[b], 1 + rand_r(&w->seed) % 50);
    }
    return NULL;
}

static long total_balance(void)
{
    long sum = 0;
    for (int i = 0; i < NUM_ACCOUNTS; i++)
        sum += accounts[i].balance;
    return sum;
}

static void run_bank(const char *title, transfer_fn fn)
{
    printf("\n========== %s ==========\n", title);

    for (int i = 0; i < NUM_ACCOUNTS; i++) {
        accounts[i].id = i;
        accounts[i].balance = INITIAL_BALANCE;
        PCHECK(pthread_mutex_init(&accounts[i].lock, NULL));
    }
    atomic_store(&retries, 0);
    long before = total_balance();

    pthread_t    tid[NUM_WORKERS];
    worker_arg_t args[NUM_WORKERS];
    double start = now_sec();
    for (int i = 0; i < NUM_WORKERS; i++) {
        args[i].fn = fn;
        args[i].seed = 1234 + i;
        PCHECK(pthread_create(&tid[i], NULL, worker, &args[i]));
    }
    for (int i = 0; i < NUM_WORKERS; i++)
        PCHECK(pthread_join(tid[i], NULL));
    double elapsed = now_sec() - start;

    long after = total_balance();
    printf("Workers = %d, transfers per worker = %d, accounts = %d\n",
           NUM_WORKERS, TRANSFERS, NUM_ACCOUNTS);
    printf("Total balance before = %ld, after = %ld  %s\n", before, after,
           before == after ? "[CONSISTENT]" : "[INCONSISTENT]");
    printf("Completed in %.4f s without deadlock", elapsed);
    if (fn == transfer_trylock)
        printf(", back-off retries = %ld", atomic_load(&retries));
    printf("\n");

    for (int i = 0; i < NUM_ACCOUNTS; i++)
        PCHECK(pthread_mutex_destroy(&accounts[i].lock));
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    demo_deadlock();
    run_bank("2. Prevention A: global lock ordering (no circular wait)", transfer_ordered);
    run_bank("3. Prevention B: trylock + back-off (no hold and wait)", transfer_trylock);
    printf("\nAll deadlock demonstrations completed.\n");
    return EXIT_SUCCESS;
}
