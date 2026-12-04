/* The real pcrecomp native32 interception over a fake guest module (headless, Windows x86): a native caller reaching a guest
 * entry takes the callback trampoline when DEP traps the fetch, and the ud2 entry trap when it does not. No guest code of
 * the game runs and no security setting is touched: the module's pages are made executable only inside this process, as
 * a process without DEP would find them. Build: CMake target native32_dep_tests (docs/BUILD.md, "Headless tests"). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "dep_arm.h"
#include "guest_dep.h"
#include "native32.h"

const recomp_dispatch_entry_t recomp_dispatch_table[1];
const uint32_t recomp_dispatch_count = 0;
recomp_func_t recomp_lookup_manual(uint32_t va) {
    (void)va;
    return NULL;
}

static int s_checks, s_failures, s_skipped;

#define CHECK(cond)                                      \
    do {                                                 \
        s_checks++;                                      \
        if (!(cond)) {                                   \
            s_failures++;                                \
            printf("FAIL line %d: %s\n", __LINE__, #cond); \
        }                                                \
    } while (0)

#define MODULE_BASE 0x20000000u
#define ENTRY_ADD 0x10u
#define ENTRY_MUL 0x40u
#define ENTRY_UNLISTED 0x80u
#define ENTRY_ONE_BYTE 0x100u
#define ENTRY_AFTER_ONE_BYTE 0x101u
#define ENTRY_RET 0x180u
#define ENTRY_AFTER_RET 0x181u
#define CALLS 2000u

static uint32_t s_lo, s_size;
static const uint8_t k_original[] = { 0xB8, 0x5A, 0x5A, 0x00, 0x00, 0xC2, 0x08, 0x00 }; /* mov eax, 0x5A5A; ret 8 */
static const uint8_t k_trap[] = { 0x0F, 0x0B };
static const uint8_t k_ret[] = { 0xC3, 0x90 };

/* A lifted stdcall(a, b) callee: it keeps ebx, esi and edi as a guest function does, and pops its two arguments. */
static void lifted_add(void) {
    uint32_t a = MEM32(g_esp + 4), b = MEM32(g_esp + 8), kept = g_ebx;
    g_ebx = 0xBAD0BAD0u;
    g_eax = a + b * 10u;
    g_ebx = kept;
    g_esp += 12;
}

static void lifted_mul(void) {
    uint32_t a = MEM32(g_esp + 4), b = MEM32(g_esp + 8), kept = g_esi;
    g_esi = 0xBAD1BAD1u;
    g_eax = a * b;
    g_esi = kept;
    g_esp += 12;
}

/* fn(a, b) stdcall from native code, with ebx, esi and edi set and checked, and the stack checked: *intact is 1 when they
 * and esp came back as they went in. */
static __declspec(naked) uint32_t __cdecl call_checked(uint32_t fn, uint32_t a, uint32_t b, uint32_t* intact) {
    __asm {
        push ebp
        mov  ebp, esp
        push ebx
        push esi
        push edi
        mov  ebx, 0x11111111
        mov  esi, 0x22222222
        mov  edi, 0x33333333
        push dword ptr [ebp + 16]
        push dword ptr [ebp + 12]
        call dword ptr [ebp + 8]
        lea  ecx, [ebp - 12]
        cmp  esp, ecx
        jne  bad
        cmp  ebx, 0x11111111
        jne  bad
        cmp  esi, 0x22222222
        jne  bad
        cmp  edi, 0x33333333
        jne  bad
        mov  ecx, [ebp + 20]
        mov  dword ptr [ecx], 1
        jmp  done
    bad:
        mov  ecx, [ebp + 20]
        mov  dword ptr [ecx], 0
    done:
        lea  esp, [ebp - 12]
        pop  edi
        pop  esi
        pop  ebx
        pop  ebp
        ret
    }
}

static uint32_t call_entry(uint32_t offset, uint32_t a, uint32_t b, uint32_t* intact) {
    return call_checked(s_lo + offset, a, b, intact);
}

