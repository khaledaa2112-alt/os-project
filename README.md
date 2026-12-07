# Operating Systems Project

Implementation of core operating system concepts in C on Linux:
process creation, threads, mutual exclusion, deadlock prevention,
and memory allocation.

## Structure
- `src/process.c`  - fork, exec, wait, zombie and orphan processes
- `src/threads.c`  - race condition, mutex, atomic, producer-consumer (semaphores)
- `src/deadlock.c` - deadlock detection (watchdog), lock ordering, trylock back-off
- `src/memory.c`   - First/Best/Worst-Fit, dynamic workload, demand paging
- `scripts/run.sh` - interactive menu and command-line launcher
- `tests/run_tests.sh` - 20 automated test cases (PASS/FAIL report)

## Requirements
    sudo apt install build-essential git

## Usage
    make              # build all modules
    make run          # interactive menu
    make test         # automated tests
    make tsan         # build with ThreadSanitizer
    ./scripts/run.sh all
