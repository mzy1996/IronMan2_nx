/*
 * memprobe.c - compile-proves and hardware-diagnoses the fixed-address guest
 * memory strategy for the Iron Man 2 Switch port.
 *
 * Background: the original game is 32-bit ARM code.  A straightforward port
 * keeps the guest memory model and wants the guest address space to live at a
 * fixed base (the plan inherited from the PS Vita port used 0x98000000), so the
 * guest's 32-bit pointers can be relocated by a constant offset or mapped
 * verbatim.  On Horizon there is no mmap()/MAP_FIXED, so the only ways to get a
 * virtual range at a chosen address are:
 *
 *   A) svcMapMemory(dst_fixed, src_heap_range, size)
 *      - "alias" API, normally used for guard pages: the *source* range keeps
 *        its physical pages but becomes Perm_None (inaccessible) and the same
 *        pages become visible at dst_fixed.  Requires MemState_MapAllowed on the
 *        source and a free destination range.
 *
 *   B) svcCreateTransferMemory(&h, src, size, perm) + svcMapTransferMemory(h,
 *      dst_fixed, size, perm)
 *      - svcCreateTransferMemory *removes* the source range from the process's
 *        address space (the transfer memory object owns it); it can only be
 *        accessed again through svcMapTransferMemory at a caller-chosen address.
 *      - svcMapTransferMemory is documented as privileged for applications in
 *        libnx (tmem.h) - this probe logs the real return code on hardware.
 *
 * The task brief also asked for svcMapMemory(0x98000000, handle, size) after
 * svcCreateTransferMemory().  That combination mixes the two APIs: the second
 * argument of svcMapMemory() is a *pointer*, not a kernel handle.  It is kept
 * below as an explicit negative control so the hardware log documents the
 * failure, followed by the two correct variants.
 *
 * Everything here is called from main() only after the log file is usable; it
 * never runs during libnx startup.  Without hardware only the compile/link
 * result is verified.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <malloc.h>

#include <switch.h>

#include "probe.h"

/* One page-aligned 64 KiB block; big enough to be realistic, small enough to
 * allocate twice on a homebrew heap. */
#define PROBE_MAP_SIZE   0x00010000ULL
#define PROBE_MAP_ALIGN  0x00010000ULL

static unsigned char s_static_block[0x1000];

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static void logPointer(const char *label, const void *ptr)
{
    uintptr_t value = (uintptr_t)ptr;

    probeLog("  %-38s = 0x%016" PRIx64 " (%" PRIu64 ")  fits_in_32_bits=%s",
             label, (uint64_t)value, (uint64_t)value,
             (value <= 0xFFFFFFFFULL) ? "YES" : "NO");
}

static void logProcessInfo(const char *label, u32 info_id)
{
    u64 value = 0;
    Result rc = svcGetInfo(&value, info_id, CUR_PROCESS_HANDLE, 0);

    if (R_SUCCEEDED(rc))
        probeLog("  %-38s = 0x%016" PRIx64 " (%" PRIu64 ")",
                 label, (uint64_t)value, (uint64_t)value);
    else
        probeLog("  %-38s = <error rc=0x%08x module=%u desc=%u>",
                 label, rc, R_MODULE(rc), R_DESCRIPTION(rc));
}

static const char *memoryTypeName(u32 type)
{
    switch (type & 0xFFu) {
    case MemType_Unmapped:  return "Unmapped";
    case MemType_Io:        return "Io";
    case MemType_Normal:    return "Normal";
    case MemType_CodeStatic:return "CodeStatic";
    case MemType_CodeMutable:return "CodeMutable";
    case MemType_Heap:      return "Heap";
    case MemType_SharedMem: return "SharedMem";
    case MemType_WeirdMappedMem: return "WeirdMappedMem";
    case MemType_MappedMemory:   return "MappedMemory";
    case MemType_TransferMemIsolated: return "TransferMemIsolated";
    case MemType_TransferMem:         return "TransferMem";
    case MemType_ThreadLocal: return "ThreadLocal";
    default:                return "Other";
    }
}

