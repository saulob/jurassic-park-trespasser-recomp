#include "guest_abi.h"

void guest_regs_save(guest_regs_t* out) {
    out->eax = g_eax, out->ebx = g_ebx, out->ecx = g_ecx, out->edx = g_edx, out->esi = g_esi, out->edi = g_edi, out->ebp = g_ebp;
    out->flag_k = g_flag_k, out->flag_a = g_flag_a, out->flag_b = g_flag_b, out->flag_cf = g_flag_cf;
}

void guest_regs_restore(const guest_regs_t* in) {
    g_eax = in->eax, g_ebx = in->ebx, g_ecx = in->ecx, g_edx = in->edx, g_esi = in->esi, g_edi = in->edi, g_ebp = in->ebp;
    g_flag_k = in->flag_k, g_flag_a = in->flag_a, g_flag_b = in->flag_b, g_flag_cf = in->flag_cf;
}

int guest_call_keep(uint32_t va, uint32_t self, const uint32_t* args, int count, uint32_t* result) {
    guest_regs_t regs;
    int ok;
    guest_regs_save(&regs);
    ok = guest_call(va, self, args, count, 0, result);
    guest_regs_restore(&regs);
    return ok;
}
