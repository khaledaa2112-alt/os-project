#!/usr/bin/env bash
#
# run.sh - Build and run the Operating Systems project modules.
#
# Usage:
#   ./scripts/run.sh                 interactive menu
#   ./scripts/run.sh <command>       non-interactive mode
#
# Commands: process | threads | deadlock | memory | all | tsan | test | info | clean
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$ROOT/build"
RESULTS="$ROOT/results"
MODULES=(process threads deadlock memory)

cd "$ROOT"

log() { printf '[%s] %s\n' "$(date +%H:%M:%S)" "$*"; }
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

check_deps() {
    local missing=()
    for cmd in gcc make ps; do
        command -v "$cmd" >/dev/null 2>&1 || missing+=("$cmd")
    done
    (( ${#missing[@]} == 0 )) ||
        die "missing tools: ${missing[*]} (sudo apt install build-essential procps)"
}

build() {
    log "Building all modules..."
    make -s all
    log "Build completed."
}

system_info() {
    echo "Date      : $(date '+%Y-%m-%d %H:%M:%S')"
    echo "OS        : $(. /etc/os-release && echo "$PRETTY_NAME")"
    echo "Kernel    : $(uname -r)"
    echo "CPU cores : $(nproc)"
    echo "Memory    : $(free -h | awk '/^Mem:/ {print $2}')"
    echo "Compiler  : $(gcc --version | head -n 1)"
}

# Run one module, show its output and save it to a timestamped log file
run_module() {
    local name=$1
    [[ -x "$BUILD/$name" ]] || build
    mkdir -p "$RESULTS"

    local logfile="$RESULTS/${name}_$(date +%Y%m%d_%H%M%S).log"
    { echo "### Module: $name"; system_info; echo; } > "$logfile"

    log "Running module: $name"
    local start end
    start=$(date +%s.%N)
    if ! "$BUILD/$name" | tee -a "$logfile"; then
        log "Module '$name' exited with an error."
    fi
    end=$(date +%s.%N)

    awk -v s="$start" -v e="$end" 'BEGIN { printf "\nElapsed: %.2f s\n", e - s }' |
        tee -a "$logfile"
    log "Output saved to ${logfile#"$ROOT"/}"
}

run_all() {
    build
    for m in "${MODULES[@]}"; do
        run_module "$m"
    done
}

# Rebuild with ThreadSanitizer, check the threads module for data races,
# then restore the normal build
tsan_check() {
    mkdir -p "$RESULTS"
    log "Building with ThreadSanitizer..."
    make -s tsan
    "$BUILD/threads" 2 1000 > /dev/null 2> "$RESULTS/tsan_report.txt" || true
    echo "---- ThreadSanitizer summary ----"
    grep SUMMARY "$RESULTS/tsan_report.txt" || echo "No data race reported."
    log "Full report: results/tsan_report.txt"
    log "Restoring normal build..."
    make -s clean all
}

usage() {
    sed -n '3,10p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

menu() {
    while true; do
        cat << 'MENU'

==================================================
   Operating Systems Project - Main Menu
==================================================
   1) Process creation (fork / exec / wait)
   2) Threads and mutual exclusion
   3) Deadlock and prevention
   4) Memory allocation
   5) Run all modules
   6) ThreadSanitizer race check
   7) Run automated tests
   8) System information
   9) Clean build
   0) Exit
==================================================
MENU
        read -rp "Select an option: " choice || exit 0
        case $choice in
            1) run_module process ;;
            2) run_module threads ;;
            3) run_module deadlock ;;
            4) run_module memory ;;
            5) run_all ;;
            6) tsan_check ;;
            7) "$ROOT/tests/run_tests.sh" || true ;;
            8) system_info ;;
            9) make -s clean && log "Build directory removed." ;;
            0) log "Goodbye."; exit 0 ;;
            *) echo "Invalid option: $choice" ;;
        esac
    done
}

check_deps
case "${1:-}" in
    "")                              menu ;;
    process|threads|deadlock|memory) run_module "$1" ;;
    all)                             run_all ;;
    tsan)                            tsan_check ;;
    test)                            "$ROOT/tests/run_tests.sh" ;;
    info)                            system_info ;;
    clean)                           make -s clean && log "Build directory removed." ;;
    -h|--help)                       usage ;;
    *)                               usage; exit 1 ;;
esac
