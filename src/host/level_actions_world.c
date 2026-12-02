/* Trespasser CE scripts: what a world file gives action 99 and instance scripts, read before the engine makes its objects. */
#include "level_actions.h"

#include <stdio.h>

#include "guest_abi.h"
#include "jpt_custom_level.h"
#include "jpt_groff.h"
#include "jpt_level_scripts.h"
#include "level_actions_policy.h"

#define SCRIPTED_PROPS_MAX 512

static int collect_props(const jpt_groff_t* world, const void* group, int parent, jpt_script_prop* out, int n) {
    jpt_groff_value_t v;
    for (unsigned i = 0; n < SCRIPTED_PROPS_MAX && jpt_groff_value_at(world, group, i, &v); i++) {
        const int at = n++;
        out[at] = (jpt_script_prop){ v.key ? v.key : "", v.type, v.number, v.real, v.text, parent };
        if (v.type == JPT_GROFF_VALUE_GROUP) n = collect_props(world, v.group, at, out, n);
    }
    return n;
}

static void scripted_group(const jpt_groff_t* world, const char* trigger, int ordinal, const void* group) {
    static jpt_script_prop props[SCRIPTED_PROPS_MAX];
    jpt_groff_value_t type, script;
    if (!jpt_groff_value_named(world, group, "ActionType", &type) || type.type != JPT_GROFF_VALUE_INT || type.number != LA_SCRIPTED) return;
    if (!jpt_groff_value_named(world, group, "ScriptAT", &script) || script.type != JPT_GROFF_VALUE_TEXT || !script.text || !script.text[0]) return;
    if (!level_actions_scripted(trigger, ordinal, script.text, props, collect_props(world, group, -1, props, 0)))
        host_log("custom-level", "ActionType %d: too many scripted actions in one level; later ones do nothing", LA_SCRIPTED);
}

static void instance_props(const jpt_groff_t* world, const char* object, const void* values) {
    static jpt_script_prop props[SCRIPTED_PROPS_MAX];
    jpt_groff_value_t script;
    if (!jpt_groff_value_named(world, values, "Script", &script) || script.type != JPT_GROFF_VALUE_TEXT || !script.text || !script.text[0]) return;
    jpt_level_scripts_add_instance_props(object, props, collect_props(world, values, -1, props, 0));
}

/* The engine's trigger reads Action00, Action01, ... until one is missing, or else its own values as its one action. */
void level_actions_world_loaded(const jpt_groff_t* world) {
    if (!world || !jpt_custom_level_active()) return;
    for (unsigned i = 0; i < jpt_groff_object_count(world); i++) {
        jpt_groff_object_t o;
        jpt_groff_value_t group;
        char key[16];
        int ordinal = 0;
        jpt_groff_object(world, i, &o);
        if (!o.name || !o.name[0]) continue;
        const float position[3] = { (float)o.position[0], (float)o.position[1], (float)o.position[2] };
        const float euler[3] = { (float)o.rotation[0], (float)o.rotation[1], (float)o.rotation[2] };
        level_actions_groff_object(o.name, position, euler, (float)o.scale);
        if (!o.has_values) continue;
        instance_props(world, o.name, o.values);
        if (!jpt_custom_level_action(LA_SCRIPTED)) continue;
        for (; ordinal < 100; ordinal++) {
            snprintf(key, sizeof key, "Action%02d", ordinal);
            if (!jpt_groff_value_named(world, o.values, key, &group) || group.type != JPT_GROFF_VALUE_GROUP) break;
            scripted_group(world, o.name, ordinal, group.group);
        }
        if (!ordinal) scripted_group(world, o.name, 0, o.values);
    }
}
