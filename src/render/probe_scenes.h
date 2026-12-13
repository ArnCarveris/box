/**
 * @file render/probe_scenes.h
 * @brief The scenes of an extract that captures probes as a frame budget allows, shared by the
 * light bake (bake.c) and the reflection probes (reflect.c): the registry of the scenes, the
 * cameras of their views, the environment of their captures, the budget, the time per capture,
 * the status and the task report.
 */

#ifndef BOX_RENDER_PROBE_SCENES_H
#define BOX_RENDER_PROBE_SCENES_H

#include "render.h"

/** Weight of a new measurement in the GPU time per probe capture */
#define BOX_RENDER_PROBE_SMOOTHING (0.5f)

/** GPU milliseconds per probe capture assumed until the backend measured one */
#define BOX_RENDER_PROBE_MS (1.0f)

/** The part of a scene with probe captures that every extract of them keeps, first in the
 * record of the scene of each */
typedef struct box_probe_scene_t {
    ecs_entity_t scene;     /**< Scene root, 0 for the default scene */
    ecs_entity_t entity;    /**< Entity with the component that captures the scene */
    bool seen;              /**< The component exists in this frame */
    bool viewed;            /**< A view of the scene is in the packet of this frame */
    bool sent;              /**< The backend has the resources of the scene */
    bool pending;           /**< The captures of the scene can progress this frame */
    bool relit;             /**< A change of the whole scene, such as a directional light, the
                             *   ambient or the environment, queued every probe since the
                             *   captures were dropped */
    bool settled;           /**< The captures converged once since they were dropped, or only
                             *   a relight is queued; PerfRun waits no more */
    float budget_ms;        /**< GPU milliseconds the captures of a frame may take */
    float credit;           /**< Share of a probe the budget of the last frame left */
    const char *error;      /**< Why the scene captures nothing, NULL for none */
    uint32_t env_handle;    /**< Cubemap of the environment the captures see where nothing
                             *   covers them, 0 for the hemisphere while it has no content */
    int32_t env_content;    /**< EnvironmentStatus.version that cubemap holds, of its last
                             *   content that did more than move, 0 without one */
    box_render_view_lights_t view; /**< Lights of the first view of the scene in this frame */
    ecs_vec_t cameras;      /**< vec3, cameras of the views of the scene in this frame */
} box_probe_scene_t;

/** Prepares or frees the part of the record of a scene after its box_probe_scene_t.
 *
 * @param s The scene
 */
typedef void (*box_probe_scene_hook_t)(
    box_probe_scene_t *s);

/** Destroys the backend resources of a scene and gives their handles back.
 *
 * @param handles The handles of the scenes
 * @param p The packet, receives the destroys
 * @param s The scene
 */
typedef void (*box_probe_scene_release_t)(
    box_render_handles_t *handles,
    box_render_packet_t *p,
    box_probe_scene_t *s);

/** Takes the GPU time of the captures the backend measured.
 *
 * @param world The world
 * @param out Receives the time
 * @return Whether the world renders with the GPU backend
 */
typedef bool (*box_probe_timing_t)(
    ecs_world_t *world,
    box_render_bake_timing_t *out);

/** How the scenes of an extract keep their records */
typedef struct box_probe_scenes_desc_t {
    ecs_size_t size;        /**< Size of the record of a scene, box_probe_scene_t first */
    uint32_t first_handle;  /**< First handle the pool gives out */
    box_probe_scene_hook_t init; /**< Prepares the rest of a new record, NULL for none */
    box_probe_scene_hook_t fini; /**< Frees the rest of a record, NULL for none */
    box_probe_scene_release_t release; /**< Releases a scene that lost its component */
} box_probe_scenes_desc_t;

/** The scenes of an extract that captures probes */
typedef struct box_probe_scenes_t {
    box_probe_scenes_desc_t desc; /**< How the records are kept */
    ecs_vec_t scenes;       /**< The records, desc.size each */
    box_render_handles_t handles; /**< Backend handles of the scenes */
    ecs_vec_t results;      /**< box_render_bake_result_t, scratch of the reported captures */
    float probe_ms;         /**< GPU milliseconds per probe capture */
    bool measured;          /**< probe_ms comes from a measurement */
    int32_t generation;     /**< Generation of the packets the scenes were sent with */
    int32_t pending;        /**< Probes left in the scenes that progress and did not settle */
    bool task;              /**< The probes left are reported, false while no scene progresses */
    int32_t task_total;     /**< Total of the report at the last frame */
    bool task_finished;     /**< The report shows its total done and ends at the next frame */
} box_probe_scenes_t;

/** Prepare the scenes of an extract.
 *
 * @param r The scenes
 * @param desc How the records are kept
 */
