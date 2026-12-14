/**
 * @file audio/modulators.h
 * @brief Modulation of box.audio: the targets of automation and modulators, the modulators and
 * the macros with their maps.
 */

#ifndef BOX_AUDIO_MODULATORS_H
#define BOX_AUDIO_MODULATORS_H

#include <box.h>
#include "output.h"
#include "slots.h"

typedef struct box_audio_module_t box_audio_module_t;

/** Bytes of the largest effect component an automation copies */
#define BOX_AUDIO_AUTOMATION_COMPONENT (256)

/** What an automation moves in the core */
typedef enum box_audio_target_kind_t {
    BOX_AUDIO_TARGET_BUS = 1,       /**< A parameter of a bus, with BUS_SET */
    BOX_AUDIO_TARGET_EFFECT = 2,    /**< The parameters of an effect slot, with EFFECT_PARAMS */
    BOX_AUDIO_TARGET_MACRO = 3      /**< The value of an AudioMacro, with MACRO */
} box_audio_target_kind_t;

/** A parameter of a bus, an effect entity or a macro that automation lanes move, kept across the
 * frames to cancel and restore what was scheduled for it */
typedef struct box_audio_target_t {
    box_audio_target_kind_t kind; /**< What it is */
    ecs_entity_t entity;    /**< The bus, the effect entity or the macro */
    ecs_entity_t component; /**< AudioBus, the effect component or AudioMacro */
    uint32_t param;         /**< The box_audio_param_t of a bus */
    int32_t send;           /**< Index of the send of a send level, -1 for another parameter */
    int32_t member;         /**< Byte offset of the float member in an effect component */
    uint32_t index;         /**< Bus index, effect slot or macro slot the last value went to */
    uint32_t effect;        /**< Kind of effect the last value went to */
    uint64_t ahead;         /**< Frame of the last value scheduled, 0 for none */
    int32_t lane;           /**< First of its lanes, which are sorted by target */
    int32_t lanes;          /**< Number of its lanes */
    int32_t size;           /**< Size of its effect component */
    float scale;            /**< Factor of its values, the master volume for the one of the
                             *   master bus */
    float value;            /**< Value of its bus parameter or macro in the component, as of the
                             *   last refresh */
    uint64_t base[BOX_AUDIO_AUTOMATION_COMPONENT / 8]; /**< Its effect component, as of the
                             *   last refresh */
    bool ready;             /**< Its output and component exist, as of the last refresh */
    bool stale;             /**< Its component changed since its values were scheduled */
    bool held;              /**< The last value sent is the value of its component */
    bool live;              /**< Some lane of this rebuild moves it */
    bool busy;              /**< A lane of the segment moves it, or it is not held */
} box_audio_target_t;

/** The target of a modulator or a map of a macro as the core moves it, resolved from its
 * target, component and member */
typedef struct box_audio_mod_resolved_t {
    bool resolved;          /**< kind, effect and param hold the resolved target, until the
                             *   entity, its key or the component of its target changes */
    uint8_t kind;           /**< The box_audio_target_kind_t of the target, 0 for one that
                             *   cannot run */
    uint8_t effect;         /**< The box_audio_effect_kind_t of an effect target */
    uint32_t param;         /**< The box_audio_param_t of a bus, or the parameter of an
                             *   effect */
} box_audio_mod_resolved_t;

/** Where a resolved target is in the output, as the commands of the core name it */
typedef struct box_audio_mod_place_t {
    uint32_t target;        /**< A box_audio_mod_target_t */
    uint32_t index;         /**< Bus index, effect slot or macro slot */
    uint32_t param;         /**< The box_audio_param_t of a bus, or the parameter of an
                             *   effect */
    uint32_t kind;          /**< The box_audio_effect_kind_t of an effect */
    uint32_t scale;         /**< A box_audio_mod_scale_t */
    float gain;             /**< Factor of the values, the master volume for the volume of the
                             *   master bus, else 1 */
    int32_t bus;            /**< Index of the bus of the target, -1 for a macro */
} box_audio_mod_place_t;

/** What the module did for an AudioModulator, added with it */
typedef struct AudioModulatorState {
    box_audio_slot_hold_t hold; /**< Its slot of the modulators of the core */
    box_audio_mod_resolved_t target; /**< Its resolved target */
} AudioModulatorState;

extern ECS_COMPONENT_DECLARE(AudioModulatorState);

/** What a modulator slot of the core holds and got */
typedef struct box_audio_mod_sent_t {
    bool sent;              /**< cmd went to the output */
    box_audio_cmd_modulator_t cmd; /**< The last command, target NONE once released */
} box_audio_mod_sent_t;

