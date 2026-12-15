/**
 * @file transform/transform.h
 * @brief Functions shared by the static and dynamic transform implementations.
 */

#include <box.h>
#include "transform_version.h"

/** Compute the world transforms of one depth level of the ChildOf hierarchy.
 *
 * @param world The world
 * @param query Query for dynamic ChildOf entities, grouped by depth
 * @param depth The hierarchy depth to compute
 * @param movers The mover registry, which records the movers whose transform changed
 */
void transformDynamicChildOf(
    ecs_world_t *world,
    ecs_query_t *query,
    uint64_t depth,
    box_transform_movers_t *movers);

/** Compute the world transforms of one depth level of the Parent hierarchy.
 *
 * @param world The world
 * @param query Query for dynamic Parent entities, grouped by depth
 * @param depth The hierarchy depth to compute
 * @param movers The mover registry, which records the movers whose transform changed
 */
void transformDynamicParent(
    ecs_world_t *world,
    ecs_query_t *query,
    uint64_t depth,
    box_transform_movers_t *movers);

/** Compute a world pose from current transform inputs and record the script's dependencies.
 *
 * @param ctx The call context
 * @param e The entity
 * @param out Receives the composition of the entity's pose and its ancestors
 * @return Whether the entity itself has a pose
 */
bool box_transform_world_read(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t e,
    WorldTransform *out);

/** Compute the world transform of one entity from its parent and local transform.
 *
 * @param t_parent World transform of the parent, NULL for a root
 * @param t Receives the world transform
 * @param p Local position
 * @param r Local rotation, NULL for none
 * @param s Local scale, NULL for none
 */
void transformSingle(
    const WorldTransform *t_parent,
    WorldTransform *t,
    const Position *p,
    const Rotation *r,
    const Scale *s);

/** Recursively compute the world transforms of the children of an entity, a table of children
 * at a time. A ManualTransform child keeps its world transform; its children are computed from
 * it.
 *
 * @param world The world
 * @param e The parent entity
 * @param t The world transform of the parent
 * @param version The transform version of the current frame
 * @param moved Receives the entities whose world transform was written
 */
void transformTree(
    const ecs_world_t *world,
    ecs_entity_t e,
    const WorldTransform *t,
    uint64_t version,
    ecs_vec_t *moved);

/** Get the transform version of the current frame, which the static transforms stamp.
 *
 * @param world The world
 * @return The version
 */
uint64_t transformVersion(
    const ecs_world_t *world);

/** Entries of the cache of computed world transforms, a power of two */
#define TRANSFORM_WORLD_CACHE (16384)

/** The transform of a spread entity relative to its anchor, the nearest ancestor that keeps
 * its WorldTransform (box_transform_spread), which box_transform_world computed */
typedef struct {
    ecs_entity_t entity;          /**< The entity, 0 for an empty entry */
    ecs_entity_t anchor;          /**< The anchor, 0 when no ancestor keeps a WorldTransform */
    uint64_t epoch;               /**< Epoch of the cache it was computed in, else it is stale */
    uint64_t version;             /**< Version of the anchor it was computed at, else stale */
    WorldTransform rel;           /**< The transform relative to the anchor */
} transform_world_cached_t;

/** The transforms of spread entities relative to their anchors. A local change under an anchor
 * advances its version; a hierarchy, DynamicTransform or ManualTransform change, a removed Position
 * or a dynamic transform update (written without events) the epoch. Anchor moves change neither. */
typedef struct {
    transform_world_cached_t *entries; /**< TRANSFORM_WORLD_CACHE entries, NULL until used */
    uint64_t epoch;               /**< Advances with every change of a hierarchy and frame */
    ecs_map_t versions;           /**< Anchor to its version, 0 for one not in the map */
} transform_world_cache_t;

/** Singleton through which box_transform_world finds the cache of a world */
typedef struct {
    transform_world_cache_t *cache; /**< The cache, freed with the world */
} TransformWorldCache;

extern ECS_COMPONENT_DECLARE(TransformWorldCache);

/** Drop every transform box_transform_world computed: a hierarchy, DynamicTransform or
 * ManualTransform changed, or an entity lost its Position. Nothing is dropped while ecs_fini
 * deletes the world.
 *
 * @param world The world
 */
void transformWorldCacheInvalidate(
    const ecs_world_t *world);

/** Drop the transforms box_transform_world computed under the anchors of entities whose local
 * transform changed, the entities of an observer event.
 *
 * @param it The observer iterator
 */
void transformWorldCacheLocal(
    const ecs_iter_t *it);

/** Find the world transform of the nearest ancestor that has one (box_transform_world).
 *
 * @param world The world
 * @param parent The parent to start the search at
 * @param buf Receives the transform when it is computed
 * @return The world transform, NULL when no ancestor has one
 */
const WorldTransform* transformGetParentWorldTransform(
    const ecs_world_t *world,
    ecs_entity_t parent,
    WorldTransform *buf);

/** Test whether the entities of an OnRemove observer are being deleted.
 *
 * Entities deleted with their parent come without a destination table (Parent hierarchies),
 * from a table marked for deletion (ChildOf cascades), or move to an empty table while their
 * parent's ChildOf record is marked for deletion (the parent is also a relationship target).
 *
 * Work for them is wasted. The root of a deleted tree is not detected, which costs one entry.
 * While ecs_fini deletes the world every OnRemove event deletes the entities.
 *
 * @param it The observer iterator
 * @return true for an OnRemove event that deletes the entities
 */
bool transformDeleting(
    const ecs_iter_t *it);

/** Stop spreading DynamicTransform to the children of entities that are no longer dynamic.
 *
 * Children that own the tag (added by the application, or by a component such as Velocity
 * that implies DynamicTransform) stay dynamic.
 *
 * @param it The iterator of an OnRemove DynamicTransform observer
 * @param deleting Whether the entities are being deleted
 */
void transformDynamicUnspread(
    ecs_iter_t *it,
    bool deleting);

/** Create a namespace of box.transform, such as static, and make it the scope.
 *
 * @param world The world
 * @param name The name of the namespace
 * @return The previous scope, for ecs_set_scope after the registrations
 */
ecs_entity_t transformScopePush(
    ecs_world_t *world,
    const char *name);

/** Singleton that owns the mover registry of a world */
typedef struct {
    box_transform_movers_t *movers; /**< The registry */
} TransformMovers;

extern ECS_COMPONENT_DECLARE(TransformMovers);

/** Record a mover whose WorldTransform was written, when it is in the registry.
 *
 * @param movers The registry, NULL for none
 * @param e The entity whose WorldTransform was written
 * @param pose The WorldTransform
 */
void transformMoversWritten(
    box_transform_movers_t *movers,
    ecs_entity_t e,
    const WorldTransform *pose);

/** Register the mover registry and its sync, after the transform systems of EcsPreStore.
 *
 * @param world The world
 */
void TransformMoversImport(
    ecs_world_t *world);

/** Register the systems and observers of dynamic transforms.
 *
 * @param world The world
 */
void TransformDynamicImport(
    ecs_world_t *world);

/** Register the systems and observers of static transforms.
 *
 * Changes of a disabled entity do not reach the observers, so an entity that is enabled again
 * computes its transform from what it has now.
 *
 * @param world The world
 */
void TransformStaticImport(
    ecs_world_t *world);
