/* ActJump and ActDie: the two extended AI activities, with the brain's own fields and vtable slots. */
#include "guest_abi.h"
#include "guest_features.h"
#include "host_code.h"
#include "jpt_custom_level.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AI_SYSTEM GVA(0x0066E77C)
#define VOCAL_VTABLE GVA(0x00647F64)
#define ADD_OBJECTLESS GVA(0x00421000)

#define BRAIN_WORLDVIEW 0x8u
#define BRAIN_CURRENT 0x31B8u
#define BRAIN_OWNER 0x11Cu
#define BRAIN_JUMP_ENABLED 0x118u
#define BRAIN_CAN_JUMP 0x119u
#define BRAIN_SUB_JUMP 0x1ACu
#define BRAIN_SUB_JUMP_SPEED 0x1B0u
#define BRAIN_SUB_JUMP_VALID 0x1B4u
#define ACTIVITIES 0x14u

#define EAT_DIE 13
#define EAT_JUMP 15
#define ACTIVITY_COUNT 0x2Eu

#define VF_DEAD 0x1FCu
#define VF_POSITION 0x20u

#define ACT_FEELINGS 0x4u
#define ACT_THRESHOLD 0x28u
#define ACT_MULTIPLIER 0x2Cu
#define ACT_NEXT_MULTIPLIER 0x30u
#define ACT_FLAGS 0x34u
#define ACT_REQUIRED 0x3Cu
#define ACT_USED 0x40u
#define ACT_CAN 0x44u
#define ACT_GIVE_UP 0x48u
#define ACT_NAME 0x4Cu
#define ACT_MOUTH_KIND 0x5Cu
#define ACT_MOUTH_MAX 0x60u
#define ACT_MOUTH_SPEED 0x6Cu
#define ACT_HEAD_COCK 0x70u
#define ACT_WAIT 0x74u
#define ACT_LAST_POS 0x78u
#define ACT_LAST_TIME 0x84u
#define ACT_LAST_VALID 0x88u
#define ACT_BYTES 0x90u

#define FLAG_ACTIVE 0x4u
#define FLAG_CHOSEN_LAST 0x8u
#define FLAG_CONTINUE 0x3u
#define FLAG_EXCLUSIVE 0x200u

#define RES_HEAD 0x1u
#define RES_HINDLEGS 0x8u
#define RES_VOICE 0x10u
#define EVT_DIE 6
#define INFLUENCE_PASSABLE 4u
#define INFLUENCE_SET 0x4u
#define INFLUENCE_LOCATION 0x2ECu
#define INFLUENCE_TO_TARGET 0x2F8u
#define PI_F 3.14159265358979323846f

static struct {
    int ready;
    uint32_t base_vtable;
    uint32_t jump_vtable, die_vtable;
    uint32_t activate_va, jump_act_va, jump_rate_va, die_act_va, die_rate_va, destroy_va;
    uint32_t vocal_act, add_objectless;
    unsigned made;
} A;

static int active(uint32_t act) { return (MEM32(act + ACT_FLAGS) & FLAG_ACTIVE) != 0; }
static float now(void) { return MEMF(MEM32(AI_SYSTEM) + 0x3178u); }
static uint32_t brain(void) { return MEM32(MEM32(AI_SYSTEM) + BRAIN_CURRENT); }
static uint32_t owner(void) { return MEM32(brain() + BRAIN_OWNER); }

/* A guest call from inside this module keeps the caller's registers: the lifted brain loop still holds its own. */
static int call_keep(uint32_t va, uint32_t self, const uint32_t* args, int count, uint32_t* result) {
    const uint32_t eax = g_eax, ebx = g_ebx, esi = g_esi, edi = g_edi, ebp = g_ebp;
    const uint32_t fk = g_flag_k, fa = g_flag_a, fb = g_flag_b, fcf = g_flag_cf;
    const int ok = guest_call(va, self, args, count, 0, result);
    g_eax = eax, g_ebx = ebx, g_esi = esi, g_edi = edi, g_ebp = ebp;
    g_flag_k = fk, g_flag_a = fa, g_flag_b = fb, g_flag_cf = fcf;
    return ok;
}

