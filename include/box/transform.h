/**
 * @file box/transform.h
 * @brief Transform components: local pose, world matrix and static/dynamic tags.
 *
 * WorldTransform = parent * T * R * S, kept by observers for static entities and every frame for
 * movers. A descendant that inherits DynamicTransform through `(IsA, DynamicTransformSpread)`
 * has a WorldTransform that is not kept up to date: read it with box_transform_world.
 *
 * Positions are f64 for precision anywhere in a large world; the renderer draws relative to an
 * origin near the camera (box_transform_mat4). Rotation and Scale imply Position, every pose
 * component implies WorldTransform, and an entity without one is not drawn or picked.
 */

#ifndef BOX_TRANSFORM_H
#define BOX_TRANSFORM_H

#include "types.h"

#ifdef BOX_TRANSFORM_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Position relative to the parent, f64 */
ECS_STRUCT(Position, {
    double x; /**< X coordinate */
    double y; /**< Y coordinate */
    double z; /**< Z coordinate */
});

/** Euler angles in radians: x is pitch, y is yaw and z is roll.
 *
 * The angles are applied as yaw, then pitch, then roll, each about the axis of the
 * already rotated frame (the matrix is Ry * Rx * Rz). Combined pitch and yaw never
 * produce roll, so a camera rotated by pitch and yaw keeps a level horizon.
 */
ECS_STRUCT(Rotation, {
    float x; /**< Pitch, angle about X */
    float y; /**< Yaw, angle about Y */
    float z; /**< Roll, angle about Z */
});

/** Scale relative to the parent, defaults to one */
ECS_STRUCT(Scale, {
    float x; /**< X scale */
    float y; /**< Y scale */
    float z; /**< Z scale */
});

/** Local to world transform, computed by the engine: world = basis * local + position.
 *
 * The position is f64 so that it keeps its precision anywhere in a large world; rotation and
 * scale are f32. box_transform_mat4 gives the matrix relative to an origin.
 */
ECS_STRUCT(WorldTransform, {
    dvec3 position; /**< World position of the origin of the entity, the translation */
    mat3 basis;     /**< Rotation and scale: the world axes of the entity, column major */
});

/** Transform is recomputed every frame instead of on change, inherited by every descendant */
extern ECS_TAG_DECLARE(DynamicTransform);

/** Prefab with DynamicTransform that the descendants of dynamic entities inherit it from */
extern ECS_DECLARE(DynamicTransformSpread);

/** The engine does not write WorldTransform, the application does.
 *
 * Static descendants follow when the application writes it with ecs_set, or through a pointer
 * followed by ecs_modified; a write without an event leaves them at the old transform.
 */
extern ECS_TAG_DECLARE(ManualTransform);

/** Test whether the WorldTransform of the entities of a table is not kept: they inherit
 * DynamicTransform through `(IsA, DynamicTransformSpread)`, own no DynamicTransform nor
 * ManualTransform and have a Position.
 *
 * @param world The world
 * @param table The table, NULL for none
 * @return true when box_transform_world computes their world transform
 */
bool box_transform_spread(
    const ecs_world_t *world,
    const ecs_table_t *table);

/** Get the world transform of an entity: its WorldTransform, or for a descendant of a dynamic
 * entity whose WorldTransform is not kept (box_transform_spread) the transform of its nearest
 * ancestor with one times its local transform, computed into a buffer.
 *
 * @param world The world
 * @param e The entity, 0 for none
 * @param buf Receives the transform when it is computed
 * @return The world transform, NULL when the entity has no WorldTransform
 */
const WorldTransform* box_transform_world(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *buf);

/** Get the world transform of an entity of a table whose WorldTransform is not kept
 * (box_transform_spread): the transform of its nearest ancestor with one times its local
 * transform. A query loop tests box_transform_spread once per table and reads the field of
 * the other tables.
 *
 * @param world The world
 * @param e The entity
 * @param buf Receives the transform
 * @return buf
 */
