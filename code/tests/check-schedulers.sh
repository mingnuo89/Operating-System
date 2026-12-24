#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
cc -D__riscv_xlen=64 -fno-builtin -ffunction-sections -fdata-sections \
    -I libs -I kern/debug -I kern/process -I kern/schedule \
    -I kern/mm -I kern/trap -I kern/driver \
    tests/schedulers.c tools/test_lab6.c \
    kern/schedule/default_sched_stride.c kern/schedule/default_sched_hrrn.c \
    -Wl,--gc-sections -o "$test_dir/schedulers"
"$test_dir/schedulers"
