// Guest entry point for the differential test: runs run_all() and publishes the results at a fixed
// guest address, then exits through the "exit" syscall (r7 = 0).
#define RESULTS_ADDR 0x980E0000

int run_all(int *out);

void _start(void) {
    int *out = (int *)RESULTS_ADDR;
    out[0] = run_all(out + 1);
    __asm__ volatile("mov r7, #0\n\tsvc #0" ::: "r7", "memory");
    for (;;) {}
}
