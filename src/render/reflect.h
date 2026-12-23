/**
 * @file render/reflect.h
 * @brief State of the reflection probes of a scene, shared by reflect.c and reflect_follow.c,
 * which moves the scene probe along with the focus of a streamed scene.
 */

#ifndef BOX_RENDER_REFLECT_H
#define BOX_RENDER_REFLECT_H

#include "bake.h"

/** A reflection plane a view may render, for box_render_planar_select */
typedef struct box_render_planar_plane_t {
    float plane[4];         /**< Unit normal and minus its dot with a point of the plane,
                             *   positive on the front side */
} box_render_planar_plane_t;

/** Texture array layers the reflection probe slots assume while no device reports its limit,
 * the WebGPU default of maxTextureArrayLayers */
#define BOX_RENDER_REFLECT_LAYERS (256)

/** A resident reflection probe as the reflection probe buffer of its scene holds it.
 *
 * The buffer lists the resident probes of a scene in blend order: higher priority first, then
 * the smaller influence box, the scene probe last. The boxes are centered on center and
 * oriented by axes.
 */
typedef struct box_render_reflection_probe_t {
    float center[3];        /**< World center of the influence and projection boxes */
    float blend;            /**< Distance inside the influence box over which it fades out */
    float axes[3][4];       /**< World directions of the local x, y and z axes, unit length, w
                             *   unused */
    float extent[3];        /**< Half size of the influence box */
    int32_t priority;       /**< ReflectionProbe.priority, INT32_MIN for the scene probe */
    float projection[3];    /**< Half size of the projection box, zero for no box projection */
    uint32_t slot;          /**< Cubemap slot of the probe */
    float capture[3];       /**< World capture point */
    uint32_t scene;         /**< 1 for the scene probe, 0 for a ReflectionProbe */
    uint32_t ready;         /**< 1 when views can sample the slot: its capture was reported or
                             *   runs before the targets of this packet */
    uint32_t previous;      /**< Slot of the previous capture of the scene probe that fades out
                             *   after it followed the focus, valid while fade is above 0 */
    float fade;             /**< Weight of the previous capture, 1 to 0, 0 for none */
    uint32_t local;         /**< 1 when the cubemap of the slot looks along axes, as for a probe
                             *   a mover carries, 0 along the world axes */
} box_render_reflection_probe_t;

/** A probe of a scene */
typedef struct box_reflect_probe_t {
    ecs_entity_t entity;    /**< Entity with the ReflectionProbe, 0 for the scene probe */
    box_render_reflection_probe_t data; /**< Boxes and capture point, slot when resident */
    int32_t slot;           /**< Cubemap slot, -1 when the probe is not resident */
    uint32_t stamp;         /**< Extract that last saw the probe, stale ones are removed */
    bool captured;          /**< The backend reported the capture of the probe into its slot */
    bool queued;            /**< A change since that capture or the one in flight queued the
                             *   probe for a new capture */
    uint32_t ticket;        /**< Ticket of the capture in flight */
    int32_t packet;         /**< Packet of the capture in flight, as RenderStatus.submitted after
                             *   it, 0 for none */
    ecs_entity_t mover;     /**< Mover that carries the probe, 0 for none */
    box_render_reflection_probe_t local; /**< Boxes and capture point of a probe a mover
                             *   carries in the frame of the mover, which keeps its capture */
} box_reflect_probe_t;

