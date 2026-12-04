#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "guest_dep.h"

int guest_dep_fetch_runs(void) {
    int ran = 0;
    unsigned char* page = (unsigned char*)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!page) return -1;
    page[0] = 0xC3;
    __try {
        ((void (*)(void))(void*)page)();
        ran = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ran = 0;
    }
    VirtualFree(page, 0, MEM_RELEASE);
    return ran;
}

int guest_dep_traps_needed(const guest_dep_state_t* s) { return !s || s->fetch_runs != 0; }
