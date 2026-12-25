/**
 * @file interaction/interaction.h
 * @brief Private state of box.interaction: the queries, the sounds of files, the Timer
 * triggers that wait and where the interactors were.
 */

#ifndef BOX_INTERACTION_INTERNAL_H
#define BOX_INTERACTION_INTERNAL_H

#include <box.h>
#include "../animation/animation.h"
#include "../portal/portal.h"

/** Most triggers of one Interaction that keep a bit of InteractionStatus.inside */
#define BOX_INTERACTION_RANGES (32)

/** Most effects an effect sets off through InteractionSend before the chain stops */
#define BOX_INTERACTION_DEPTH (8)

/** Most names in the path of a descendant an editor captures */
#define BOX_INTERACTION_PATH_MAX (32)

/** The sound entity made for a sound file */
typedef struct box_interaction_sound_t {
    char *file;          /**< The file */
    ecs_entity_t entity; /**< Entity with its SoundFile */
} box_interaction_sound_t;

/** An entity whose position counts for the ranges, looking and Use */
typedef struct box_interactor_t {
    ecs_entity_t entity;   /**< The interactor */
    dvec3 position;        /**< World position */
    vec3 forward;          /**< Unit direction it looks in, -Z of its world transform */
    ecs_entity_t scene;    /**< Scene it is in */
    int32_t sector;        /**< Sector it is in (box_portal_sector_standing), -1 without sectors */
} box_interactor_t;

/** Private state of the module */
typedef struct box_interaction_ctx_t {
    ecs_query_t *interactables; /**< Interaction (self or up IsA) and InteractionStatus */
    ecs_query_t *interactors;   /**< WorldTransform with FirstPersonController or Interactor */
    ecs_entity_t use;           /**< The default action of Use, box.interaction.Use */
    ecs_entity_t sounds_scope;  /**< Parent of the sound entities of files */
    ecs_vec_t sounds;           /**< box_interaction_sound_t of every file played */
    ecs_vec_t actions;          /**< ecs_entity_t, the actions of the Use triggers */
    ecs_vec_t near;             /**< box_interactor_t of the frame */
    ecs_vec_t last;             /**< box_interactor_t of the last range check */
    ecs_vec_t armed;            /**< ecs_entity_t in a state with a Timer trigger */
    bool dirty;                 /**< An Interaction changed since the last range check */
    bool paused;                /**< The GameClock was paused at the last range check */
} box_interaction_ctx_t;

/** Singleton that owns the state of the module */
typedef struct InteractionContext {
    box_interaction_ctx_t *ctx; /**< The state */
} InteractionContext;

extern ECS_COMPONENT_DECLARE(InteractionContext);

/** Get the state of the module.
 *
 * @param world The world
 * @return The state, NULL before the module is imported
 */
box_interaction_ctx_t* box_interaction_ctx(
    const ecs_world_t *world);

/** Find a state by name.
 *
 * @param in The Interaction
 * @param name The name, NULL or empty for none
 * @return Its index, -1 when no state has the name
 */
int32_t box_interaction_find(
    const Interaction *in,
    const char *name);

/** Get the state an Interaction is in from its status: the named state, else the initial one.
 *
 * @param in The Interaction
 * @param status Its status, NULL for none
 * @return Index of the state, -1 when it has no states
 */
int32_t box_interaction_current(
    const Interaction *in,
    const InteractionStatus *status);

/** Find the entity an effect targets.
 *
 * @param world The world
 * @param e The entity of the interaction
 * @param target The target of the effect, 0 for e
 * @param path Path of a descendant of the target, NULL for the target
 * @return The entity, 0 when it does not exist
 */
ecs_entity_t box_interaction_target(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t target,
    const char *path);

/** Enter a state of the Interaction of an entity: write its status and apply its effects.
 *
 * @param world The world
 * @param ctx The module state
 * @param e The entity
 * @param state Index of the state
 * @param depth Sends that led to this one, 0 for a trigger
 */
void box_interaction_enter(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    int32_t state,
    int32_t depth);

/** Fire a trigger: enter the state it goes to.
 *
 * @param world The world
 * @param ctx The module state
 * @param e The entity
 * @param in Its Interaction
 * @param trigger The trigger
 */
void box_interaction_fire(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    const Interaction *in,
    const InteractionTrigger *trigger);

/** Get the sound entity of a sound file, made the first time the file is asked for.
 *
 * @param world The world
 * @param ctx The module state
 * @param file The file
 * @return The entity, 0 for an empty file
 */
ecs_entity_t box_interaction_sound(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    const char *file);

/** Replace the NULL strings of an Interaction by empty ones, which every member reads the same.
 * Script text has no NULL string, so a value an editor writes back as text needs this.
 *
 * @param in The Interaction
 */
void box_interaction_fill(
    Interaction *in);

/** Register the script functions of the module.
 *
 * @param world The world
 */
void box_interaction_functions_init(
    ecs_world_t *world);

#endif