static void plant_originals(void) {
    static const uint32_t offsets[] = { ENTRY_ADD, ENTRY_MUL, ENTRY_UNLISTED, ENTRY_ONE_BYTE };
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) memcpy((void*)(uintptr_t)(s_lo + offsets[i]), k_original, sizeof k_original);
    memcpy((void*)(uintptr_t)(s_lo + ENTRY_RET), k_ret, sizeof k_ret);
}

static int bytes_are(uint32_t offset, const uint8_t* want, size_t n) { return memcmp((void*)(uintptr_t)(s_lo + offset), want, n) == 0; }

/* Native code in a writable executable page, as the game's SelfMod section is: it pushes 6 and 7 and calls the entry of
 * lifted_mul, which pops them. */
static uint32_t make_native_caller(void) {
    uint8_t code[16];
    uint32_t target = s_lo + ENTRY_MUL;
    uint8_t* page = (uint8_t*)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!page) return 0;
    code[0] = 0x6A, code[1] = 0x06;
    code[2] = 0x6A, code[3] = 0x07;
    code[4] = 0xB8;
    memcpy(code + 5, &target, 4);
    code[9] = 0xFF, code[10] = 0xD0;
    code[11] = 0xC2, code[12] = 0x08, code[13] = 0x00;
    memcpy(page, code, 14);
    return (uint32_t)(uintptr_t)page;
}

static void run_calls(void) {
    uint32_t intact = 0, esp_after_first = 0;
    int all_intact = 1, all_right = 1;
    for (uint32_t i = 0; i < CALLS; i++) {
        uint32_t r = call_entry(ENTRY_ADD, i, i + 1u, &intact);
        all_intact &= (int)intact;
        all_right &= r == i + (i + 1u) * 10u;
        if (!i) esp_after_first = g_esp;
    }
    CHECK(all_right);
    CHECK(all_intact);
    CHECK(g_esp == esp_after_first);
    CHECK(call_entry(ENTRY_MUL, 6, 7, &intact) == 42 && intact);
    CHECK(call_entry(ENTRY_MUL, 0xFFFF, 0x10001, &intact) == 0xFFFFFFFFu && intact);
}

static void run_selfmod(void) {
    uint32_t intact = 0, page = make_native_caller();
    CHECK(page != 0);
    if (!page) return;
    for (int i = 0; i < 100; i++) CHECK(call_checked(page, 0, 0, &intact) == 42 && intact);
    VirtualFree((void*)(uintptr_t)page, 0, MEM_RELEASE);
}

static void test_dep_traps_the_fetch(const guest_dep_state_t* st) {
    if (st->fetch_runs != 0) {
        s_skipped++;
        printf("SKIP DEP phase: this process does not enforce DEP (the ud2 phase below is the one that applies)\n");
        return;
    }
    run_calls();
    run_selfmod();
}

static void test_a_process_without_dep_runs_the_original_bytes_until_armed(void) {
    DWORD old = 0;
    uint32_t intact = 0;
    guest_dep_arm_result_t r;
    CHECK(VirtualProtect((void*)(uintptr_t)s_lo, s_size, PAGE_EXECUTE_READWRITE, &old));
    plant_originals();
    CHECK(call_entry(ENTRY_ADD, 3, 4, &intact) == 0x5A5A && intact); /* the hazard: shipping bytes, beside the lift */

    {
        recomp_dispatch_entry_t armed_table[6];
        armed_table[0].address = s_lo + ENTRY_ADD, armed_table[0].func = lifted_add;
        armed_table[1].address = s_lo + ENTRY_MUL, armed_table[1].func = lifted_mul;
        armed_table[2].address = s_lo + ENTRY_ONE_BYTE, armed_table[2].func = lifted_mul;
        armed_table[3].address = s_lo + ENTRY_AFTER_ONE_BYTE, armed_table[3].func = lifted_mul;
        armed_table[4].address = s_lo + ENTRY_RET, armed_table[4].func = lifted_mul;
        armed_table[5].address = s_lo + ENTRY_AFTER_RET, armed_table[5].func = lifted_mul;
        CHECK(guest_dep_arm_table(armed_table, 6, s_lo, s_lo + s_size, &r));
        CHECK(r.entries == 6 && r.planned == 4 && r.armed == 4);
    }
    CHECK(bytes_are(ENTRY_ADD, k_trap, sizeof k_trap));
    CHECK(bytes_are(ENTRY_MUL, k_trap, sizeof k_trap));
    CHECK(bytes_are(ENTRY_ONE_BYTE, k_trap, sizeof k_trap)); /* a function that is not a ret keeps its trap */
    CHECK(bytes_are(ENTRY_RET, k_ret, 1));                   /* a lone ret runs the same natively and gives way */
    CHECK(bytes_are(ENTRY_AFTER_RET, k_trap, sizeof k_trap));
    CHECK(bytes_are(ENTRY_UNLISTED, k_original, sizeof k_original));

    run_calls();
    run_selfmod();
}

