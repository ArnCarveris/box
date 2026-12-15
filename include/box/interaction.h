/**
 * @file box/interaction.h
 * @brief Interactions: triggers such as a click, a key near the player or the player coming
 * close move a small state machine whose states set values, enable entities and play sounds.
 *
 * An Interaction holds the triggers and the named states of an entity. Entering a state applies
 * its effects to the entity, its descendants or other entities. Its InteractionStatus holds the
 * state it is in, so restoring the components of a world also restores where its machines are.
 */

#ifndef BOX_INTERACTION_H
#define BOX_INTERACTION_H

#include "types.h"
#include "input.h"

#ifdef BOX_INTERACTION_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** What fires a trigger. Scripts use the full constant names, such as
 * InteractionTrigger: {event: InteractionUse}. */
ECS_ENUM(InteractionEvent, {
    InteractionClick,   /**< The left mouse button clicks the entity or a child (box.picking) */
    InteractionHover,   /**< The pointer comes over the entity */
    InteractionUnhover, /**< The pointer leaves the entity */
    InteractionUse,     /**< The action is pressed by the interactor nearest to the entity */
    InteractionEnter,   /**< An interactor comes into the range of the trigger */
    InteractionLeave,   /**< The last interactor in the range of the trigger leaves it */
    InteractionTimer    /**< delay seconds of game time passed in the state */
});

/** A trigger: when its event happens while the machine is in state from, the machine enters
 * state to.
 *
 * The range of a trigger is a box of size extent in the frame of the entity when extent is not
 * zero, else a sphere of radius around it. Enter and Leave need a range; Click and Use with a
 * range only fire while an interactor is in it, without one from any distance.
 */
ECS_STRUCT(InteractionTrigger, {
    InteractionEvent event; /**< What fires it, InteractionClick by default */
    char *from;             /**< State it fires in, NULL or empty for any state */
    char *to;               /**< State it enters, NULL or empty for the next one, which wraps */
    ecs_entity_t action;    /**< Use: the Action, 0 for box.interaction.Use (E) */
    float radius;           /**< Radius of the range, 0 for none */
    vec3 extent;            /**< Size of the range as a box in the frame of the entity */
    bool look;              /**< The interactor must look at the entity or a child, not Timer */
    float delay;            /**< Timer: seconds in the state before it fires */
});

/** An effect that sets a component, or one member of it, of a target */
ECS_STRUCT(InteractionSet, {
    ecs_entity_t target; /**< Target, 0 for the entity of the interaction */
    char *path;          /**< Path of a descendant of the target, NULL for the target itself */
    ecs_entity_t component; /**< Component of member; 0 sets the component the type of value
                             *   is */
    char *member;        /**< Member path such as "paused", NULL to set the whole component */
    ecs_value_t value;   /**< The component value, or the member value, written
                          *   {Rotation: {0, 1.57, 0}} in a script */
});

/** An effect that removes a component from a target */
ECS_STRUCT(InteractionRemove, {
    ecs_entity_t target;    /**< Target, 0 for the entity of the interaction */
    char *path;             /**< Path of a descendant of the target, NULL for the target */
    ecs_entity_t component; /**< The component */
});

/** An effect that enables or disables a target, which hides or shows it and its children */
ECS_STRUCT(InteractionEnable, {
    ecs_entity_t target; /**< Target, 0 for the entity of the interaction */
    char *path;          /**< Path of a descendant of the target, NULL for the target */
    bool enabled;        /**< Whether the target is enabled */
});

/** An effect that plays a sound once at the place of a target (box.audio) */
ECS_STRUCT(InteractionSound, {
    ecs_entity_t target; /**< Target, 0 for the entity of the interaction */
    char *path;          /**< Path of a descendant of the target, NULL for the target */
    ecs_entity_t sound;  /**< Entity with SoundFile, Pcm or synth.Sound, 0 to play file */
    char *file;          /**< WAV or FLAC file played when sound is 0 */
    float volume;        /**< Linear gain, 1 by default */
});

/** An effect that moves the Interaction of a target to a state, as a lever moves a gate */
ECS_STRUCT(InteractionSend, {
    ecs_entity_t target; /**< Target, 0 for the entity of the interaction */
    char *path;          /**< Path of a descendant of the target, NULL for the target */
    char *state;         /**< State it enters, NULL or empty for its next state */
});

/** A named state and the effects that entering it applies, in the order of the members */
ECS_STRUCT(InteractionState, {
    char *name;                         /**< Name the triggers and sends use */
    ecs_vec(InteractionEnable) enable;  /**< Targets enabled or disabled */
    ecs_vec(InteractionRemove) remove;  /**< Components removed */
    ecs_vec(InteractionSet) set;        /**< Components set; a target with a Transition of the
                                         *   component animates to its value */
    ecs_vec(InteractionSend) send;      /**< Interactions moved to a state */
    ecs_vec(InteractionSound) sounds;   /**< Sounds played */
});

/** Makes an entity interactive: its triggers move it between its states.
 *
 * Inherited over IsA, so a prefab defines a reusable door and each instance has its own
 * InteractionStatus. Implies Interactive (box.picking) and InteractionStatus. Nothing is
 * applied when it starts: the scene is expected to look like the initial state.
 */
ECS_STRUCT(Interaction, {
    char *initial;                         /**< State it starts in, NULL for the first one */
    ecs_vec(InteractionTrigger) triggers;  /**< Its triggers */
    ecs_vec(InteractionState) states;      /**< Its states */
});

/** Where the machine of an Interaction is, written by the engine. Setting it, as restoring the
 * components of a world does, moves the machine without applying effects. */
ECS_STRUCT(InteractionStatus, {
    char *state;     /**< Name of the state it is in, NULL for the initial state */
    float time;      /**< Seconds of game time in the state, kept while a Timer can fire */
    uint32_t inside; /**< Bit per trigger: an interactor is in its range */
    int32_t entered; /**< States entered since it started, counts every trigger that fired */
});

/** Marks an entity whose position counts for the ranges, looking and Use of interactions, such as
 * a third person body. A FirstPersonController is an interactor without it. */
extern ECS_TAG_DECLARE(Interactor);

/** Enter a state of the Interaction of an entity and apply its effects, as a trigger does.
 *
 * @param world The world
 * @param e The entity
 * @param state Name of the state, NULL or empty for the next one
 * @return False when the entity has no Interaction or no state of that name
 */
bool box_interaction_go(
    ecs_world_t *world,
    ecs_entity_t e,
    const char *state);

/** Get the state the Interaction of an entity is in.
 *
 * @param world The world
 * @param e The entity
 * @return Index of the state in Interaction.states, -1 without an Interaction or states
 */
int32_t box_interaction_state(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Register the box.interaction module and its Use action (E).
 *
 * Also registers the script functions box.interaction.state(e), go(e, state), and
 * value_type(e, state, index), the type the value of a set effect holds.
 *
 * The edits an editor makes return the Interaction of e as script text: capture(e, state,
 * target, component) and recapture(e, state, index) set the values targets have now, append(e,
 * list, state) and erase(e, list, state, index) add and remove an element of a list.
 *
 * @param world The world
 */
void BoxInteractionImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
