/*
 * memory.c - Module 4: Memory Allocation Techniques
 *
 * Demonstrates:
 *   1. Contiguous allocation with First-Fit, Best-Fit and Worst-Fit
 *      on a classic example (fixed set of holes and requests).
 *   2. Simulation of a dynamic workload (allocate / free with hole
 *      splitting and coalescing) comparing the three strategies on the
 *      SAME request stream: failures, holes, external fragmentation,
 *      search cost.
 *   3. Real Linux memory: malloc() and demand paging, observed through
 *      the process resident set size (VmRSS in /proc/self/status).
 */
#include "common.h"
#include <unistd.h>

#define MAX_SEGS   1024
#define FREE       (-1)

typedef enum { FIRST_FIT, BEST_FIT, WORST_FIT } strategy_t;
static const char *strategy_name[] = { "First-Fit", "Best-Fit", "Worst-Fit" };

/* Memory is a list of contiguous segments, each either free or owned */
typedef struct {
    int start;      /* start address (KB) */
    int size;       /* size (KB)          */
    int owner;      /* process id, or FREE */
} segment_t;

static segment_t seg[MAX_SEGS];
static int       nseg;

static void insert_segment(int at, segment_t s)
{
    if (nseg >= MAX_SEGS) {
        fprintf(stderr, "segment table full\n");
        exit(EXIT_FAILURE);
    }
    memmove(&seg[at + 1], &seg[at], (nseg - at) * sizeof(segment_t));
    seg[at] = s;
    nseg++;
}

static void remove_segment(int at)
{
    memmove(&seg[at], &seg[at + 1], (nseg - at - 1) * sizeof(segment_t));
    nseg--;
}

/* Choose a hole according to the strategy. *steps counts segments examined. */
static int find_hole(strategy_t st, int size, long *steps)
{
    int chosen = -1;
    for (int i = 0; i < nseg; i++) {
        (*steps)++;
        if (seg[i].owner != FREE || seg[i].size < size)
            continue;
        if (st == FIRST_FIT)
            return i;                           /* stop at the first fit */
        if (chosen == -1 ||
            (st == BEST_FIT  && seg[i].size < seg[chosen].size) ||
            (st == WORST_FIT && seg[i].size > seg[chosen].size))
            chosen = i;
    }
    return chosen;
}

/* Allocate 'size' KB for 'owner'. Returns segment index or -1 if no hole fits. */
static int mem_alloc(strategy_t st, int owner, int size, long *steps)
{
    int i = find_hole(st, size, steps);
    if (i < 0)
        return -1;
    if (seg[i].size > size) {                   /* split: remainder stays free */
        segment_t rest = { seg[i].start + size, seg[i].size - size, FREE };
        insert_segment(i + 1, rest);
        seg[i].size = size;
    }
    seg[i].owner = owner;
    return i;
}

/* Free the segment of 'owner' and coalesce with free neighbours */
static void mem_free(int owner)
{
    for (int i = 0; i < nseg; i++) {
        if (seg[i].owner != owner)
            continue;
        seg[i].owner = FREE;
        if (i + 1 < nseg && seg[i + 1].owner == FREE) {     /* merge right */
            seg[i].size += seg[i + 1].size;
            remove_segment(i + 1);
        }
        if (i > 0 && seg[i - 1].owner == FREE) {            /* merge left */
            seg[i - 1].size += seg[i].size;
            remove_segment(i);
        }
        return;
    }
}

typedef struct { int total_free, largest, holes; } free_stats_t;

static free_stats_t get_free_stats(void)
{
    free_stats_t s = { 0, 0, 0 };
    for (int i = 0; i < nseg; i++) {
        if (seg[i].owner != FREE)
            continue;
        s.total_free += seg[i].size;
        s.holes++;
        if (seg[i].size > s.largest)
            s.largest = seg[i].size;
    }
    return s;
}

/* External fragmentation = 1 - largest_hole / total_free */
static double ext_fragmentation(free_stats_t s)
{
    return s.total_free ? 1.0 - (double)s.largest / s.total_free : 0.0;
}

/* ===================== Part 1: classic example ===================== */

static void classic_example(strategy_t st)
{
    /* Holes of 100, 500, 200, 300, 600 KB separated by 50 KB used regions */
    const int holes[] = { 100, 500, 200, 300, 600 };
    const int procs[] = { 212, 417, 112, 426 };
    const int nh = 5, np = 4, used_gap = 50, OTHER = 0;

    nseg = 0;
    int addr = 0;
    for (int i = 0; i < nh; i++) {
        insert_segment(nseg, (segment_t){ addr, holes[i], FREE });
        addr += holes[i];
        if (i < nh - 1) {
            insert_segment(nseg, (segment_t){ addr, used_gap, OTHER });
            addr += used_gap;
        }
    }

    printf("\n-- %s --\n", strategy_name[st]);
    for (int p = 0; p < np; p++) {
        long steps = 0;
        int before = -1;
        int i = find_hole(st, procs[p], &steps);
        if (i >= 0)
            before = seg[i].size;
        i = mem_alloc(st, p + 1, procs[p], &steps);
        if (i < 0)
            printf("  P%d (%3d KB) -> no hole large enough, must WAIT\n", p + 1, procs[p]);
        else
            printf("  P%d (%3d KB) -> hole of %3d KB at address %4d, leftover %3d KB\n",
                   p + 1, procs[p], before, seg[i].start, before - procs[p]);
    }
    printf("  Remaining holes:");
    for (int i = 0; i < nseg; i++)
        if (seg[i].owner == FREE)
            printf(" %d", seg[i].size);
    free_stats_t s = get_free_stats();
    printf("  (total free = %d KB, external fragmentation = %.1f%%)\n",
           s.total_free, 100 * ext_fragmentation(s));
}

