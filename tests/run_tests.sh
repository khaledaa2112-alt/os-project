#!/usr/bin/env bash
#
# run_tests.sh - Automated verification of all project modules.
# Runs every module, checks its output against the expected behaviour,
# and writes a PASS/FAIL report to results/test_report.txt
#
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPORT="$ROOT/results/test_report.txt"
cd "$ROOT"
mkdir -p results

pass=0
fail=0

out() { echo "$*" | tee -a "$REPORT"; }

# check <id> <description> <condition>
check() {
    local status
    if eval "$3" > /dev/null 2>&1; then
        status="PASS"; pass=$((pass + 1))
    else
        status="FAIL"; fail=$((fail + 1))
    fi
    out "$(printf '%-6s %-58s %s' "$1" "$2" "$status")"
}

has()  { grep -qE -- "$2" <<< "$1"; }
num()  { grep -oP -- "$2" <<< "$1" | head -n 1; }

: > "$REPORT"
out "Automated test report - $(date '+%Y-%m-%d %H:%M:%S')"
out "Kernel $(uname -r), $(nproc) CPU cores"
out "--------------------------------------------------------------------------"

make -s all || { out "BUILD FAILED"; exit 1; }
echo "Running modules (about 10 seconds)..."
P=$(./build/process)
T=$(./build/threads)
D=$(./build/deadlock)
M=$(./build/memory)

# ---- Module 1: processes ----
check TC-01 "fork(): 3 children exit with codes 10, 11, 12" \
    'has "$P" "exit code = 10" && has "$P" "exit code = 11" && has "$P" "exit code = 12"'
check TC-02 "wait(): parent detects child killed by SIGTERM" \
    'has "$P" "killed by signal 15"'
check TC-03 "exec(): child image replaced by uname" \
    'has "$P" "^Linux "'
check TC-04 "Zombie process observed (STAT = Z)" \
    'has "$P" " Z[^ ]* +\[process\] <defunct>"'
check TC-05 "Orphan process adopted by a new parent" \
    '[[ $(num "$P" "PPID before = \K[0-9]+") != $(num "$P" "PPID after  = \K[0-9]+") ]]'

# ---- Module 2: threads ----
check TC-06 "Unprotected counter shows a race condition" \
    'has "$T" "^Unsafe .*RACE CONDITION"'
check TC-07 "Mutex counter correct in all 3 trials" \
    '[[ $(grep -c "^Mutex .*\[CORRECT\]" <<< "$T") -eq 3 ]]'
check TC-08 "Atomic counter correct in all 3 trials" \
    '[[ $(grep -c "^Atomic .*\[CORRECT\]" <<< "$T") -eq 3 ]]'
check TC-09 "Producer-consumer: no item lost" \
    'has "$T" "\[NO ITEM LOST\]"'
check TC-10 "Producer-consumer: buffer count always within 0..3" \
    '! has "$T" "buffer count = (-|[4-9])"'

# ---- Module 3: deadlock ----
check TC-11 "Deadlock created and detected by the watchdog" \
    'has "$D" "DEADLOCK detected"'
check TC-12 "Lock ordering: completes, total balance consistent" \
    'grep -A3 "Prevention A" <<< "$D" | grep -q "\[CONSISTENT\]"'
check TC-13 "Trylock + back-off: completes, total balance consistent" \
    'grep -A3 "Prevention B" <<< "$D" | grep -q "\[CONSISTENT\]"'

# ---- Module 4: memory ----
check TC-14 "First-Fit: P4 (426 KB) must wait" \
    'grep -A5 -e "-- First-Fit --" <<< "$M" | grep -q "P4.*WAIT"'
check TC-15 "Best-Fit: all 4 processes allocated" \
    '! grep -A5 -e "-- Best-Fit --" <<< "$M" | grep -q "WAIT"'
check TC-16 "Worst-Fit: P4 (426 KB) must wait" \
    'grep -A5 -e "-- Worst-Fit --" <<< "$M" | grep -q "P4.*WAIT"'
s=$(num "$M" "at start\s+:\s+\K[0-9]+")
a=$(num "$M" "after malloc\(100 MB\)\s+:\s+\K[0-9]+")
t=$(num "$M" "touching all 100 MB\s+:\s+\K[0-9]+")
f=$(num "$M" "after free\(\)\s+:\s+\K[0-9]+")
check TC-17 "Demand paging: malloc(100 MB) adds < 1 MB to RSS" \
    '(( a - s < 1024 ))'
check TC-18 "Demand paging: touching 100 MB adds > 90 MB to RSS" \
    '(( t - s > 90000 ))'
check TC-19 "free(): memory returned to the OS" \
    '(( f - s < 1024 ))'

# ---- Tooling: ThreadSanitizer ----
echo "Running ThreadSanitizer check..."
make -s tsan
TS=$(./build/threads 2 1000 2>&1 > /dev/null)
make -s clean all
check TC-20 "ThreadSanitizer reports the race in inc_unsafe only" \
    'has "$TS" "data race .* in inc_unsafe" && ! has "$TS" "in inc_(mutex|atomic)"'

out "--------------------------------------------------------------------------"
out "Total: $((pass + fail))   Passed: $pass   Failed: $fail"
out "Report saved to results/test_report.txt"
exit $(( fail > 0 ))