static int call_virtual(uint32_t self, uint32_t slot, const uint32_t* args, int count, uint32_t* result) {
    uint32_t vtable, fn;
    if (!self || !guest_read32(self, &vtable) || !guest_read32(vtable + slot, &fn) || !fn) return 0;
    return call_keep(fn, self, args, count, result);
}

static int dead(uint32_t object) {
    uint32_t r = 0;
    call_virtual(object, VF_DEAD, NULL, 0, &r);
    return (r & 0xFFu) != 0;
}

static int object_position(uint32_t object, float out[3]) {
    uint32_t buf = guest_scratch(2, 16u), at = 0;
    if (!call_virtual(object, VF_POSITION, &buf, 1, &at) || !at) {
        out[0] = out[1] = out[2] = 0.0f;
        return 0;
    }
    out[0] = MEMF(at), out[1] = MEMF(at + 4u), out[2] = MEMF(at + 8u);
    return 1;
}

static int read_float(uint32_t at, float* out) {
    uint32_t bits;
    if (!guest_read32(at, &bits)) return 0;
    memcpy(out, &bits, sizeof bits);
    return 1;
}

/* The body's speed and direction, from the owner's movement since the last rating. */
static float movement(uint32_t act, float velocity[3]) {
    float at[3], was[3], dx, dy, dz, t = now(), dt;
    const uint32_t b = brain();
    velocity[0] = velocity[1] = velocity[2] = 0.0f;
    if (!b || !object_position(MEM32(b + BRAIN_OWNER), at)) return 0.0f;
    was[0] = MEMF(act + ACT_LAST_POS), was[1] = MEMF(act + ACT_LAST_POS + 4u), was[2] = MEMF(act + ACT_LAST_POS + 8u);
    if (!MEM8(act + ACT_LAST_VALID)) {
        MEMF(act + ACT_LAST_POS) = at[0], MEMF(act + ACT_LAST_POS + 4u) = at[1], MEMF(act + ACT_LAST_POS + 8u) = at[2];
        MEMF(act + ACT_LAST_TIME) = t;
        MEM8(act + ACT_LAST_VALID) = 1;
        return 0.0f;
    }
    dt = t - MEMF(act + ACT_LAST_TIME);
    MEMF(act + ACT_LAST_POS) = at[0], MEMF(act + ACT_LAST_POS + 4u) = at[1], MEMF(act + ACT_LAST_POS + 8u) = at[2];
    MEMF(act + ACT_LAST_TIME) = t;
    if (dt <= 0.0001f) return 0.0f;
    dx = at[0] - was[0], dy = at[1] - was[1], dz = at[2] - was[2];
    velocity[0] = dx / dt, velocity[1] = dy / dt, velocity[2] = dz / dt;
    return sqrtf(dx * dx + dy * dy + dz * dz) / dt;
}

static void set_active(uint32_t act, int on) {
    const uint32_t flags = MEM32(act + ACT_FLAGS);
    MEM32(act + ACT_FLAGS) = on ? (flags | FLAG_ACTIVE) : (flags & ~(uint32_t)FLAG_ACTIVE);
}

static void activate(void) {
    set_active(g_ecx, (MEM32(g_esp + 4u) & 0xFFu) != 0);
    GUEST_RETURN_STDCALL(1);
}

static void destroy(void) {
    g_eax = g_ecx;
    GUEST_RETURN_STDCALL(1);
}

static void dont_continue(uint32_t act) {
    MEM32(act + ACT_FLAGS) &= ~(uint32_t)FLAG_CONTINUE;
    MEMF(act + ACT_MULTIPLIER) = 0.0f;
    MEMF(act + ACT_NEXT_MULTIPLIER) = 0.0f;
}