/* ===================== Part 2: dynamic workload ===================== */

#define MEMORY_KB  1024
#define NUM_OPS    5000
#define MIN_REQ    10
#define MAX_REQ    150

typedef struct { int is_alloc, size; unsigned rnd; } op_t;
static op_t ops[NUM_OPS];

static void generate_workload(unsigned seed)
{
    for (int i = 0; i < NUM_OPS; i++) {
        ops[i].is_alloc = rand_r(&seed) % 100 < 55;          /* 55% alloc, 45% free */
        ops[i].size     = MIN_REQ + rand_r(&seed) % (MAX_REQ - MIN_REQ + 1);
        ops[i].rnd      = rand_r(&seed);
    }
}

static void simulate(strategy_t st)
{
    int  live[MAX_SEGS], nlive = 0, next_pid = 1;
    long requests = 0, failures = 0, steps = 0;
    double sum_frag = 0, sum_holes = 0, sum_util = 0;

    nseg = 0;
    insert_segment(0, (segment_t){ 0, MEMORY_KB, FREE });

    for (int i = 0; i < NUM_OPS; i++) {
        if (ops[i].is_alloc || nlive == 0) {
            requests++;
            int pid = next_pid++;
            if (mem_alloc(st, pid, ops[i].size, &steps) < 0)
                failures++;
            else
                live[nlive++] = pid;
        } else {
            int k = ops[i].rnd % nlive;                       /* free a random process */
            mem_free(live[k]);
            live[k] = live[--nlive];
        }
        free_stats_t s = get_free_stats();
        sum_frag  += ext_fragmentation(s);
        sum_holes += s.holes;
        sum_util  += (double)(MEMORY_KB - s.total_free) / MEMORY_KB;
    }

    printf("%-10s | %8ld | %8ld (%5.1f%%) | %9.1f | %10.1f%% | %10.1f%% | %8.1f\n",
           strategy_name[st], requests, failures, 100.0 * failures / requests,
           sum_holes / NUM_OPS, 100 * sum_frag / NUM_OPS, 100 * sum_util / NUM_OPS,
           (double)steps / requests);
}

/* ===================== Part 3: real memory and demand paging ===================== */

static long read_vmrss_kb(void)
{
    FILE *f = fopen("/proc/self/status", "r");
    if (!f)
        DIE("fopen /proc/self/status");
    char line[256];
    long kb = -1;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "VmRSS: %ld kB", &kb) == 1)
            break;
    fclose(f);
    return kb;
}

static void demo_demand_paging(void)
{
    const size_t MB = 1024 * 1024, size = 100 * MB;
    long page = sysconf(_SC_PAGESIZE);

    printf("Page size = %ld bytes\n", page);
    printf("VmRSS at start                         : %7ld KB\n", read_vmrss_kb());

    char *p = malloc(size);
    if (!p)
        DIE("malloc");
    printf("VmRSS after malloc(100 MB)             : %7ld KB  (virtual only, no pages yet)\n",
           read_vmrss_kb());

    for (size_t i = 0; i < size / 2; i += (size_t)page)
        p[i] = 1;                               /* touch one byte per page */
    printf("VmRSS after touching first 50 MB       : %7ld KB  (pages faulted in on access)\n",
           read_vmrss_kb());

    for (size_t i = size / 2; i < size; i += (size_t)page)
        p[i] = 1;
    printf("VmRSS after touching all 100 MB        : %7ld KB\n", read_vmrss_kb());

    free(p);
    printf("VmRSS after free()                     : %7ld KB  (memory returned to the OS)\n",
           read_vmrss_kb());
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);

    printf("\n========== 1. Classic example: holes 100,500,200,300,600 KB; "
           "requests 212,417,112,426 KB ==========\n");
    for (int st = FIRST_FIT; st <= WORST_FIT; st++)
        classic_example(st);

    printf("\n========== 2. Dynamic workload: %d KB memory, %d operations, "
           "requests %d-%d KB ==========\n", MEMORY_KB, NUM_OPS, MIN_REQ, MAX_REQ);
    printf("%-10s | %8s | %18s | %9s | %11s | %11s | %8s\n", "Strategy", "Requests",
           "Failed (rate)", "Avg holes", "Avg ext.frag", "Avg util.", "Avg scan");
    generate_workload(2026);                    /* fixed seed: same stream for all */
    for (int st = FIRST_FIT; st <= WORST_FIT; st++)
        simulate(st);

    printf("\n========== 3. Real memory: malloc() and demand paging ==========\n");
    demo_demand_paging();

    printf("\nAll memory demonstrations completed.\n");
    return EXIT_SUCCESS;
}
