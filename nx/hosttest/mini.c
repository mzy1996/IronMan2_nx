#include <stdio.h>
#include <stdlib.h>
int main(void){ printf("hello\n"); fflush(stdout); void*p=calloc(1,32*1024*1024); printf("p=%p\n",p); fflush(stdout); return 0; }