const WorldTransform* box_transform_spread_world(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *buf);

/** Test whether the entities of a table are dynamic.
 *
 * @param world The world
 * @param table The table, NULL for none
 * @return true when the table owns DynamicTransform or inherits it, as spread descendants do
 */
bool box_transform_dynamic(
    const ecs_world_t *world,
    const ecs_table_t *table);

/** Find the mover an entity moves with: the nearest of the entity and its ancestors that owns
 * DynamicTransform, or that has it without inheriting it from DynamicTransformSpread, as an
 * instance of a dynamic prefab does.
 *
 * @param world The world
 * @param e The entity, 0 for none
 * @return The mover, 0 when the entity does not move with one
 */
ecs_entity_t box_transform_mover_of(
    const ecs_world_t *world,
    ecs_entity_t e);

/** The mover registry of a world: one index per mover in use, which the spatial index and the
 * render extract key their mover state by, with the world transform of each mover and the list
 * of the movers that moved. Index 0 is the identity and never a mover.
 *
 * TransformDynamic records a mover it moved, a set WorldTransform a ManualTransform mover, and
 * the registry sync in EcsPreStore the movers whose pose comes from an ancestor (no Position).
 *
 * The index of a mover whose last reference is dropped waits in a quarantine until the render
 * thread has finished the packet that dropped it (box_transform_movers_fence), so a packet in
 * flight never sees it reused. */
typedef struct box_transform_movers_t box_transform_movers_t;

/** Find the frame of a mover, whose world transform is the pose of the mover: the mover or its
 * nearest ancestor with a Position or ManualTransform.
 *
 * @param world The world
 * @param mover The mover
 * @return The frame, 0 when neither the mover nor an ancestor has one
 */
ecs_entity_t box_transform_mover_frame(
    const ecs_world_t *world,
    ecs_entity_t mover);

/** Get the mover registry of a world.
 *
 * @param world The world
 * @return The registry, NULL when box.transform is not imported
 */
box_transform_movers_t* box_transform_movers(
    const ecs_world_t *world);

/** Get the index of a mover, adding it to the registry, and count a reference to it.
 *
 * @param world The world
 * @param movers The registry
 * @param mover The mover, 0 for the identity
 * @return The index, 0 for the identity
 */
uint32_t box_transform_mover_ref(
    const ecs_world_t *world,
    box_transform_movers_t *movers,
    ecs_entity_t mover);

/** Drop a reference to a mover, freeing its index with the last one.
 *
 * @param movers The registry
 * @param index The index, 0 for the identity
 */
void box_transform_mover_unref(
    box_transform_movers_t *movers,
    uint32_t index);

/** Get the index of a mover without adding it.
 *
 * @param movers The registry
 * @param mover The mover
 * @return The index, 0 when the mover has none
 */
uint32_t box_transform_mover_find(
    const box_transform_movers_t *movers,
    ecs_entity_t mover);

/** Get the mover of an index.
 *
 * @param movers The registry
 * @param index The index
 * @return The mover, 0 for the identity or a free index
 */
ecs_entity_t box_transform_mover_entity(
    const box_transform_movers_t *movers,
    uint32_t index);

/** Get the world transform of a mover as of the last move the registry recorded: the transform
 * of the mover, or of its nearest ancestor with a Position when it has none.
 *
 * @param movers The registry
 * @param index The index
 * @return The transform, the identity for index 0
 */
const WorldTransform* box_transform_mover_pose(
    const box_transform_movers_t *movers,
    uint32_t index);

/** Get the number of indices of the registry, free ones included: every index is below it.
 *
 * @param movers The registry
 * @return The number of indices
 */
uint32_t box_transform_movers_count(
    const box_transform_movers_t *movers);

/** Add a reader of the moved list, which box_transform_movers_moved reads from.
 *
 * @param movers The registry
 * @return The id of the reader
 */
int32_t box_transform_movers_watch(
    box_transform_movers_t *movers);