static void jump_act(void) {
    const uint32_t act = g_ecx, b = brain();
    const float t = now(), importance = MEMF(g_esp + 4u);
    if (!(MEM32(act + ACT_FLAGS) & FLAG_CHOSEN_LAST)) MEMF(act + ACT_GIVE_UP) = t + 0.4f;
    if (MEMF(act + ACT_GIVE_UP) > t) {
        GUEST_RETURN_STDCALL(2);
        return;
    }
    if (importance > MEMF(b + BRAIN_SUB_JUMP)) {
        MEMF(b + BRAIN_SUB_JUMP) = importance;
        MEMF(b + BRAIN_SUB_JUMP_SPEED) = 1.0f;
        MEM8(b + BRAIN_SUB_JUMP_VALID) = 1;
    }
    MEMF(act + ACT_CAN) = t + 0.5f;
    dont_continue(act);
    GUEST_RETURN_STDCALL(2);
}

/* The influence a jump would clear: near the body, ahead of its movement, and not walk-through. */
static float jump_influence(float speed, const float velocity[3]) {
    const uint32_t b = brain();
    float at[3], location[3], to_target[3];
    uint32_t view = 0, header = 0, it = 0, right = 0;
    int steps = 0;
    if (!b || !guest_read32(b + BRAIN_WORLDVIEW, &view) || !view || !guest_read32(view + INFLUENCE_SET, &header) || !header) return 0.0f;
    if (!guest_read32(header + 8u, &it) || !object_position(MEM32(b + BRAIN_OWNER), at)) return 0.0f;
    while (it != header && steps++ < 64) {
        const uint32_t influence = it + 0x10u;
        uint32_t flags = 0;
        if (!guest_read32(influence + 4u, &flags)) return 0.0f;
        if (!(flags & INFLUENCE_PASSABLE) && read_float(influence + INFLUENCE_LOCATION, &location[0]) &&
            read_float(influence + INFLUENCE_LOCATION + 4u, &location[1]) && read_float(influence + INFLUENCE_LOCATION + 8u, &location[2]) &&
            read_float(influence + INFLUENCE_TO_TARGET, &to_target[0]) && read_float(influence + INFLUENCE_TO_TARGET + 4u, &to_target[1]) &&
            read_float(influence + INFLUENCE_TO_TARGET + 8u, &to_target[2])) {
            const float dx = location[0] - at[0], dy = location[1] - at[1], dz = location[2] - at[2];
            const float distance = dx * dx + dy * dy + dz * dz;
            if (distance <= speed * speed * 0.5f) {
                const float ahead = velocity[0] * to_target[0] + velocity[1] * to_target[1] + velocity[2] * to_target[2];
                if (ahead >= 0.0f) {
                    if (distance < speed * speed * 0.25f) {
                        MEM8(b + BRAIN_CAN_JUMP) = 0;
                    } else {
                        return 1.0f;
                    }
                }
            }
        }
        /* ++iterator: right child's leftmost, else the first parent it is a left child of. */
        if (!guest_read32(it + 0xCu, &right)) return 0.0f;
        if (right != header) {
            it = right;
            while (steps++ < 64) {
                if (!guest_read32(it + 8u, &right)) return 0.0f;
                if (right == header) break;
                it = right;
            }
        } else {
            uint32_t parent = 0;
            if (!guest_read32(it + 4u, &parent)) return 0.0f;
            while (parent != header && steps++ < 64) {
                if (!guest_read32(parent + 0xCu, &right)) return 0.0f;
                if (it != right) break;
                it = parent;
                if (!guest_read32(parent + 4u, &parent)) return 0.0f;
            }
            it = parent;
        }
    }
    return 0.0f;
}