/** Counters of the modulators, for the tests */
typedef struct box_audio_mod_stats_t {
    int64_t commands;       /**< MODULATOR commands that start or change a modulator */
    int64_t releases;       /**< MODULATOR commands that release one */
    int64_t errors;         /**< Errors logged */
} box_audio_mod_stats_t;

/** The modulators of the module, in modulator.c */
typedef struct box_audio_modulators_t {
    ecs_query_t *query;     /**< AudioModulator with its state, disabled ones included */
    box_audio_slots_t pool; /**< The owners of the slots of the core */
    box_audio_mod_sent_t slots[BOX_AUDIO_MOD_MAX]; /**< What each slot got */
    box_audio_mod_stats_t stats; /**< Counters */
} box_audio_modulators_t;

/** What the module did for an AudioMacro, added with it */
typedef struct AudioMacroState {
    box_audio_slot_hold_t hold; /**< Its slot of the macros of the core */
    bool maps_logged;       /**< The error of too many maps was logged, until it has at most
                             *   BOX_AUDIO_MACRO_MAPS again */
    int32_t maps;           /**< Maps that can run in the last frame, the ones past the limit
                             *   included */
} AudioMacroState;

extern ECS_COMPONENT_DECLARE(AudioMacroState);

/** What the module did for an AudioMacroMap, added with it */
typedef struct AudioMacroMapState {
    box_audio_slot_hold_t hold; /**< Its slot of the maps of the core */
    box_audio_mod_resolved_t target; /**< Its resolved target */
    bool warned;            /**< The warning of a member a newer map takes was logged, until
                             *   it changes */
} AudioMacroMapState;

extern ECS_COMPONENT_DECLARE(AudioMacroMapState);

/** What a macro slot of the core holds and got */
typedef struct box_audio_macro_sent_t {
    bool sent;              /**< value went to the output */
    float value;            /**< The value of the component sent last */
} box_audio_macro_sent_t;

/** What a map slot of the core holds and got */
typedef struct box_audio_map_sent_t {
    bool sent;              /**< cmd went to the output */
    box_audio_cmd_macro_map_t cmd; /**< The last command, target NONE once released */
} box_audio_map_sent_t;

/** A map that can run in a frame, before the maps of one member are sorted out */
typedef struct box_audio_map_candidate_t {
    ecs_entity_t entity;    /**< The map entity */
    ecs_entity_t macro;     /**< Its macro */
    box_audio_cmd_macro_map_t cmd; /**< Its command, its slot aside */
    bool taken;             /**< A newer map moves its member */
} box_audio_map_candidate_t;

/** Counters of the macros, for the tests */
typedef struct box_audio_macro_stats_t {
    int64_t values;         /**< MACRO commands of the values of the components */
    int64_t maps;           /**< MACRO_MAP commands that start or change a map */
    int64_t releases;       /**< MACRO_MAP commands that release one */
    int64_t errors;         /**< Errors logged */
    int64_t warnings;       /**< Warnings logged */
} box_audio_macro_stats_t;

/** The macros of the module, in macro_sync.c */
typedef struct box_audio_macros_t {
    ecs_query_t *query;     /**< AudioMacro with its state, disabled ones included */
    ecs_query_t *map_query; /**< AudioMacroMap with its state, disabled ones included */
    box_audio_slots_t pool; /**< The owners of the macro slots of the core */
    box_audio_slots_t map_pool; /**< The owners of the map slots of the core */
    box_audio_macro_sent_t slots[BOX_AUDIO_MACRO_MAX]; /**< What each macro slot got */
    box_audio_map_sent_t maps[BOX_AUDIO_MACRO_MAP_MAX]; /**< What each map slot got */
    box_audio_map_candidate_t candidates[BOX_AUDIO_MACRO_MAP_MAX]; /**< The maps of the frame */
    box_audio_macro_stats_t stats; /**< Counters */
} box_audio_macros_t;

/** Walk a member path, segments separated by dots and elements in brackets such as
 * bands[2].gain, with a meta cursor to a float member.
 *
 * @param world The world
 * @param component The component
 * @param ptr A value of the component
 * @param member The path
 * @param cur Receives the cursor at the member
 * @return NULL when the member is a float, else the reason, to free with ecs_os_free
 */
char* box_audio_member_cursor(
    const ecs_world_t *world,
    ecs_entity_t component,
    void *ptr,
    const char *member,
    ecs_meta_cursor_t *cur);

/** Resolve a float member of a bus, an effect or a macro that automation, modulators and the
 * maps of macros move.
 *
 * Volume, pan, width and sends[i].level of an AudioBus or of the master, a float member of the
 * effect component of an effect entity, or the value of an AudioMacro, which the maps of a macro
 * may not move.
 *
 * @param world The world
 * @param state The state
 * @param target The entity with the AudioBus or the effect component
 * @param component AudioBus or the effect component
 * @param member Path of the member
 * @param out Receives the kind, entity, component, parameter, send and member offset of the
 *            target
 * @return NULL when the member can be moved, else the reason, to free with ecs_os_free
 */