/** Get the indices of the movers that moved since the last call of a reader. An index can be in
 * the list more than once, and can be free again by the time it is read.
 *
 * @param movers The registry
 * @param watcher The id of the reader (box_transform_movers_watch)
 * @param count Receives the number of indices
 * @return The indices
 */
const uint32_t* box_transform_movers_moved(
    box_transform_movers_t *movers,
    int32_t watcher,
    int32_t *count);

/** Hold freed indices in quarantine until the render thread finished the packets that may hold
 * them: an index freed while acquired packets were handed out is free again once released
 * reaches that count.
 *
 * @param movers The registry
 * @param acquired Packets handed to the main thread so far
 * @param released Packets the render thread finished so far
 */
void box_transform_movers_fence(
    box_transform_movers_t *movers,
    int64_t acquired,
    int64_t released);

/** Compute the local transform of a pose, T * R * S, as the transform systems compose it into
 * WorldTransform: the rotation is Ry * Rx * Rz (glm_euler_yxz), each column scaled, then the
 * translation. Pure, so the render thread computes rendered transitions with it.
 *
 * @param p Local position
 * @param r Local rotation, NULL for none
 * @param s Local scale, NULL for none
 * @param out Receives the transform
 */
void box_transform_local(
    const Position *p,
    const Rotation *r,
    const Scale *s,
    WorldTransform *out);

/** Get the Euler angles of a rotation matrix, the inverse of the rotation of box_transform_local.
 *
 * The matrix is a rotation, its columns of unit length. The pitch comes out in -PI/2..PI/2;
 * at a pitch of PI/2 or -PI/2 the roll is 0 and the yaw holds the turn about Y.
 *
 * @param m The rotation matrix, column major
 * @param out Receives the angles
 */
void box_transform_rotation(
    const mat3 m,
    Rotation *out);

/** Turn a rotation about an axis: the angles of the rotation followed by a turn about an axis
 * of the space the rotation is in, the space of the parent of its entity. A turn about an axis
 * of the rotation itself, a column of its matrix, turns it in its own space.
 *
 * Also the script function box.transform.rotate(rotation, axis, angle).
 *
 * @param r The rotation
 * @param axis The axis, of any length; a zero axis leaves the rotation as it is
 * @param angle The angle in radians, counterclockwise when the axis points at the viewer
 * @param out Receives the turned rotation, may be r
 */
void box_transform_turn(
    const Rotation *r,
    const vec3 axis,
    float angle,
    Rotation *out);

/** Turn a rotation about an axis of its own space: the angles of a turn about the axis followed
 * by the rotation, so that a turn about Z rolls an entity about its own forward axis.
 *
 * Also the script function box.transform.rotate_local(rotation, axis, angle).
 *
 * @param r The rotation
 * @param axis The axis, of any length; a zero axis leaves the rotation as it is
 * @param angle The angle in radians, counterclockwise when the axis points at the viewer
 * @param out Receives the turned rotation, may be r
 */
void box_transform_turn_local(
    const Rotation *r,
    const vec3 axis,
    float angle,
    Rotation *out);

/** Get the matrix of a world transform relative to an origin: its rotation and scale, and its
 * position minus the origin in f32. Precise near the origin; the origin is subtracted in f64.
 *
 * @param t The world transform
 * @param origin The origin, NULL for the world origin
 * @param out Receives the matrix
 */
void box_transform_mat4(
    const WorldTransform *t,
    const double *origin,
    mat4 out);

/** Set a world transform from a matrix relative to an origin, the inverse of
 * box_transform_mat4.
 *
 * @param m The matrix, its last row 0 0 0 1
 * @param origin The origin, NULL for the world origin
 * @param out Receives the world transform
 */
void box_transform_from_mat4(
    const mat4 m,
    const double *origin,
    WorldTransform *out);

/** Transform a point from the local space of a world transform to the world, in f64.
 *
 * @param t The world transform
 * @param local The point in local space
 * @param out Receives the world point
 */
