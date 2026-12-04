/* The lift runs because the guest's .text cannot be fetched: Windows calls into it (a window procedure) fault and take the
 * callback trampoline. A process without DEP would run the original machine code there instead, beside the lift. */
#ifndef JPT_HOST_GUEST_DEP_H
#define JPT_HOST_GUEST_DEP_H

#include <stddef.h>

typedef struct {
    int process_dep;   /* GetProcessDEPPolicy: DEP enabled for this process */
    int permanent;
    int system_policy; /* DEP_SYSTEM_POLICY_TYPE */
    int enforce_error; /* SetProcessDEPPolicy: -1 not called, 0 done, else the Windows error */
    int fetch_runs;    /* a fetch from a fresh read-write page ran: the CPU does not trap non-executable code */
} guest_dep_state_t;

/* 1 when a fetch from a fresh read-write page ran, 0 when it faulted, -1 when no page could be made. */
int guest_dep_fetch_runs(void);

/* Before the guest runs. The fetch probe raises one first-chance fault, so it comes before the fault reporter. */
void guest_dep_probe(guest_dep_state_t* out);
int guest_dep_traps_needed(const guest_dep_state_t* s);

/* Plants the ud2 trap at the lifted entries of .text when DEP does not trap them; the lifted body answers the trap. 1 when
 * none was needed or every one is armed; 0 when the guest would run native code beside the lift: the host must not start it. */
int guest_dep_arm(const guest_dep_state_t* s);

/* What the fault report says about how the guest's .text was reached, for a fault at an address of it. */
void guest_dep_describe(char* out, size_t cap);

#endif