static void jump_rate(void) {
    const uint32_t act = g_ecx, b = brain();
    const uint32_t result = MEM32(g_esp + 4u);
    float velocity[3] = {0.0f, 0.0f, 0.0f}, value = 0.0f, speed;
    const int on = active(act) && b;
    if (!b) {
        if (result) MEMF(result) = 0.0f;
        GUEST_RETURN_STDCALL(3);
        return;
    }
    MEM8(b + BRAIN_JUMP_ENABLED) = on;
    MEM8(b + BRAIN_CAN_JUMP) = on;
    if (on && !(MEMF(act + ACT_CAN) > now())) {
        if (MEM32(act + ACT_FLAGS) & FLAG_CHOSEN_LAST) {
            value = 1.0f;
        } else {
            speed = movement(act, velocity);
            MEM8(b + BRAIN_CAN_JUMP) = speed > 2.0f;
            if (speed > 2.0f) value = jump_influence(speed, velocity);
        }
    }
    if (result) MEMF(result) = value;
    GUEST_RETURN_STDCALL(3);
}

static void die_rate(void) {
    const uint32_t act = g_ecx;
    const uint32_t result = MEM32(g_esp + 4u), feel = MEM32(g_esp + 8u), own = owner();
    float value = 0.0f;
    if (active(act) && !(MEMF(act + ACT_CAN) > now()) && own && feel && dead(own)) {
        for (int i = 0; i < 9; i++) value += MEMF(act + ACT_FEELINGS + (uint32_t)i * 4u) * MEMF(feel + (uint32_t)i * 4u);
        value *= MEMF(act + ACT_MULTIPLIER);
        if (value > 1.0f) value = 1.0f;
    }
    if (result) MEMF(result) = value;
    GUEST_RETURN_STDCALL(3);
}

static void die_act(void) {
    const uint32_t act = g_ecx;
    const uint32_t args[2] = {MEM32(g_esp + 4u), MEM32(g_esp + 8u)};
    if (!(MEM32(act + ACT_FLAGS) & FLAG_CHOSEN_LAST))
        MEMF(act + ACT_HEAD_COCK) = ((float)rand() / (float)RAND_MAX - 0.5f) * PI_F * 0.5f;
    if (A.vocal_act) call_keep(A.vocal_act, act, args, 2, NULL);
    GUEST_RETURN_STDCALL(2);
}

static void table(uint32_t vtable, uint32_t activate_va, uint32_t act, uint32_t rate) {
    for (int i = 4; i < 12; i++) MEM32(vtable + (uint32_t)i * 4u) = MEM32(A.base_vtable + (uint32_t)i * 4u);
    MEM32(vtable) = A.destroy_va;
    MEM32(vtable + 4u) = activate_va;
    MEM32(vtable + 8u) = act;
    MEM32(vtable + 12u) = rate;
}

static void base_fields(uint32_t act, uint32_t vtable, const char* name) {
    memset((void*)ADDR(act), 0, ACT_BYTES);
    MEM32(act) = vtable;
    MEMF(act + ACT_THRESHOLD) = 0.0001f;
    MEMF(act + ACT_MULTIPLIER) = 1.0f;
    MEMF(act + ACT_NEXT_MULTIPLIER) = 1.0f;
    MEM32(act + ACT_REQUIRED) = 0x1Fu;
    MEM32(act + ACT_USED) = 0x1Fu;
    snprintf((char*)ADDR(act + ACT_NAME), 16, "%s", name);
}

static int prepare(uint32_t b) {
    const uint32_t placeholder = MEM32(b + ACTIVITIES + EAT_JUMP * 4u);
    if (A.ready) return 1;
    if (!placeholder || !guest_read32(placeholder, &A.base_vtable) || !A.base_vtable) return 0;
    A.vocal_act = MEM32(VOCAL_VTABLE + 8u);
    A.add_objectless = ADD_OBJECTLESS;
    if (!A.vocal_act || !A.add_objectless) return 0;
    A.jump_vtable = guest_persist(12u * 4u);
    A.die_vtable = guest_persist(12u * 4u);
    if (!A.jump_vtable || !A.die_vtable) return 0;
    A.destroy_va = guest_host_code_register(destroy);
    A.activate_va = guest_host_code_register(activate);
    A.jump_act_va = guest_host_code_register(jump_act);
    A.jump_rate_va = guest_host_code_register(jump_rate);
    A.die_act_va = guest_host_code_register(die_act);
    A.die_rate_va = guest_host_code_register(die_rate);
    if (!A.destroy_va || !A.activate_va || !A.jump_act_va || !A.jump_rate_va || !A.die_act_va || !A.die_rate_va) return 0;
    table(A.jump_vtable, A.activate_va, A.jump_act_va, A.jump_rate_va);
    table(A.die_vtable, A.activate_va, A.die_act_va, A.die_rate_va);
    A.ready = 1;
    return 1;
}