void box_transform_point(
    const WorldTransform *t,
    const vec3 local,
    dvec3 out);

/** Compute the world bounds of local bounds placed by a transform: the box around the placed
 * box, computed in f64 and rounded outwards to f32 so it holds everything inside the local
 * bounds.
 *
 * @param t The transform
 * @param min Minimum corner of the local bounds
 * @param max Maximum corner of the local bounds
 * @param out_min Receives the minimum corner, may be min
 * @param out_max Receives the maximum corner, may be max
 */
void box_transform_bounds(
    const WorldTransform *t,
    const vec3 min,
    const vec3 max,
    vec3 out_min,
    vec3 out_max);

/** Compose two transforms: out = parent * local, the translation in f64.
 *
 * @param parent The parent transform
 * @param local The transform relative to the parent
 * @param out Receives the composed transform, may be parent or local
 */
void box_transform_mul(
    const WorldTransform *parent,
    const WorldTransform *local,
    WorldTransform *out);

/** Invert a transform, the translation in f64, so that box_transform_mul of the inverse and a
 * nearby transform gives a precise relative transform anywhere in a large world.
 *
 * @param t The transform, its basis not singular
 * @param out Receives the inverse, may be t
 */
void box_transform_inverse(
    const WorldTransform *t,
    WorldTransform *out);

/** Test whether two transforms are the same bit for bit, without their padding.
 *
 * @param a A transform
 * @param b A transform
 * @return Whether they are the same
 */
bool box_transform_equal(
    const WorldTransform *a,
    const WorldTransform *b);

/** Get the uniform scale of a world transform, the cube root of the absolute determinant of
 * its upper 3x3: the geometric mean of the axis lengths without shear. A scale within float
 * rounding of 1, as of a rotation, is 1, so an unscaled entity is unchanged bit for bit.
 *
 * @param transform The world transform
 * @return The scale, 0 for a flat transform, 1 for one that is not finite
 */
float box_transform_world_scale(
    const WorldTransform *transform);

/** Receives the entities whose WorldTransform a TransformStatic run changed, once per run
 * that changed any: every computed root and every descendant whose WorldTransform it wrote.
 *
 * An entity can be passed more than once. A root is passed also when it lost its
 * WorldTransform with its Position; ManualTransform descendants keep the transform the
 * application wrote and are not passed.
 *
 * @param world The world
 * @param entities The entities
 * @param count Number of entities
 * @param ctx The context passed to box_transform_on_moved
 */
typedef void (*box_transform_moved_t)(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx);

/** Call a function with the entities whose static transform TransformStatic changed.
 *
 * Static transforms are computed in EcsPreStore, so a change made later in a frame reaches
 * the function in the next frame, when its transform is known. Dynamic entities are never
 * passed.
 *
 * @param world The world
 * @param callback The function
 * @param ctx Context passed to the function
 * @param ctx_free Frees the context when the world is deleted, NULL for none
 */
void box_transform_on_moved(
    ecs_world_t *world,
    box_transform_moved_t callback,
    void *ctx,
    ecs_ctx_free_t ctx_free);

/** Call an observer callback for every entity that gains or loses DynamicTransform, owned or
 * inherited (through `(IsA, DynamicTransformSpread)` or a prefab).
 *
 * One box.transform observer serves every function, which costs less than an observer per
 * module: an inherited tag reaches an observer through a forwarded event per entity.
 *
 * The function gets the iterator of that observer with ctx replaced by its own context.
 * Entities deleted with their parent are not passed: the components they lose report that.
 *
 * @param world The world
 * @param callback The function
 * @param ctx Context the function finds in it->ctx
 * @param ctx_free Frees the context when the world is deleted, NULL for none
 */
void box_transform_on_dynamic(
    ecs_world_t *world,
    ecs_iter_action_t callback,
    void *ctx,
    ecs_ctx_free_t ctx_free);

/** Register the box.transform module.
 *
 * @param world The world
 */
void BoxTransformImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
