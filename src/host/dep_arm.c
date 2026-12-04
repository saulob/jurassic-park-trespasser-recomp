#include "dep_arm.h"

#include <stdlib.h>

#include "jpt_guest_dep.h"

static int is_ret(uint32_t va) { return *(const uint8_t*)(uintptr_t)va == 0xC3; }

int guest_dep_arm_table(const recomp_dispatch_entry_t* table, uint32_t count, uint32_t lo, uint32_t hi,
                        guest_dep_arm_result_t* out) {
    uint32_t* entries;
    uint32_t* plan;
    guest_dep_arm_result_t r = { 0, 0, 0 };
    if (table && count) {
        entries = (uint32_t*)malloc((size_t)count * 2 * sizeof *entries);
        if (entries) {
            plan = entries + count;
            for (uint32_t i = 0; i < count; i++) entries[i] = table[i].address;
            r.planned = jpt_entry_trap_plan(entries, count, lo, hi, plan, &r.entries, is_ret);
            r.armed = r.planned ? (size_t)native32_lift_in_native(plan, (int)r.planned) : 0;
            free(entries);
        }
    }
    if (out) *out = r;
    return r.planned && r.armed == r.planned;
}
