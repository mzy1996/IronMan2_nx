// kubridge (Vita kernel helper) replaced by direct guest-arena mappings on Switch.
#pragma once
#include <stdint.h>
#include <psp2/nx_vita.h>

typedef struct SceKernelAllocMemBlockKernelOpt {
    int size;
    int attr;
    int field_C; // requested base address
    int pad[5];
} SceKernelAllocMemBlockKernelOpt;

#define KU_KERNEL_MEMBLOCK_TYPE_USER_RW SCE_KERNEL_MEMBLOCK_TYPE_USER_RW
#define KU_KERNEL_MEMBLOCK_TYPE_USER_RX SCE_KERNEL_MEMBLOCK_TYPE_USER_RX

int kuKernelAllocMemBlock(const char *name, int type, int size, SceKernelAllocMemBlockKernelOpt *opt);
int kuKernelGetMemBlockBase(int id, void **base);
void *kuKernelCpuUnrestrictedMemcpy(void *dst, const void *src, int len);
void kuKernelFlushCaches(const void *ptr, int len);