static void logQueryMemory(u64 addr)
{
    MemoryInfo mi;
    u32 pageinfo = 0;
    Result rc;

    memset(&mi, 0, sizeof(mi));
    rc = svcQueryMemory(&mi, &pageinfo, addr);

    if (R_SUCCEEDED(rc)) {
        probeLog("  query 0x%016" PRIx64 ": map=[0x%016" PRIx64 " +0x%" PRIx64
                 ") type=%u(%s) attr=0x%08x perm=0x%x pageinfo=0x%08x",
                 addr, (uint64_t)mi.addr, (uint64_t)mi.size,
                 mi.type, memoryTypeName(mi.type), mi.attr, mi.perm, pageinfo);
    } else {
        probeLog("  query 0x%016" PRIx64 ": <error rc=0x%08x module=%u desc=%u>",
                 addr, rc, R_MODULE(rc), R_DESCRIPTION(rc));
    }
}

static void patternTest(const char *what, void *dst)
{
    volatile unsigned char *p = (volatile unsigned char *)dst;

    p[0] = 0x5A;
    p[PROBE_MAP_SIZE - 1] = 0xC3;

    probeLog("  %s write/read-back: [0]=0x%02x (want 0x5a) [end]=0x%02x (want 0xc3)",
             what, p[0], p[PROBE_MAP_SIZE - 1]);
}

/* ------------------------------------------------------------------------- */
/* Variant A: svcMapMemory() alias of own heap memory at a fixed address      */
/* ------------------------------------------------------------------------- */

static void probeMapMemoryAlias(void *src, u64 dst_addr)
{
    Result rc_map;
    Result rc_unmap;

    probeLog("--- variant A: svcMapMemory(fixed dst, own heap page) ---");
    probeLog("  src=%p dst=0x%016" PRIx64 " size=0x%llx", src, dst_addr,
             (unsigned long long)PROBE_MAP_SIZE);

    rc_map = svcMapMemory((void *)(uintptr_t)dst_addr, src, (u64)PROBE_MAP_SIZE);
    probeLog("  svcMapMemory(0x%016" PRIx64 ", %p, 0x%llx) = 0x%08x module=%u desc=%u",
             dst_addr, src, (unsigned long long)PROBE_MAP_SIZE,
             rc_map, R_MODULE(rc_map), R_DESCRIPTION(rc_map));

    if (R_SUCCEEDED(rc_map)) {
        logQueryMemory(dst_addr);
        patternTest("alias", (void *)(uintptr_t)dst_addr);

        rc_unmap = svcUnmapMemory((void *)(uintptr_t)dst_addr, src, (u64)PROBE_MAP_SIZE);
        probeLog("  svcUnmapMemory(0x%016" PRIx64 ", %p, 0x%llx) = 0x%08x",
                 dst_addr, src, (unsigned long long)PROBE_MAP_SIZE, rc_unmap);
    }
}

/* ------------------------------------------------------------------------- */
/* Variant B: transfer memory mapped at a fixed address                      */
/* ------------------------------------------------------------------------- */

