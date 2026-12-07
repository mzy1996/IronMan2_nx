// libstdc++'s static initialisers (std::ios_base::Init) use thread-safe guard variables whose
// ARM implementation calls __gthread_* mutex helpers; without a thread library they throw
// __gnu_cxx::__throw_concurrence_broadcast_error and the guest exits(1).  The guest runtime is
// single-threaded during initialisation, so plain guard semantics are enough.
#include <stdint.h>

int __cxa_guard_acquire(uint64_t *guard) { return *(volatile char *)guard == 0; }
void __cxa_guard_release(uint64_t *guard) { *(volatile char *)guard = 1; }
void __cxa_guard_abort(uint64_t *guard) { (void)guard; }