static int install(uint32_t b, uint32_t object, uint32_t slot) {
    MEM32(b + ACTIVITIES + slot) = object;
    return call_keep(A.add_objectless, b, &object, 1, NULL);
}

void ai_activities_brain_hook(void) {
    const unsigned mask = jpt_custom_level_active() ? jpt_custom_level_ai_activities() : 0;
    const int want_die = (mask & (1u << 13)) != 0, want_jump = (mask & (1u << 15)) != 0;
    uint32_t b, object;
    if (g_alias_entry || g_edi != 0 || (!want_die && !want_jump)) return;
    b = g_esi - (ACTIVITIES + ACTIVITY_COUNT * 4u);
    if (!prepare(b)) return;
    if (want_die && MEM32(b + ACTIVITIES + EAT_DIE * 4u) != A.die_vtable) {
        object = guest_persist(ACT_BYTES);
        if (!object) {
            host_log("ai", "ActDie: no room for its activity object; the activity stays off");
            return;
        }
        base_fields(object, A.die_vtable, "Vocal Dying");
        MEMF(object + ACT_FEELINGS + 6u * 4u) = 1.0f;
        MEM32(object + ACT_REQUIRED) = RES_HEAD | RES_VOICE;
        MEM32(object + ACT_USED) = RES_HEAD | RES_VOICE;
        MEM32(object + ACT_MOUTH_KIND) = EVT_DIE;
        MEMF(object + ACT_MOUTH_MAX) = 0.35f;
        MEMF(object + ACT_MOUTH_SPEED) = 0.75f;
        MEMF(object + ACT_WAIT) = 2.5f;
        MEMF(object + ACT_CAN) = now() + (float)(rand() % 1000) * 0.01f;
        if (!install(b, object, EAT_DIE * 4u)) {
            host_log("ai", "ActDie: the brain would not take its activity; it stays off");
            return;
        }
        A.made++;
    }
    if (want_jump && MEM32(b + ACTIVITIES + EAT_JUMP * 4u) != A.jump_vtable) {
        object = guest_persist(ACT_BYTES);
        if (!object) {
            host_log("ai", "ActJump: no room for its activity object; the activity stays off");
            return;
        }
        base_fields(object, A.jump_vtable, "Jump");
        MEMF(object + ACT_FEELINGS + 0u * 4u) = 1.0f; /* FEAR */
        MEMF(object + ACT_FEELINGS + 1u * 4u) = 1.0f; /* LOVE */
        MEMF(object + ACT_FEELINGS + 2u * 4u) = 1.0f; /* ANGER */
        MEMF(object + ACT_FEELINGS + 4u * 4u) = 1.0f; /* HUNGER */
        MEMF(object + ACT_FEELINGS + 6u * 4u) = 1.0f; /* FATIGUE */
        MEMF(object + ACT_FEELINGS + 7u * 4u) = 1.0f; /* PAIN */
        MEMF(object + ACT_FEELINGS + 8u * 4u) = 1.0f; /* SOLIDITY */
        MEM32(object + ACT_REQUIRED) = RES_HINDLEGS;
        MEM32(object + ACT_FLAGS) |= FLAG_EXCLUSIVE;
        if (!install(b, object, EAT_JUMP * 4u)) {
            host_log("ai", "ActJump: the brain would not take its activity; it stays off");
            return;
        }
        A.made++;
    }
}

void GHOOK(0x00420E0B)(void) { ai_activities_brain_hook(); }

void ai_activities_summary(void) {
    if (A.made) host_log("ai", "ActJump and ActDie: %u activity objects installed", A.made);
}
