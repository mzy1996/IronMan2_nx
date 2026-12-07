// ELF32 little-endian loader: maps the guest runtime's PT_LOAD segments into the arena.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nx_host.h"
#include "../cpu/cpu_arm.h"

typedef struct {
    uint32_t p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align;
} elf32_phdr;

typedef struct {
    uint8_t e_ident[16];
    uint16_t e_type, e_machine;
    uint32_t e_version, e_entry, e_phoff, e_shoff, e_flags;
    uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
} elf32_ehdr;

uint32_t nx_load_elf(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        nx_logf("[LOAD] no se encuentra %s", path);
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        nx_logf("[LOAD] lectura corta de %s", path);
        fclose(f);
        free(buf);
        return 0;
    }
    fclose(f);

    elf32_ehdr *eh = (elf32_ehdr *)buf;
    if (memcmp(eh->e_ident, "\x7f" "ELF", 4) || eh->e_ident[4] != 1 || eh->e_ident[5] != 1) {
        nx_logf("[LOAD] %s no es ELF32 LE", path);
        free(buf);
        return 0;
    }
    uint32_t loaded = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        elf32_phdr *ph = (elf32_phdr *)(buf + eh->e_phoff + (uint32_t)i * eh->e_phentsize);
        if (ph->p_type != 1) continue; // PT_LOAD
        if (!nx_guest_ok(ph->p_vaddr, ph->p_memsz)) {
            nx_logf("[LOAD] segmento fuera del arena: vaddr 0x%08X size %u", ph->p_vaddr, ph->p_memsz);
            free(buf);
            return 0;
        }
        uint8_t *dst = nx_guest_ptr(ph->p_vaddr);
        if (ph->p_filesz) memcpy(dst, buf + ph->p_offset, ph->p_filesz);
        if (ph->p_memsz > ph->p_filesz) memset(dst + ph->p_filesz, 0, ph->p_memsz - ph->p_filesz);
        loaded += ph->p_memsz;
        nx_logf("[LOAD] PT_LOAD 0x%08X .. 0x%08X (%u bytes)", ph->p_vaddr, ph->p_vaddr + ph->p_memsz, ph->p_memsz);
    }
    uint32_t entry = eh->e_entry;
    free(buf);
    nx_logf("[LOAD] %s: %u bytes cargados, entry 0x%08X", path, loaded, entry);
    return entry;
}