static void probeTransferMemoryMap(void *src, const u64 *dst_addrs, size_t dst_count)
{
    Handle  tmem = INVALID_HANDLE;
    Result  rc;
    Result  rc_unmap;
    size_t  i;

    probeLog("--- variant B: svcCreateTransferMemory + svcMapTransferMemory ---");
    probeLog("  backing=%p size=0x%llx perm=Perm_Rw", src,
             (unsigned long long)PROBE_MAP_SIZE);
    probeLog("  NOTE: after creation the backing range is no longer mapped in this");
    probeLog("  process; it is only reachable through the new mapping.");

    rc = svcCreateTransferMemory(&tmem, src, (size_t)PROBE_MAP_SIZE, Perm_Rw);
    probeLog("  svcCreateTransferMemory -> handle=0x%08x rc=0x%08x module=%u desc=%u",
             (unsigned)tmem, rc, R_MODULE(rc), R_DESCRIPTION(rc));

    if (R_FAILED(rc)) {
        probeLog("  cannot continue variant B");
        return;
    }

    /*
     * Negative control requested by the task brief: pass the *handle* where
     * svcMapMemory() expects a source pointer.  Expected to fail (the handle
     * value is not a mapped, page-aligned address).
     */
    {
        u64 dst_addr = dst_addrs[0];

        Result rc_bad = svcMapMemory((void *)(uintptr_t)dst_addr,
                                     (void *)(uintptr_t)tmem,
                                     (u64)PROBE_MAP_SIZE);
        probeLog("  NEGATIVE CONTROL svcMapMemory(0x%016" PRIx64 ", (void*)handle=0x%08x, 0x%llx)"
                 " = 0x%08x module=%u desc=%u  (expected FAILURE)",
                 dst_addr, (unsigned)tmem, (unsigned long long)PROBE_MAP_SIZE,
                 rc_bad, R_MODULE(rc_bad), R_DESCRIPTION(rc_bad));

        rc_unmap = svcUnmapMemory((void *)(uintptr_t)dst_addr,
                                  (void *)(uintptr_t)tmem,
                                  (u64)PROBE_MAP_SIZE);
        probeLog("  svcUnmapMemory(...) cleanup = 0x%08x", rc_unmap);
    }

    /* Correct call for this variant, tried at every candidate base. */
    for (i = 0; i < dst_count; i++) {
        u64 dst_addr = dst_addrs[i];
        Result rc_map = svcMapTransferMemory(tmem, (void *)(uintptr_t)dst_addr,
                                             (size_t)PROBE_MAP_SIZE, Perm_Rw);

        probeLog("  svcMapTransferMemory(handle=0x%08x, 0x%016" PRIx64 ", 0x%llx, Perm_Rw)"
                 " = 0x%08x module=%u desc=%u",
                 (unsigned)tmem, dst_addr, (unsigned long long)PROBE_MAP_SIZE,
                 rc_map, R_MODULE(rc_map), R_DESCRIPTION(rc_map));

        if (R_SUCCEEDED(rc_map)) {
            logQueryMemory(dst_addr);
            patternTest("transfer-memory", (void *)(uintptr_t)dst_addr);

            rc_unmap = svcUnmapTransferMemory(tmem, (void *)(uintptr_t)dst_addr,
                                              (size_t)PROBE_MAP_SIZE);
            probeLog("  svcUnmapTransferMemory = 0x%08x", rc_unmap);
        }
    }

    svcCloseHandle(tmem);
    probeLog("  svcCloseHandle(transfer memory) done");
    /* Intentionally do NOT free(src): its pages were handed to the transfer
     * memory object.  Freeing it would corrupt the libnx heap. */
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

void probeMemory(void)
{
    static const u64 candidates[] = {
        0x98000000ULL,   /* base inherited from the PS Vita port plan */
        0xA0000000ULL,
        0x80000000ULL,
        0x40000000ULL
    };
    const size_t candidate_count = sizeof(candidates) / sizeof(candidates[0]);

    void  *heap_small = NULL;
    void  *heap_block = NULL;
    void  *alias_src  = NULL;
    void  *tmem_src   = NULL;
    u64    alias_base = 0, alias_size = 0;
    Result rc;
    size_t i;

    probeLog("============ fixed-address guest memory probe ============");
    probeLog("compile-time: sizeof(void*)=%u sizeof(uintptr_t)=%u sizeof(size_t)=%u",
             (unsigned)sizeof(void *), (unsigned)sizeof(uintptr_t), (unsigned)sizeof(size_t));

    probeLog("--- pointer-width evidence (runtime values) ---");
    logPointer("&s_static_block (static array)", s_static_block);

    heap_small = malloc(64);
    heap_block = malloc((size_t)PROBE_MAP_SIZE);
    logPointer("malloc(64)", heap_small);
    logPointer("malloc(0x10000)", heap_block);

    probeLog("--- svcGetInfo address-space facts ---");
    logProcessInfo("InfoType_IsApplication", InfoType_IsApplication);
    logProcessInfo("InfoType_AslrRegionAddress", InfoType_AslrRegionAddress);
    logProcessInfo("InfoType_AslrRegionSize", InfoType_AslrRegionSize);
    logProcessInfo("InfoType_AliasRegionAddress", InfoType_AliasRegionAddress);
    logProcessInfo("InfoType_AliasRegionSize", InfoType_AliasRegionSize);
    logProcessInfo("InfoType_HeapRegionAddress", InfoType_HeapRegionAddress);
    logProcessInfo("InfoType_HeapRegionSize", InfoType_HeapRegionSize);
    logProcessInfo("InfoType_StackRegionAddress", InfoType_StackRegionAddress);
    logProcessInfo("InfoType_StackRegionSize", InfoType_StackRegionSize);
    logProcessInfo("InfoType_TotalMemorySize", InfoType_TotalMemorySize);
    logProcessInfo("InfoType_UsedMemorySize", InfoType_UsedMemorySize);
    logProcessInfo("InfoType_TotalNonSystemMemorySize", InfoType_TotalNonSystemMemorySize);
    logProcessInfo("InfoType_UsedNonSystemMemorySize", InfoType_UsedNonSystemMemorySize);
    logProcessInfo("InfoType_TransferMemoryHint", InfoType_TransferMemoryHint);

    probeLog("--- current mapping at each candidate base ---");
    for (i = 0; i < candidate_count; i++)
        logQueryMemory(candidates[i]);

    /* --------------------------------------------------------------------- */
    /* Variant A needs a mapped, page-aligned source block.                  */
    /* --------------------------------------------------------------------- */
    alias_src = memalign((size_t)PROBE_MAP_ALIGN, (size_t)PROBE_MAP_SIZE);
    logPointer("memalign(0x10000, 0x10000) for alias", alias_src);

    if (alias_src != NULL) {
        memset(alias_src, 0xA5, (size_t)PROBE_MAP_SIZE);
        probeMapMemoryAlias(alias_src, candidates[0]);
    }

    /* --------------------------------------------------------------------- */
    /* Variant B: svcCreateTransferMemory() consumes its source range.       */
    /* --------------------------------------------------------------------- */
    tmem_src = memalign((size_t)PROBE_MAP_ALIGN, (size_t)PROBE_MAP_SIZE);
    logPointer("memalign(0x10000, 0x10000) for tmem", tmem_src);

    if (tmem_src != NULL) {
        memset(tmem_src, 0x5A, (size_t)PROBE_MAP_SIZE);
        probeTransferMemoryMap(tmem_src, candidates, candidate_count);
    }

    /*
     * If the first candidate is not mappable, try the remaining ones with the
     * alias API (cheap, does not consume the source range on failure).
     */
    if (alias_src != NULL) {
        probeLog("--- variant A fallback candidates ---");
        for (i = 1; i < candidate_count; i++)
            probeMapMemoryAlias(alias_src, candidates[i]);
    }

    /*
     * Diagnostic: the alias region (returned by svcGetInfo) is the address
     * range the kernel normally uses for mappings.  A fixed-address plan is
     * only realistic inside a range the kernel is willing to map, so log a
     * mid-region address there.  This is data collection, not a strategy.
     */
    rc = svcGetInfo(&alias_base, InfoType_AliasRegionAddress, CUR_PROCESS_HANDLE, 0);
    if (R_SUCCEEDED(rc))
        (void)svcGetInfo(&alias_size, InfoType_AliasRegionSize, CUR_PROCESS_HANDLE, 0);

    if (R_SUCCEEDED(rc) && alias_size >= PROBE_MAP_SIZE) {
        u64 mid = (alias_base + (alias_size / 2)) & ~(PROBE_MAP_ALIGN - 1);
        probeLog("--- alias-region midpoint diagnostic (base=0x%016" PRIx64
                 " size=0x%016" PRIx64 ") ---", alias_base, alias_size);
        if (alias_src != NULL)
            probeMapMemoryAlias(alias_src, mid);
    }

    free(heap_small);
    free(heap_block);
    /* alias_src/tmem_src are intentionally leaked: the probe exits immediately
     * and their pages may no longer belong to the libnx heap. */

    probeLog("============ fixed-address guest memory probe end ============");
}
