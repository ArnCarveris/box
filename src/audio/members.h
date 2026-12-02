/**
 * @file audio/members.h
 * @brief The ranges and units of the members of the audio components, set on their member
 * entities so that reflection, a UI and the REST type info see them.
 */

#ifndef BOX_AUDIO_MODULE_MEMBERS_H
#define BOX_AUDIO_MODULE_MEMBERS_H

#include <box.h>

/** Unit of a member of an audio component, a Flecs unit */
typedef enum box_audio_unit_t {
    BOX_AUDIO_UNIT_NONE = 0,      /**< No unit: a share, a ratio, semitones or beats */
    BOX_AUDIO_UNIT_SECONDS = 1,   /**< EcsSeconds */
    BOX_AUDIO_UNIT_MILLISECONDS = 2, /**< EcsMilliSeconds */
    BOX_AUDIO_UNIT_HERTZ = 3,     /**< EcsHertz */
    BOX_AUDIO_UNIT_DECIBELS = 4,  /**< EcsDeciBel */
    BOX_AUDIO_UNIT_METERS = 5,    /**< EcsMeters */
    BOX_AUDIO_UNIT_RADIANS = 6    /**< EcsRadians */
} box_audio_unit_t;

/** The range and unit of a member of an audio component, by name */
typedef struct box_audio_member_t {
    const char *name;     /**< Name of the member */
    float min;            /**< Lowest value, equal to max for no range */
    float max;            /**< Highest value */
    uint8_t unit;         /**< A box_audio_unit_t */
} box_audio_member_t;

/** Set the range and the unit of a member entity of an audio component. A range on a member
 * that is no number, such as a bool or an enum, is left out.
 *
 * @param world The world
 * @param member The member entity
 * @param min Lowest value, equal to max for no range
 * @param max Highest value
 * @param unit A box_audio_unit_t
 */
void box_audio_member_set(
    ecs_world_t *world,
    ecs_entity_t member,
    float min,
    float max,
    box_audio_unit_t unit);

/** Find the member entity at a byte offset of a struct, through nested structs and inline
 * arrays: every element of an array shares the member entity of its first.
 *
 * @param world The world
 * @param type The struct
 * @param offset Byte offset
 * @return The member entity, 0 when no member starts at the offset
 */
ecs_entity_t box_audio_member_at(
    const ecs_world_t *world,
    ecs_entity_t type,
    int32_t offset);

/** Set the ranges and the units of members of an audio component by name.
 *
 * @param world The world
 * @param type The component
 * @param members The members
 * @param count Number of members
 */
void box_audio_members_set(
    ecs_world_t *world,
    ecs_entity_t type,
    const box_audio_member_t *members,
    int32_t count);

/** Set the ranges and the units of the members of the synth components, from the clamps of
 * box_audio_synth_patch_clamp in the core.
 *
 * @param world The world
 */
void box_audio_synth_members_init(
    ecs_world_t *world);

/** Set the ranges and the units of the members of AudioModulator, AudioMacro and
 * AudioMacroMap, from the clamps of the modulators and macros of the core.
 *
 * @param world The world
 */
void box_audio_modulator_members_init(
    ecs_world_t *world);

/** Set the ranges and the units of the members of the Transport, songs, instruments, notes,
 * clips, tracks and placements, from the clamps of the timeline and the sequencer.
 *
 * @param world The world
 */
void box_audio_sequencer_members_init(
    ecs_world_t *world);

/** Set the ranges and the units of the members of the buses, sounds, sources, streams, the
 * settings, the status and the spatial components, from the clamps of the core, the spatial
 * model and the emitters.
 *
 * @param world The world
 */
void box_audio_mixer_members_init(
    ecs_world_t *world);

/** Set the ranges and the units of members of the audio component T, one
 * box_audio_member_t each */
#define box_audio_members(world, T, ...) \
    box_audio_members_set(world, ecs_id(T), (const box_audio_member_t[]){ __VA_ARGS__ }, \
        (int32_t)(sizeof((const box_audio_member_t[]){ __VA_ARGS__ }) / \
            sizeof(box_audio_member_t)))

#endif
