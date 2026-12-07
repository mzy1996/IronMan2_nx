#!/usr/bin/env bash
# Builds the differential CPU test: the same C body for the ARMv6 guest (run by the interpreter) and
# for the host (reference), then compares the published results.
set -e
cd "$(dirname "$0")"
DKP=${DEVKITPRO:-/opt/devkitpro}
ARM=$DKP/devkitARM/bin/arm-none-eabi-
mkdir -p build

echo "== guest (ARMv6, softfp/VFP) =="
$ARM"gcc" -march=armv6 -marm -mthumb-interwork -mfloat-abi=softfp -mfpu=vfp -O2 \
    -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -nostartfiles \
    -Ttext=0x98000000 -Wl,-e,_start -Wl,--no-warn-rwx-segments \
    -DGUEST -o build/guest.elf guest_main.c guest_tests.c asmtest.S -lgcc
$ARM"objcopy" -O binary build/guest.elf build/guest.bin
$ARM"objdump" -d build/guest.elf | grep -cE '^\s+[0-9a-f]+:' | sed 's/^/instrucciones ARM: /'

echo "== host reference =="
gcc -O2 -o build/host_ref host_main.c

echo "== interpreter =="
gcc -O2 -g -Wall -Wextra -Wno-unused-parameter -o build/cpu_test cpu_test.c \
    ../src/cpu/cpu_arm.c ../src/cpu/cpu_thumb.c ../src/cpu/cpu_vfp.c ../src/cpu/cpu_mem.c -lm

echo "== run =="
# The msys2 (Cygwin) runtime dies at startup when the executable lives on some volumes
# (NtCreateDirectoryObject ... 0xC0000022), so run copies from a local temp directory.
RUN=$(mktemp -d 2>/dev/null || echo "${TMPDIR:-/tmp}/cpu_test.$$")
mkdir -p "$RUN"
cp -f build/host_ref build/cpu_test build/guest.bin "$RUN"/
(cd "$RUN" && ./host_ref > ref.txt && ./cpu_test guest.bin > interp.txt)
cp -f "$RUN/ref.txt" build/ref.txt
cp -f "$RUN/interp.txt" build/interp.txt
rm -rf "$RUN"
echo "--- ref ---";  cat build/ref.txt
echo "--- interp ---"; cat build/interp.txt
if diff -u build/ref.txt build/interp.txt > build/diff.txt; then
    echo "RESULTADO: OK (interprete == nativo)"
else
    echo "RESULTADO: DIFERENCIAS"; head -40 build/diff.txt
    exit 1
fi
