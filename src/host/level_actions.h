#ifndef LEVEL_ACTIONS_H
#define LEVEL_ACTIONS_H

#include <stddef.h>
#include <stdint.h>

#include "jpt_script_vm.h"
#include "minimap.h"

/* Nothing is hooked in the original game's own session. */
int level_actions_install(void);
void level_actions_step(void);
/* The section passed to the engine's object Load, before an attached action consumes its part. */
void level_actions_scene_object(uint32_t object, uint32_t at, int version);
/* CE's Teleport of a script: the object of that unique handle placed through the engine's teleport action. */
int level_actions_teleport(uint32_t handle, const float position[3], const float rotation[4]);
/* CE's MoveWithFixedVelocity: the fixed velocity of action 110, kept in saves; 0 when the object has no physics or already
 * moves at a fixed velocity and fail_if_moving is set. milliseconds < 0: until action 111 ends it. */
int level_actions_fixed_velocity(uint32_t handle, const float velocity[3], int milliseconds, int fail_if_moving);
/* The console's BIONICWOMAN factor on the game's step multiplier, times the speed actions' own. */
float level_actions_bionic(void);
void level_actions_set_bionic(float factor);
/* After the game read its controls. */
void level_actions_input(uint32_t sinput);
/* The map picture the level set; NULL when it set none. */
const minimap_picture_t* level_actions_map(void);
/* The text that stands for a string of the game's resources, its current hint; 0 when the game's own does. */
int level_actions_hint(unsigned id, char* out, size_t cap);

struct jpt_groff;
/* A world file of a custom level the game is about to read: its objects' transforms, the properties of objects with a Script
 * and the ActionType 99 groups of its triggers, for the scripts and the actions the trigger factory makes of them. */
void level_actions_world_loaded(const struct jpt_groff* world);
/* One of them: the trigger's ordinal-th action (Action<ordinal>, or its own values as action 0 when it has no ActionNN), its
 * ScriptAT and its properties (copied). 0 when there is no room. */
int level_actions_scripted(const char* trigger, int ordinal, const char* class_name, const jpt_script_prop* props, int count);
/* The transform a world file stores for an object (position, rotation about X, Y and Z in radians, scale), kept from the world's
 * load until the next for CE's GetGroffObjTransform; the first of a name answers. */
int level_actions_groff_object(const char* name, const float position[3], const float euler[3], float scale);
int level_actions_groff_transform(const char* name, float position[3], float euler[3], float* scale);

#endif