/** The probes of one scene with ReflectionBake */
typedef struct box_reflect_scene_t {
    box_probe_scene_t base; /**< The scene, with ReflectionBake as its entity */
    dvec3 origin;           /**< Render origin of the extract, which the lights are relative to;
                             *   the points of the scene are relative to the origin of the world */
    bool placed;            /**< The scene probe was placed at least once */
    float height;           /**< ReflectionBake.scene_probe_height the scene probe was placed at */
    vec3 scene_capture;     /**< Capture point of the scene probe */
    bool follow;            /**< The scene probe follows a focus of the scene in this frame */
    bool anchored;          /**< The scene probe was placed at the focus at anchor */
    vec3 anchor;            /**< Focus position the scene probe was last placed at */
    float follow_radius;    /**< ReflectionBake.follow_radius of this frame */
    float follow_blend;     /**< ReflectionBake.follow_blend of this frame */
    int32_t previous;       /**< Slot holding the previous capture of the scene probe after it
                             *   followed the focus, shown until the new one is ready and then
                             *   faded out, -1 for none */
    float fade;             /**< Weight of that previous capture, 1 until the new one is ready */
    ecs_vec_t probes;       /**< box_reflect_probe_t */
    int32_t scene_index;    /**< Index of the scene probe in probes, -1 for none */
    ecs_vec_t slots;        /**< uint8_t per slot, 1 while a probe has it */
    int32_t resident;       /**< Probes with a slot */
    ecs_vec_t list;         /**< box_render_reflection_probe_t, resident probes in blend order */
    ecs_vec_t sent_list;    /**< box_render_reflection_probe_t the backend has */
    uint32_t buffer;        /**< Handle of the reflection probe buffer, 0 for none */
    uint32_t capacity;      /**< Probes the buffer holds, 0 while the backend lacks it */
    int32_t resolution;     /**< ReflectionBake.resolution of this frame */
    uint32_t cubes;         /**< Slots of the cubemap array the backend has, 0 for none */
    int32_t made;           /**< Resolution of that cubemap array */
    uint32_t ticket;        /**< Ticket of the next capture */
    int32_t captured;       /**< Resident probes the backend reported captured */
    bool bounded;           /**< The static bounds were taken at least once */
    uint64_t revision;      /**< Static revision of the spatial index of the scene the
                             *   bounds were taken at, see box_spatial_static_revision */
    vec3 min;               /**< Minimum corner of the static bounds of the scene */
    vec3 max;               /**< Maximum corner of the static bounds of the scene */
    uint32_t volume;        /**< Probe volume a view of the scene samples, 0 for none */
    uint32_t volume_buffer; /**< Probe buffer of that volume the views show */
    uint32_t sector_volume; /**< Sector grid a view of the scene samples, 0 for none */
    uint32_t sector_volume_buffer; /**< Probe buffer of that grid the views show */
    int32_t captures;       /**< Captures the backend reported since the scene got its
                             *   ReflectionBake */
    box_bake_light_record_t record; /**< Lights of the views when the scene was last viewed */
    bool env_known;         /**< env_was_handle and env_was_content hold those of a frame */
    uint32_t env_was_handle; /**< env_handle when the probes were last invalidated */
    int32_t env_was_content; /**< env_content when the probes were last invalidated */
    bool bake_known;        /**< bake_handle and bake_switches hold the light bake of a frame */
    uint32_t bake_handle;   /**< Volume handle of the light bake of the scene, 0 for none */
    int32_t bake_switches;  /**< box_bake_volume_t.switches of that light bake */
    bool bake_settled;      /**< That light bake settled or does not compute, or the scene
                             *   has none */
    box_bake_threshold_t threshold; /**< Thresholds of the ReflectionBake of this frame */
    int32_t landed;         /**< Resident probes with a capture, current or not */
} box_reflect_scene_t;

/** Free the slot of the previous capture of the scene probe when it has one.
 *
 * @param s The scene
 */
void box_reflect_drop_previous(
    box_reflect_scene_t *s);

/** Move the next capture of the scene probe that followed the focus to a new place into a free
 * slot, keeping its capture in its old slot as the previous one that shows until the new
 * capture is ready and then fades out.
 *
 * @param s The scene
 * @param probe The scene probe
 * @return Whether it moved, false without a current capture to keep or a free slot
 */
bool box_reflect_hold(
    box_reflect_scene_t *s,
    box_reflect_probe_t *probe);

/** Fade out the previous capture of the scene probe once its new capture is ready, freeing its
 * slot when it is gone.
 *
 * @param s The scene
 * @param delta Seconds since the last frame
 */
void box_reflect_fade(
    box_reflect_scene_t *s,
    float delta);

/** Check whether a sphere around a point reaches a box.
 *
 * @param point The center of the sphere
 * @param center World center of the box
 * @param half World half size of the box
 * @param radius Radius of the sphere
 * @return Whether the box is within radius of the point
 */
bool box_reflect_within(
    const float *point,
    const vec3 center,
    const vec3 half,
    float radius);

/** Find the focus a scene probe follows: the first focus of the scene, see box_world_focus.
 *
 * @param world The world
 * @param scene The scene
 * @param out Receives the local world position of the focus
 * @return Whether the scene has a focus
 */
bool box_reflect_focus(
    const ecs_world_t *world,
    ecs_entity_t scene,
    vec3 out);

/** Place the scene probe of a scene that follows the focus at height above it, when it was
 * not placed there yet or the focus moved more than distance from where it was placed.
 *
 * @param s The scene
 * @param focus The local world position of the focus
 * @param height ReflectionBake.scene_probe_height
 * @param distance ReflectionBake.follow_distance
 */
void box_reflect_place_focus(
    box_reflect_scene_t *s,
    const vec3 focus,
    float height,
    float distance);

