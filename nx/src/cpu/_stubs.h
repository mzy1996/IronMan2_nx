#include <stdint.h>
#include <stdarg.h>
typedef struct Cpu Cpu;
void nx_logf(const char *fmt, ...);
uint32_t nx_sys_dispatch(Cpu *c);
void nx_cpu_fault(Cpu *c, uint32_t insn, const char *why);
