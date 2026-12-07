#!/usr/bin/env bash
# Host test build: interpreter + guest runtime ELF + syscall layer + null GL.
set -e
cd "$(dirname "$0")"
mkdir -p build
gcc -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-variable -Wno-unused-but-set-variable \
    -I../shim/include -o build/ironman2_host \
    ../src/host/main_host.c ../src/host/nx_sys.c ../src/host/nx_loader.c ../src/host/nx_plat_host.c \
    ../src/host/nx_gl_dispatch.c ../src/host/nx_gl_null.c ../src/host/nx_gl_soft.c ../src/host/nx_gl_host.c ../src/host/nx_inflate.c \
    ../src/cpu/cpu_arm.c ../src/cpu/cpu_thumb.c ../src/cpu/cpu_vfp.c ../src/cpu/cpu_mem.c \
    -lm -lpthread
echo "construido build/ironman2_host"