/** Write the matrix that mirrors points about a plane.
 *
 * It maps p to p - 2 (n . p + d) n for the unit normal n and the offset d, so its determinant
 * is -1 and it is its own inverse.
 *
 * @param plane Unit normal and minus its dot with a point of the plane
 * @param out Receives the matrix
 */
void box_render_planar_matrix(
    const float *plane,
    mat4 out);

/** Make the near plane of a reversed Z perspective projection the clip plane of a reflection
 * (Lengyel, "Oblique View Frustum Depth Projection and Clipping").
 *
 * Its z row becomes w - a * plane: a point on the plane gets depth 1, a point on its negative
 * side a depth above 1, which is clipped. The x, y and w rows do not change, so the image keeps
 * the screen of the projection.
 *
 * The far plane passes through the corner of the frustum farthest along the plane, so depth
 * stays at or above 0 within the frustum, for a finite and an infinite far plane alike.
 *
 * @param proj The projection, as box_camera_projection makes it
 * @param plane The clip plane in view space, keeping its positive side
 * @param out Receives the projection, which may be proj
 * @return Whether the plane crosses the frustum; when not, out is proj
 */
bool box_render_planar_oblique(
    mat4 proj,
    const float *plane,
    mat4 out);

/** Make the near plane of the projection of a view its near clip (box_render_view_t.near_clip),
 * with box_render_planar_oblique. A view through a warp cuts its fragments instead.
 *
 * @param v The view
 * @param proj Its projection, as box_camera_projection makes it
 * @param out Receives the projection, which may be proj
 * @return Whether the view has a near clip that crosses its frustum; when not, out is proj
 */
bool box_render_view_near_clip(
    const box_render_view_t *v,
    mat4 proj,
    mat4 out);

/** Pick the planes a view renders reflections of: those that cross its frustum and have its
 * camera on their front side, at most BOX_PLANAR_REFLECTION_MAX, nearest to the camera first,
 * then by index.
 *
 * The frustum is the one box_render_view_sees tests, a camera that follows the aspect of its
 * surface taken at an aspect of 4; the planes are unbounded.
 *
 * @param v The view, with a perspective camera
 * @param planes The planes
 * @param count Planes
 * @param out Receives the indices of the planes picked, BOX_PLANAR_REFLECTION_MAX of room
 * @return Planes picked
 */
int32_t box_render_planar_select(
    const box_render_view_t *v,
    const box_render_planar_plane_t *planes,
    int32_t count,
    int32_t *out);

/** Register the system that gives every lit perspective view of a scene with a MeshShader
 * with planar_reflection the PlanarReflections of the
 * scene of its camera it renders (box_render_planar_select), after the light extract.
 *
 * @param world The world
 */
void box_render_planar_init(
    ecs_world_t *world);

/** Register the system that keeps the reflection probes of every scene with ReflectionBake.
 *
 * Runs after the bake extract, whose change records queue the probes a change reaches for a new
 * capture. Probes keep their cubemap slot while they stay resident; the resident probes of a
 * scene are uploaded to its reflection probe buffer when they change.
 *
 * @param world The world
 */
void box_render_reflect_init(
    ecs_world_t *world);

/** Get the resident reflection probes of a scene.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param count Receives the number of probes
 * @return The probes in blend order, valid until the next extract, NULL when the scene has
 *         no ReflectionBake
 */
const box_render_reflection_probe_t* box_render_reflect_probes(
    const ecs_world_t *world,
    ecs_entity_t scene,
    int32_t *count);

/** Get the reflection probe cubemap array of a scene.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @return Handle of its BOX_RENDER_REFLECTION, 0 when the scene has none
 */
uint32_t box_render_reflect_texture(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** Get the resident reflection probes of a scene that wait for a capture, in the order they are
 * captured: the scene probe first, then nearer to the cameras of the scene.
 *
 * A probe waits until its first capture is in a packet, and again from a change of what it
 * shows until the capture after that change is in a packet; until then it shows its previous
 * capture.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param out Receives the entity of each probe, 0 for the scene probe, NULL for none
 * @param max Entities out holds
 * @return Probes that wait, which may be more than max
 */
int32_t box_render_reflect_queue(
    const ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t *out,
    int32_t max);

/** Mark the resident reflection probes of a scene captured with nothing queued, as if the
 * backend reported their captures, for tests that run without the GPU backend. The
 * ReflectionBakeStatus follows in the next frame.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 */
void box_render_reflect_settle(
    ecs_world_t *world,
    ecs_entity_t scene);

#endif