char* box_audio_target_resolve(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t target,
    ecs_entity_t component,
    const char *member,
    box_audio_target_t *out);

/** Find where a resolved target is in the output: the index of a bus, the slot of an effect
 * that is in an insert slot and still has the component, or the slot of a macro that runs.
 *
 * @param world The world
 * @param state The state
 * @param kind The kind of the target
 * @param target The bus, the effect entity or the macro
 * @param component The component of the target
 * @param bus Receives the index of the bus, or the one of the bus of the effect, else -1
 * @return The bus index, effect slot or macro slot, -1 while the target is not in the output
 *         or is disabled
 */
int32_t box_audio_target_index(
    const ecs_world_t *world,
    const box_audio_module_t *state,
    box_audio_target_kind_t kind,
    ecs_entity_t target,
    ecs_entity_t component,
    int32_t *bus);

/** Resolve the target of a modulator or a map of a macro: a member of a bus, a member of an
 * effect that reaches the output as the component is, or the value of a macro.
 *
 * @param world The world
 * @param state The state
 * @param target The entity with the AudioBus, the effect component or the AudioMacro
 * @param component AudioBus, the effect component or AudioMacro
 * @param member Path of the member
 * @param scale The AudioModScale, AudioModOctaves only for a frequency of an effect
 * @param out Receives the kind, parameter and effect kind of the target
 * @return NULL when it can run, else the reason, to free with ecs_os_free
 */
char* box_audio_mod_target_resolve(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t target,
    ecs_entity_t component,
    const char *member,
    int32_t scale,
    box_audio_mod_resolved_t *out);

/** Find where the resolved target of a modulator or a map of a macro is in the output.
 *
 * @param world The world
 * @param state The state
 * @param resolved The resolved target
 * @param target The entity with the AudioBus, the effect component or the AudioMacro
 * @param component AudioBus, the effect component or AudioMacro
 * @param scale The AudioModScale
 * @param out Receives the target, index, parameter, kind, scale and gain of the commands
 * @return Whether the target is in the output
 */
bool box_audio_mod_target_place(
    ecs_world_t *world,
    box_audio_module_t *state,
    const box_audio_mod_resolved_t *resolved,
    ecs_entity_t target,
    ecs_entity_t component,
    int32_t scale,
    box_audio_mod_place_t *out);

/** Create an observer per component a target can have: AudioBus, AudioMacro and every effect
 * component. Each passes the state as it->ctx.
 *
 * @param world The world
 * @param callback The callback
 * @param structure Whether to observe what decides the resolution of a target: the add and
 *                  remove of the components and the set of the effect components, whose
 *                  values decide which members reach the output; else the set of every one
 */
void box_audio_target_observers(
    ecs_world_t *world,
    ecs_iter_action_t callback,
    bool structure);

/** Send the AudioModulator entities to the modulators of the core: resolve their target, give
 * them a slot, send what changed and release what no longer runs.
 *
 * Each one that cannot run logs one error that names it, until it changes. Sets whether the
 * timeline keeps the beat clock of the core, so it runs before box_audio_timeline_update.
 *
 * @param world The world
 * @param state The state, whose bus indices and effect slots are current
 * @param t The transport
 */
void box_audio_modulators_sync(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t);

/** Register the query and the observer of the modulators.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_modulators_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Free what the modulators hold.
 *
 * @param state The state
 */
void box_audio_modulators_fini(
    box_audio_module_t *state);

/** Get the macro slot of the core of an AudioMacro, as of the last box_audio_macros_sync.
 *
 * @param world The world
 * @param e The macro entity
 * @return The slot, -1 when it has none: disabled, past the limit or not looked at yet
 */
int32_t box_audio_macro_slot(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Send the AudioMacro entities and their AudioMacroMap children to the core.
 *
 * Gives each macro a slot and sends its value when its component changes; resolves each map, lets
 * the newer of two maps of one member win, sends what changed and releases what no longer runs.
 * What cannot run logs one error that names it, a map whose member a newer map takes one warning.
 *
 * Runs before box_audio_modulators_sync and box_audio_timeline_update, which address the macros
 * by their slots.
 *
 * @param world The world
 * @param state The state, whose bus indices and effect slots are current
 * @param t The transport
 */
void box_audio_macros_sync(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t);

/** Register the queries and the observer of the macros.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_macros_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Free what the macros hold.
 *
 * @param state The state
 */
void box_audio_macros_fini(
    box_audio_module_t *state);

#endif
