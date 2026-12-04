/* The ud2 entry traps for a process that does not enforce DEP: which entries take them, and whether the probe that decides
 * agrees with what the CPU does here. Build: CMake target guest_dep_tests (docs/BUILD.md, "Headless tests"). */
#include <stdio.h>
#include <string.h>

#include "jpt_guest_dep.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "guest_dep.h"
#endif

static int s_checks, s_failures;

#define CHECK(cond)                                  \
    do {                                             \
        s_checks++;                                  \
        if (!(cond)) {                               \
            s_failures++;                            \
            printf("FAIL line %d: %s\n", __LINE__, #cond); \
        }                                            \
    } while (0)

static size_t plan(const uint32_t* entries, size_t n, uint32_t lo, uint32_t hi, uint32_t* out) {
    return jpt_entry_trap_plan(entries, n, lo, hi, out, NULL, NULL);
}

static void test_every_entry_of_the_text_takes_a_trap(void) {
    const uint32_t entries[] = { 0x401000, 0x401010, 0x4A89A0, 0x63ADAE };
    uint32_t out[4];
    size_t inside = 0;
    CHECK(jpt_entry_trap_plan(entries, 4, 0x401000, 0x63ADB0, out, &inside, NULL) == 4 && inside == 4);
    CHECK(memcmp(out, entries, sizeof entries) == 0);
}

static void test_entries_outside_the_text_are_left_alone(void) {
    const uint32_t entries[] = { 0x400FFE, 0x401000, 0x63ADB0, 0x63B000 };
    uint32_t out[4];
    size_t inside = 99;
    CHECK(jpt_entry_trap_plan(entries, 4, 0x401000, 0x63ADB0, out, &inside, NULL) == 1 && out[0] == 0x401000 && inside == 1);
    CHECK(plan(entries, 4, 0x401000, 0x401000, out) == 0);
    CHECK(plan(entries, 4, 0x63ADB0, 0x401000, out) == 0);
}

static void test_a_trap_never_overlaps_another_and_the_later_entry_wins(void) {
    const uint32_t entries[] = { 0x4A89A0, 0x4A89A1, 0x4A89A2, 0x4A89B0, 0x4A89B1 };
    uint32_t out[5];
    size_t inside = 0;
    size_t n = jpt_entry_trap_plan(entries, 5, 0x401000, 0x63ADB0, out, &inside, NULL);
    CHECK(inside == 5 && n == 3 && out[0] == 0x4A89A0 && out[1] == 0x4A89A2 && out[2] == 0x4A89B1);
    for (size_t i = 1; i < n; i++) CHECK(out[i] - out[i - 1] >= JPT_ENTRY_TRAP_BYTES);
}

static void test_a_one_byte_function_gives_way_to_the_entry_after_it(void) {
    const uint32_t entries[] = { 0x626DF3, 0x626DF4 };
    uint32_t out[2];
    CHECK(plan(entries, 2, 0x401000, 0x63ADB0, out) == 1 && out[0] == 0x626DF4);
}

static int only_ret_gives_way(uint32_t va) { return va == 0x626DF3; }

static void test_the_earlier_entry_stays_trapped_unless_it_is_a_ret(void) {
    const uint32_t ret_pair[] = { 0x626DF3, 0x626DF4 };
    const uint32_t push_pair[] = { 0x610072, 0x610073 };
    uint32_t out[2];
    CHECK(jpt_entry_trap_plan(ret_pair, 2, 0x401000, 0x63ADB0, out, NULL, only_ret_gives_way) == 1 && out[0] == 0x626DF4);
    CHECK(jpt_entry_trap_plan(push_pair, 2, 0x401000, 0x63ADB0, out, NULL, only_ret_gives_way) == 1 && out[0] == 0x610072);
    CHECK(jpt_entry_trap_plan(push_pair, 1, 0x401000, 0x610073, out, NULL, only_ret_gives_way) == 0);
}

static void test_the_last_bytes_of_the_text_hold_a_trap_only_when_both_fit(void) {
    const uint32_t fits[] = { 0x63ADAE };
    const uint32_t last[] = { 0x63ADAF };
    uint32_t out[2];
    CHECK(plan(fits, 1, 0x401000, 0x63ADB0, out) == 1 && out[0] == 0x63ADAE);
    CHECK(plan(last, 1, 0x401000, 0x63ADB0, out) == 0);
}

static void test_repeated_entries_are_not_trapped_twice(void) {
    const uint32_t entries[] = { 0x401000, 0x402000, 0x402000, 0x402004 };
    uint32_t out[4];
    size_t n = plan(entries, 4, 0x401000, 0x63ADB0, out);
    CHECK(n == 3 && out[0] == 0x401000 && out[1] == 0x402000 && out[2] == 0x402004);
}

static void test_degenerate_arguments(void) {
    uint32_t out[1];
    size_t inside = 7;
    const uint32_t one[] = { 0x401000 };
    CHECK(plan(NULL, 1, 0x401000, 0x63ADB0, out) == 0);
    CHECK(jpt_entry_trap_plan(one, 1, 0x401000, 0x63ADB0, NULL, &inside, NULL) == 0 && inside == 0);
    CHECK(plan(one, 0, 0x401000, 0x63ADB0, out) == 0);
}

#ifdef _WIN32
/* The decision rests on one fact about this process: whether a fetch from data runs. It must be what DEP says. */
static void test_the_probe_agrees_with_the_process_dep_state(void) {
    DWORD flags = 0;
    BOOL permanent = FALSE;
    int runs = guest_dep_fetch_runs();
    CHECK(runs == 0 || runs == 1);
    if (GetProcessDEPPolicy(GetCurrentProcess(), &flags, &permanent)) CHECK(runs == ((flags & PROCESS_DEP_ENABLE) ? 0 : 1));
}

static void test_traps_are_needed_unless_the_fetch_faulted(void) {
    guest_dep_state_t s;
    memset(&s, 0, sizeof s);
    s.process_dep = 1;
    CHECK(!guest_dep_traps_needed(&s));
    s.fetch_runs = 1;
    CHECK(guest_dep_traps_needed(&s));
    s.fetch_runs = -1; /* unknown: the traps are armed rather than trusted away */
    CHECK(guest_dep_traps_needed(&s));
    CHECK(guest_dep_traps_needed(NULL));
}

static void test_an_executable_page_runs_what_a_data_page_may_not(void) {
    unsigned char* page = (unsigned char*)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    int ran = 0;
    CHECK(page != NULL);
    if (!page) return;
    page[0] = 0xC3;
    __try {
        ((void (*)(void))(void*)page)();
        ran = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    CHECK(ran);
    VirtualFree(page, 0, MEM_RELEASE);
}
#endif

int main(void) {
    test_every_entry_of_the_text_takes_a_trap();
    test_entries_outside_the_text_are_left_alone();
    test_a_trap_never_overlaps_another_and_the_later_entry_wins();
    test_a_one_byte_function_gives_way_to_the_entry_after_it();
    test_the_earlier_entry_stays_trapped_unless_it_is_a_ret();
    test_the_last_bytes_of_the_text_hold_a_trap_only_when_both_fit();
    test_repeated_entries_are_not_trapped_twice();
    test_degenerate_arguments();
#ifdef _WIN32
    test_the_probe_agrees_with_the_process_dep_state();
    test_traps_are_needed_unless_the_fetch_faulted();
    test_an_executable_page_runs_what_a_data_page_may_not();
#endif
    printf("guest_dep_tests: %d checks, %d failures\n", s_checks, s_failures);
    return s_failures ? 1 : 0;
}
