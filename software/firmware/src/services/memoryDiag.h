#ifndef LOCKBOX_MEMORY_DIAG_H
#define LOCKBOX_MEMORY_DIAG_H

// Bench builds only (-D LKBX_MEM_DIAG, software/scripts/memdiag/README.md).
// Every ten seconds the log gets the internal RAM picture and, for every task
// in the system (the SDK's own included), the core it is pinned to, its
// priority and the least its stack has ever had free:
//
//   Diag M up=<ms> free=<n> largest=<n> lowest=<n> failed=<n> ext=<n> tasks=<n> run=<n>
//   Diag T <name>,<core>,<priority>,<stack left>,<run time>;<name>,...
//   Diag F <part>,<pictures>,...;<part>,...           (services/frameDiag.h)
//   Diag H <name>,<internal bytes>,<blocks>;<name>,...
//
// A core of "-" is a task that may run on either. The run times (and `run`,
// their sum) are present only when FreeRTOS keeps them, and the H lines only
// when the heap records who allocated each block: both are SDK settings the
// bench build turns on (software/scripts/memdiag/sdkconfig.memdiag.defaults).
// Nothing here is in a release build.
//
// Called from the activity log task, so the diagnostics need no task, and no
// stack, of their own.
#ifdef LKBX_MEM_DIAG
void serviceMemoryDiag();
#else
inline void serviceMemoryDiag() {}
#endif

#endif  // LOCKBOX_MEMORY_DIAG_H