void box_probe_scenes_init(
    box_probe_scenes_t *r,
    const box_probe_scenes_desc_t *desc);

/** Free the scenes of an extract.
 *
 * @param r The scenes
 */
void box_probe_scenes_fini(
    box_probe_scenes_t *r);

/** Get the number of scenes.
 *
 * @param r The scenes
 * @return The number of scenes
 */
int32_t box_probe_scenes_count(
    const box_probe_scenes_t *r);

/** Get a scene by index.
 *
 * @param r The scenes
 * @param index Index of the scene
 * @return The record of the scene
 */
void* box_probe_scenes_get(
    const box_probe_scenes_t *r,
    int32_t index);

/** Find the record of a scene.
 *
 * @param r The scenes
 * @param scene The scene root
 * @return The record, NULL when the scene has none
 */
void* box_probe_scenes_find(
    const box_probe_scenes_t *r,
    ecs_entity_t scene);

/** Start a frame: forget which scenes were seen and viewed and the cameras of their views, and
 * mark every scene unsent when the packets have a new generation.
 *
 * @param r The scenes
 * @param p The packet
 * @return Whether the packets have a new generation
 */
bool box_probe_scenes_begin(
    box_probe_scenes_t *r,
    const box_render_packet_t *p);

/** Take the component of a scene in this frame, adding a record for a new scene.
 *
 * @param r The scenes
 * @param scene The scene root
 * @param entity The entity with the component
 * @return The record, valid until the next scene is added, NULL when the scene was taken in
 *         this frame already
 */
void* box_probe_scenes_take(
    box_probe_scenes_t *r,
    ecs_entity_t scene,
    ecs_entity_t entity);

/** Release and remove the scenes not taken in this frame.
 *
 * @param r The scenes
 * @param p The packet
 */
void box_probe_scenes_sweep(
    box_probe_scenes_t *r,
    box_render_packet_t *p);

/** Collect the cameras of the views of the packet into the record of their scene, relative to
 * the origin of the world, and the lights of the first view of each.
 *
 * @param r The scenes
 * @param p The packet
 */
void box_probe_scenes_views(
    box_probe_scenes_t *r,
    box_render_packet_t *p);

/** Take the environment the captures of a scene see where nothing covers them in this frame:
 * the cubemap of the source once it sent content, else the hemisphere.
 *
 * @param world The world
 * @param s The scene
 * @param source The entity with the environment, 0 for none
 */
void box_probe_scene_environment(
    ecs_world_t *world,
    box_probe_scene_t *s,
    ecs_entity_t source);

/** Take the GPU time of the captures the backend measured into the time per probe capture,
 * smoothed by BOX_RENDER_PROBE_SMOOTHING once it was measured.
 *
 * @param r The scenes
 * @param world The world
 * @param timing Takes the measurement of the backend
 */
void box_probe_scenes_timing(
    box_probe_scenes_t *r,
    ecs_world_t *world,
    box_probe_timing_t timing);

/** Get the probes a scene captures in a frame of its budget.
 *
 * The share of a probe the budget leaves carries over to the next frame. A frame costs a fixed
 * part besides its probes, which the time per probe holds: rounding down would keep a frame at
 * the count that measured it, while the carry lets the count settle where it fills the budget.
 *
 * @param r The scenes
 * @param s The scene
 * @param max Probes of a frame at most
 * @return Probes of the budget at the GPU time per probe, at least one
 */
int32_t box_probe_scene_budget(
    const box_probe_scenes_t *r,
    box_probe_scene_t *s,
    int32_t max);

/** Get the status component of the entity of a scene.
 *
 * @param world The world
 * @param s The scene
 * @param component The status component
 * @return The status, NULL when the entity is gone or has none
 */
const void* box_probe_scene_status(
    const ecs_world_t *world,
    const box_probe_scene_t *s,
    ecs_id_t component);

/** Check whether the error of a status is the error of a scene.
 *
 * @param s The scene
 * @param error The error of the status
 * @return Whether both are NULL or equal
 */
bool box_probe_scene_error_same(
    const box_probe_scene_t *s,
    const char *error);

/** Report the probes left of the scenes that progress as a task, not blocking. Once no scene
 * progresses the report shows its total done for one frame and ends.
 *
 * @param world The world
 * @param r The scenes
 * @param task Name of the task, a literal
 * @param busy Whether a scene progresses
 * @param done Probes done of the scenes that progress
 * @param total Probes of the scenes that progress
 */
void box_probe_scenes_report(
    ecs_world_t *world,
    box_probe_scenes_t *r,
    const char *task,
    bool busy,
    int32_t done,
    int32_t total);

#endif
