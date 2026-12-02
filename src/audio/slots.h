/**
 * @file audio/slots.h
 * @brief The slot pools of box.audio: the slots of the core that modulators, macros, macro
 * maps and effects take, the state each of their entities keeps of its slot, the sweep that
 * frees the slots no entity took this frame, and the send of a command that changed.
 */

#ifndef BOX_AUDIO_SLOTS_H
#define BOX_AUDIO_SLOTS_H

#include <box.h>

/** Slots of the largest pool, the one of the macro maps */
#define BOX_AUDIO_SLOTS_MAX (256)

/** What became of an entity that takes a slot of the core in the last frame */
typedef enum box_audio_slot_status_t {
    BOX_AUDIO_SLOT_NONE = 0,      /**< Not looked at yet */
    BOX_AUDIO_SLOT_RUNS = 1,      /**< It has a slot and runs in the core */
    BOX_AUDIO_SLOT_WAITS = 2,     /**< Its target or its macro is not in the output */
    BOX_AUDIO_SLOT_ERROR = 3,     /**< Its target, member or settings are not valid */
    BOX_AUDIO_SLOT_FULL = 4,      /**< Every slot of its pool is taken */
    BOX_AUDIO_SLOT_CROWDED = 5,   /**< BOX_AUDIO_MOD_PER_TARGET modulators move its member */
    BOX_AUDIO_SLOT_EXCESS = 6,    /**< A map of a macro with BOX_AUDIO_MACRO_MAPS maps before
                                   *   it */
    BOX_AUDIO_SLOT_TAKEN = 7,     /**< A map of a member a newer map moves */
    BOX_AUDIO_SLOT_DISABLED = 8   /**< It is disabled */
} box_audio_slot_status_t;

/** What an entity holds of a pool, the first member of the state the module adds to it */
typedef struct box_audio_slot_hold_t {
    uint16_t slot;          /**< Slot of the pool plus 1, 0 for none */
    uint8_t status;         /**< A box_audio_slot_status_t */
    bool logged;            /**< Its error was logged, until it changes */
    uint32_t frame;         /**< Frame of the pool it was looked at last */
} box_audio_slot_hold_t;

/** A pool of slots of the core and the entity that owns each */
typedef struct box_audio_slots_t {
    ecs_entity_t owner[BOX_AUDIO_SLOTS_MAX]; /**< Entity of each slot, 0 for a free slot */
    int32_t count;          /**< Slots of the pool */
    uint32_t frame;         /**< Frames of the pool, which tell the entities looked at this
                             *   frame from older ones */
    ecs_entity_t component; /**< State of the entities, whose first member is a
                             *   box_audio_slot_hold_t */
} box_audio_slots_t;

/** Rank a free slot for an entity that takes one: the lowest rank wins, the first slot of
 * a rank before the others.
 *
 * @param ctx The context of the acquire
 * @param slot The slot
 * @return The rank, 0 for a slot that cannot be bettered
 */
typedef int32_t (*box_audio_slot_rank_t)(
    const void *ctx,
    int32_t slot);

/** Release a slot the sweep frees: take off what it runs in the core.
 *
 * @param world The world
 * @param ctx The context of the sweep
 * @param slot The slot
 * @param hold What its owner holds of it, NULL for an owner that is deleted or no longer
 *             holds it
 */
typedef void (*box_audio_slot_release_t)(
    ecs_world_t *world,
    void *ctx,
    int32_t slot,
    box_audio_slot_hold_t *hold);

/** Set up a pool.
 *
 * @param pool The pool
 * @param count Slots of the pool, at most BOX_AUDIO_SLOTS_MAX
 * @param component State of its entities, whose first member is a box_audio_slot_hold_t
 */
void box_audio_slots_init(
    box_audio_slots_t *pool,
    int32_t count,
    ecs_entity_t component);

/** Start a frame of a pool: the entities looked at from here on are stamped with it.
 *
 * @param pool The pool
 * @return The frame, never 0
 */
uint32_t box_audio_slots_begin(
    box_audio_slots_t *pool);

/** Get the slot an entity owns.
 *
 * @param pool The pool
 * @param e The entity
 * @param hold What it holds of the pool, may be NULL
 * @return The slot, -1 when it owns none
 */
int32_t box_audio_slots_owned(
    const box_audio_slots_t *pool,
    ecs_entity_t e,
    const box_audio_slot_hold_t *hold);

/** Get the slot an entity owns, else give it the free slot of the lowest rank.
 *
 * @param pool The pool
 * @param e The entity
 * @param hold What it holds of the pool
 * @param rank Ranks the free slots, NULL to take the first one
 * @param ctx The context of rank
 * @return The slot, -1 when every slot is taken
 */
int32_t box_audio_slots_acquire(
    box_audio_slots_t *pool,
    ecs_entity_t e,
    box_audio_slot_hold_t *hold,
    box_audio_slot_rank_t rank,
    const void *ctx);

/** Free the slots whose owner is deleted, was not looked at this frame or does not run.
 *
 * @param world The world
 * @param pool The pool
 * @param release Takes off what each freed slot runs
 * @param ctx The context of release
 */
void box_audio_slots_sweep(
    ecs_world_t *world,
    box_audio_slots_t *pool,
    box_audio_slot_release_t release,
    void *ctx);

/** Log the error of an entity of a pool once, until it changes.
 *
 * @param world The world
 * @param e The entity
 * @param hold What it holds of its pool
 * @param what What it is, such as "modulator"
 * @param error The reason
 * @return Whether the error was logged now
 */
bool box_audio_slot_error(
    ecs_world_t *world,
    ecs_entity_t e,
    box_audio_slot_hold_t *hold,
    const char *what,
    const char *error);

/** Keep a command for a slot as the last one it got, and tell whether it goes to the output:
 * when it differs from the last one, unless it releases a slot that got none.
 *
 * @param sent Whether the slot got a command, set here
 * @param last The last command of the slot, set to cmd here
 * @param cmd The command
 * @param size Size of the command
 * @param release Whether the command releases the slot
 * @return Whether to write the command
 */
bool box_audio_slot_changed(
    bool *sent,
    void *last,
    const void *cmd,
    ecs_size_t size,
    bool release);

/** Describe what became of an entity of a pool, for the audio command.
 *
 * @param world The world
 * @param e The entity
 * @param component Its state, whose first member is a box_audio_slot_hold_t
 * @return A text that lives as long as the program
 */
const char* box_audio_slot_status(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t component);

#endif
