// Reference implementation: the same test body compiled for the host, printing the same format.
#include <stdio.h>
#include "guest_tests.c"

int main(void) {
    int out[NRESULTS];
    int n = run_all(out);
    printf("n=%d\n", n);
    for (int i = 0; i < n; i++) printf("r[%d]=%d\n", i, out[i]);
    return 0;
}