static void test_arming_that_cannot_be_established_is_reported(void) {
    guest_dep_arm_result_t r;
    recomp_dispatch_entry_t unlisted[1];
    unlisted[0].address = s_lo + ENTRY_UNLISTED;
    unlisted[0].func = lifted_add;
    CHECK(!guest_dep_arm_table(unlisted, 1, s_lo, s_lo + s_size, &r));
    CHECK(r.planned == 1 && r.armed == 0);
    CHECK(bytes_are(ENTRY_UNLISTED, k_original, sizeof k_original)); /* nothing patched that native32 does not answer */
    CHECK(!guest_dep_arm_table(unlisted, 1, s_lo + s_size, s_lo + s_size + 16, &r) && r.planned == 0);
    CHECK(!guest_dep_arm_table(NULL, 0, s_lo, s_lo + s_size, &r) && r.planned == 0 && r.armed == 0);
    CHECK(!guest_dep_arm_table(unlisted, 1, s_lo, s_lo + s_size, NULL));
}

int main(void) {
    char sys[MAX_PATH];
    guest_dep_state_t st;
    recomp_dispatch_entry_t registered[6];
    IMAGE_NT_HEADERS32* nt;
    IMAGE_SECTION_HEADER* s;
    native32_init();
    memset(&st, 0, sizeof st);
    st.fetch_runs = guest_dep_fetch_runs();
    GetSystemDirectoryA(sys, MAX_PATH);
    strcat(sys, "\\version.dll");
    if (!native32_map(sys, MODULE_BASE)) {
        printf("FAIL: cannot map %s at 0x%08X\n", sys, MODULE_BASE);
        return 1;
    }
    nt = (IMAGE_NT_HEADERS32*)(uintptr_t)(MODULE_BASE + ((IMAGE_DOS_HEADER*)(uintptr_t)MODULE_BASE)->e_lfanew);
    for (s = IMAGE_FIRST_SECTION(nt); s < IMAGE_FIRST_SECTION(nt) + nt->FileHeader.NumberOfSections; s++)
        if (s->Characteristics & IMAGE_SCN_MEM_EXECUTE) break;
    if (s == IMAGE_FIRST_SECTION(nt) + nt->FileHeader.NumberOfSections) {
        printf("FAIL: the module has no code section\n");
        return 1;
    }
    s_lo = MODULE_BASE + s->VirtualAddress;
    s_size = s->Misc.VirtualSize ? s->Misc.VirtualSize : s->SizeOfRawData;
    if (s_size < 0x200) {
        printf("FAIL: the code section is too small\n");
        return 1;
    }
    registered[0].address = s_lo + ENTRY_ADD, registered[0].func = lifted_add;
    registered[1].address = s_lo + ENTRY_MUL, registered[1].func = lifted_mul;
    registered[2].address = s_lo + ENTRY_ONE_BYTE, registered[2].func = lifted_mul;
    registered[3].address = s_lo + ENTRY_AFTER_ONE_BYTE, registered[3].func = lifted_mul;
    registered[4].address = s_lo + ENTRY_RET, registered[4].func = lifted_mul;
    registered[5].address = s_lo + ENTRY_AFTER_RET, registered[5].func = lifted_mul;
    native32_set_dispatch(registered, 6);
    plant_originals();

    test_dep_traps_the_fetch(&st);
    test_a_process_without_dep_runs_the_original_bytes_until_armed();
    test_arming_that_cannot_be_established_is_reported();
    printf("native32_dep_tests: %d checks, %d failures, %d skipped\n", s_checks, s_failures, s_skipped);
    return s_failures ? 1 : 0;
}
