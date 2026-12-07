/*
 * threads.c - Module 2: Threads and Mutual Exclusion
 *
 * Demonstrates:
 *   1. Race condition    : threads update a shared counter without protection
 *   2. Mutex             : pthread_mutex_t protects the critical section
 *   3. Atomic operation  : hardware atomic increment (no lock)
 *   4. Semaphores        : producer-consumer with a bounded buffer
 *
 * Usage: ./build/threads [num_threads] [iterations_per_thread]
 */
#include "common.h"
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <time.h>

/* ---------- shared state for parts 1-3 ---------- */
static long            counter = 0;            /* shared, unprotected */
static atomic_long     atomic_counter = 0;     /* shared, atomic */
static pthread_mutex_t counter_lock = PTHREAD_MUTEX_INITIALIZER;
static long            iterations;

static double now_sec(void)
{
    struct timespec ts;
    CHECK(clock_gettime(CLOCK_MONOTONIC, &ts));
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* Critical section with NO synchronization: counter++ is load/add/store */
static void *inc_unsafe(void *arg)
{
    (void)arg;
    for (long i = 0; i < iterations; i++)
        counter++;
    return NULL;
}

/* Critical section protected by a mutex */
static void *inc_mutex(void *arg)
{
    (void)arg;
    for (long i = 0; i < iterations; i++) {
        PCHECK(pthread_mutex_lock(&counter_lock));
        counter++;                              /* critical section */
        PCHECK(pthread_mutex_unlock(&counter_lock));
    }
    return NULL;
}

/* Atomic increment: a single indivisible hardware instruction */
static void *inc_atomic(void *arg)
{
    (void)arg;
    for (long i = 0; i < iterations; i++)
        atomic_fetch_add(&atomic_counter, 1);
    return NULL;
}

/* Run one experiment: start n threads on fn, join them, report result */
static void run_experiment(const char *name, void *(*fn)(void *), int n, int use_atomic)
{
    pthread_t tid[n];
    long expected = (long)n * iterations;

    counter = 0;
    atomic_store(&atomic_counter, 0);

    double start = now_sec();
    for (int i = 0; i < n; i++)
        PCHECK(pthread_create(&tid[i], NULL, fn, NULL));
    for (int i = 0; i < n; i++)
        PCHECK(pthread_join(tid[i], NULL));
    double elapsed = now_sec() - start;

    long actual = use_atomic ? atomic_load(&atomic_counter) : counter;
    printf("%-10s expected = %-10ld actual = %-10ld lost = %-9ld time = %.4f s  %s\n",
           name, expected, actual, expected - actual, elapsed,
           actual == expected ? "[CORRECT]" : "[RACE CONDITION]");
}

/* ---------- part 4: producer-consumer with semaphores ---------- */
#define BUFFER_SIZE        3
#define NUM_PRODUCERS      2
#define NUM_CONSUMERS      2
#define ITEMS_PER_PRODUCER 5

static int             buffer[BUFFER_SIZE];
static int             in = 0, out = 0, count = 0;
static sem_t           empty_slots;            /* counts free slots   */
static sem_t           full_slots;             /* counts filled slots */
static pthread_mutex_t buffer_lock = PTHREAD_MUTEX_INITIALIZER;
static long            produced_sum = 0, consumed_sum = 0;

static void *producer(void *arg)
{
    int id = *(int *)arg;
    for (int i = 0; i < ITEMS_PER_PRODUCER; i++) {
        int item = id * 100 + i;
        CHECK(sem_wait(&empty_slots));          /* block if buffer is full */
        PCHECK(pthread_mutex_lock(&buffer_lock));
        buffer[in] = item;
        in = (in + 1) % BUFFER_SIZE;
        count++;
        produced_sum += item;
        printf("  [Producer %d] put  %3d  -> buffer count = %d\n", id, item, count);
        PCHECK(pthread_mutex_unlock(&buffer_lock));
        CHECK(sem_post(&full_slots));           /* signal: one more item */
    }
    return NULL;
}

static void *consumer(void *arg)
{
    int id = *(int *)arg;
    int share = NUM_PRODUCERS * ITEMS_PER_PRODUCER / NUM_CONSUMERS;
    for (int i = 0; i < share; i++) {
        CHECK(sem_wait(&full_slots));           /* block if buffer is empty */
        PCHECK(pthread_mutex_lock(&buffer_lock));
        int item = buffer[out];
        out = (out + 1) % BUFFER_SIZE;
        count--;
        consumed_sum += item;
        printf("  [Consumer %d] took %3d  -> buffer count = %d\n", id, item, count);
        PCHECK(pthread_mutex_unlock(&buffer_lock));
        CHECK(sem_post(&empty_slots));          /* signal: one more free slot */
    }
    return NULL;
}

static void demo_producer_consumer(void)
{
    pthread_t prod[NUM_PRODUCERS], cons[NUM_CONSUMERS];
    int pid[NUM_PRODUCERS], cid[NUM_CONSUMERS];

    CHECK(sem_init(&empty_slots, 0, BUFFER_SIZE));
    CHECK(sem_init(&full_slots, 0, 0));

    for (int i = 0; i < NUM_PRODUCERS; i++) {
        pid[i] = i + 1;
        PCHECK(pthread_create(&prod[i], NULL, producer, &pid[i]));
    }
    for (int i = 0; i < NUM_CONSUMERS; i++) {
        cid[i] = i + 1;
        PCHECK(pthread_create(&cons[i], NULL, consumer, &cid[i]));
    }
    for (int i = 0; i < NUM_PRODUCERS; i++) PCHECK(pthread_join(prod[i], NULL));
    for (int i = 0; i < NUM_CONSUMERS; i++) PCHECK(pthread_join(cons[i], NULL));

    printf("\nProduced sum = %ld, consumed sum = %ld  %s\n",
           produced_sum, consumed_sum,
           produced_sum == consumed_sum ? "[NO ITEM LOST]" : "[ERROR]");

    CHECK(sem_destroy(&empty_slots));
    CHECK(sem_destroy(&full_slots));
}

int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    int n      = argc > 1 ? atoi(argv[1]) : 4;
    iterations = argc > 2 ? atol(argv[2]) : 1000000;
    if (n < 1 || iterations < 1) {
        fprintf(stderr, "Usage: %s [num_threads] [iterations_per_thread]\n", argv[0]);
        return EXIT_FAILURE;
    }

    printf("\n========== 1-3. Shared counter: %d threads x %ld iterations ==========\n",
           n, iterations);
    for (int trial = 1; trial <= 3; trial++) {
        printf("-- Trial %d --\n", trial);
        run_experiment("Unsafe", inc_unsafe, n, 0);
        run_experiment("Mutex",  inc_mutex,  n, 0);
        run_experiment("Atomic", inc_atomic, n, 1);
    }

    printf("\n========== 4. Producer-Consumer (semaphores, buffer size %d) ==========\n",
           BUFFER_SIZE);
    demo_producer_consumer();

    printf("\nAll thread demonstrations completed.\n");
    return EXIT_SUCCESS;
}
