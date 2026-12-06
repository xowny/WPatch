// WPatch - language-specific exception handler for the freestanding build.
//
// Why this file exists
// --------------------
// clang emits MSVC-style SEH for __try/__except on the msvc target by writing a
// scope table into .xdata and pointing the function's UNWIND_INFO at the
// language-specific handler __C_specific_handler. That symbol normally comes
// from the CRT, which this project deliberately does not link, so the link fails
// with "undefined symbol: __C_specific_handler".
//
// ntdll.dll exports a working implementation - it is the same one vcruntime
// forwards to - but the Windows SDK's ntdll.lib ships no import stub for it, so
// the linker cannot reach it either. Verified, not assumed:
//   llvm-readobj --coff-exports C:/Windows/System32/ntdll.dll | grep specific
//     -> Name: __C_specific_handler
//   grep -c __C_specific_handler <sdk>/um/x64/ntdll.lib
//     -> 0
//
// So the symbol is defined here and forwarded. That keeps the import table at
// KERNEL32 + USER32: no new DLL dependency is introduced, and the scope-table
// walk stays Microsoft's code instead of becoming ours. Reimplementing the
// dispatcher to avoid a dependency on a module the loader has already mapped
// would be the wrong trade - the risk is real and the saving is imaginary.
//
// Resolution is eager (wp_seh_init, called before any barrier can run) with the
// lazy path kept as a net for the case where a barrier fires first. If it never
// resolves, the handler answers "continue search", which is the conservative
// answer: the exception propagates exactly as it would with no barrier at all.
#include "wpatch.h"

// EXCEPTION_DISPOSITION, from winnt.h. Only these two are reachable from here.
#define WP_EXCEPTION_CONTINUE_EXECUTION 0
#define WP_EXCEPTION_CONTINUE_SEARCH    1

// x64 has a single calling convention, so no explicit one is needed. The
// signature is fixed by the ABI; it is not a local choice.
typedef i32 (*WpLanguageHandler)(void* exception_record,
                                 void* establisher_frame,
                                 void* context_record,
                                 void* dispatcher_context);

static WpLanguageHandler g_handler = WP_NULL;

void wp_seh_init(void) {
    if (g_handler) return;
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (!ntdll) return;
    void* p = GetProcAddress(ntdll, "__C_specific_handler");
    if (p) g_handler = (WpLanguageHandler)p;
}

BOOL wp_seh_ready(void) { return g_handler ? WP_TRUE : WP_FALSE; }

// The handler the compiler's .xdata points at. The name and C linkage are
// required by the ABI: renaming this breaks every __try in the plugin.
extern "C" i32 __C_specific_handler(void* exception_record,
                                    void* establisher_frame,
                                    void* context_record,
                                    void* dispatcher_context) {
    if (!g_handler) wp_seh_init();
    if (!g_handler) return WP_EXCEPTION_CONTINUE_SEARCH;
    return g_handler(exception_record, establisher_frame, context_record,
                     dispatcher_context);
}
