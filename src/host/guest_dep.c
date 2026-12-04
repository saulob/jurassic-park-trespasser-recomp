#include "guest_dep.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dep_arm.h"
#include "host.h"

static guest_dep_state_t s_state;
static int s_probed, s_fallback_active;

static void query_process_dep(guest_dep_state_t* s) {
    DWORD flags = 0;
    BOOL permanent = FALSE;
    s->process_dep = 0;
    s->permanent = 0;
    if (GetProcessDEPPolicy(GetCurrentProcess(), &flags, &permanent)) {
        s->process_dep = (flags & PROCESS_DEP_ENABLE) != 0;
        s->permanent = permanent != FALSE;
    }
}

void guest_dep_probe(guest_dep_state_t* out) {
    memset(out, 0, sizeof *out);
    out->system_policy = (int)GetSystemDEPPolicy();
    query_process_dep(out);
    out->enforce_error = -1;
    if (!out->process_dep) {
        out->enforce_error = SetProcessDEPPolicy(PROCESS_DEP_ENABLE) ? 0 : (int)GetLastError();
        query_process_dep(out);
    }
    out->fetch_runs = guest_dep_fetch_runs();
    s_state = *out;
    s_probed = 1;
    host_log("dep", "DEP: process %s%s, system policy %d, enabling it %s, a fetch from a read-write page %s",
             out->process_dep ? "on" : "off", out->permanent ? " (permanent)" : "", out->system_policy,
             out->enforce_error < 0 ? "not needed" : out->enforce_error ? "refused" : "done",
             out->fetch_runs < 0 ? "was not probed" : out->fetch_runs ? "ran" : "faulted");
}

int guest_dep_arm(const guest_dep_state_t* s) {
    const lift_image_t* image = lift_active_image();
    guest_dep_arm_result_t r;
    if (!guest_dep_traps_needed(s)) {
        host_log("dep", "interception: DEP faults on a fetch of the guest's code and native32 answers the fault; no ud2 traps needed");
        return 1;
    }
    if (!image || !image->meta->function_count || lift_text_end <= lift_text_start) {
        host_log("dep", "DEP does not trap the guest's code and no lift is active to answer it");
        return 0;
    }
    if (!guest_dep_arm_table(image->dispatch, image->meta->function_count, lift_text_start, lift_text_end, &r)) {
        host_log("dep", "DEP does not trap the guest's code and the ud2 entry traps could not be planted: %u of %u entries "
                 "armed", (unsigned)r.armed, (unsigned)r.planned);
        return 0;
    }
    s_fallback_active = 1;
    host_log("dep", "interception: ud2 entry traps armed on %u of %u lifted entries of .text; %u entries a byte before another "
             "keep their bytes (reached only from lifted code)", (unsigned)r.armed, (unsigned)r.entries,
             (unsigned)(r.entries - r.planned));
    return 1;
}

void guest_dep_describe(char* out, size_t cap) {
    if (!s_probed) _snprintf(out, cap - 1, "DEP was not probed");
    else _snprintf(out, cap - 1, "DEP process %s, a data-page fetch %s, ud2 entry traps %s", s_state.process_dep ? "on" : "off",
                   s_state.fetch_runs < 0 ? "not probed" : s_state.fetch_runs ? "ran" : "faulted",
                   s_fallback_active ? "armed" : "not armed");
    out[cap - 1] = 0;
}
