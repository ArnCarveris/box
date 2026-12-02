/**
 * @file audio/automation.h
 * @brief Automation of box.audio: the lanes of the timeline and their points.
 */

#ifndef BOX_AUDIO_AUTOMATION_H
#define BOX_AUDIO_AUTOMATION_H

#include <box.h>
#include "output.h"

typedef struct box_audio_module_t box_audio_module_t;

/** Seconds between the values an automation samples from its curve, besides its keys */
#define BOX_AUDIO_AUTOMATION_STEP (0.01)

/** A ClipPlacement of an AutomationClip on a Track, resolved */
typedef struct box_audio_lane_t {
    ecs_entity_t placement; /**< The placement */
    ecs_entity_t track;     /**< Its track */
    ecs_entity_t clip;      /**< The entity with AutomationClip */
    int32_t entry;          /**< Its placement in the index of the timeline */
    const Curve *curve;     /**< The curve of its clip, as of the window */
    double start;           /**< First beat on the timeline */
    double end;             /**< Beat after the last one */
    double offset;          /**< Beats into the clip at which the placement starts */
    double length;          /**< Beats of a pass of a placement that loops, 0 when it does
                             *   not */
    int32_t target;         /**< Index of its target */
    int32_t member;         /**< Byte offset of the float member it moves in an effect
                             *   component */
    bool on;                /**< Its track and placement are not disabled, as of the
                             *   rebuild */
} box_audio_lane_t;

/** A frame a segment samples its automation at, with the beat it samples */
typedef struct box_audio_automation_point_t {
    uint64_t frame;         /**< Frame of the value */
    double beat;            /**< Beat of the timeline the value is taken at */
} box_audio_automation_point_t;

/** Counters of the automation, for the tests */
typedef struct box_audio_automation_stats_t {
    int64_t bus_sets;       /**< BUS_SET commands of automated values written */
    int64_t effect_sets;    /**< EFFECT_PARAMS commands written */
    int64_t macro_sets;     /**< MACRO commands of automated values written */
    int64_t restores;       /**< Values of a component sent after a lane ended */
    int64_t cancels;        /**< CANCEL commands written */
    int64_t rebuilds;       /**< Rebuilds of the lanes */
    int64_t errors;         /**< Clips whose error was logged */
} box_audio_automation_stats_t;

/** The automation lanes of the timeline, in automation.c */
typedef struct box_audio_automation_t {
    ecs_vec_t lanes;        /**< box_audio_lane_t, by target, then start, then placement */
    ecs_vec_t targets;      /**< box_audio_target_t */
    ecs_vec_t past;         /**< box_audio_segment_t of the earlier windows that did not
                             *   play yet, which a change schedules again */
    ecs_vec_t points;       /**< box_audio_automation_point_t, what a segment samples */
    ecs_map_t logged;       /**< Clips whose error was logged, until they change */
    bool dirty;             /**< The lanes need a rebuild and what they scheduled ahead a
                             *   new schedule */
    bool stale;             /**< Some target is stale */
    int32_t revision;       /**< Revision of the index of the placements the lanes were built
                             *   from */
    double expect;          /**< Beat the next segment starts at, NAN after a reset */
    box_audio_automation_stats_t stats; /**< Counters */
} box_audio_automation_t;

/** Register the observers and the timeline hook of the automation clips. After
 * box_audio_sequencer_init, whose query of the placements it shares.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_automation_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Free the automation lanes of the module.
 *
 * @param state The state
 */
void box_audio_automation_fini(
    box_audio_module_t *state);

#endif
