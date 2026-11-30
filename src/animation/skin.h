/**
 * @file animation/skin.h
 * @brief Internal API of the skinned meshes of box.animation: the bake of a Skin.
 */

#ifndef BOX_ANIMATION_SKIN_H
#define BOX_ANIMATION_SKIN_H

#include "animation.h"

/** Vectors of per vertex data of a skinned mesh: the bones, their weights, the linear color
 * with the roughness, and the metallic with whether the vertex shows textures */
#define BOX_SKIN_DATA (4)

/** Vectors of a pose of a bone in the surface assets of a skinned mesh: the rows of its matrix */
#define BOX_SKIN_ROWS (3)

/** Poses of a clip at most */
#define BOX_SKIN_FRAMES_MAX (4096)

/** Poses baked per second of a clip by a Skin without a rate */
#define BOX_SKIN_RATE (30.0f)

/** The mesh of a level of detail of a Skin: the level of detail of each shape of its rig */
typedef struct box_skin_level_t {
    box_vertex_t *vertices; /**< Vertices in the bind pose */
    vec4 *data;             /**< BOX_SKIN_DATA vectors per vertex */
    uint32_t *indices;      /**< Three per triangle */
    int32_t vertex_count;   /**< Vertices */
    int32_t index_count;    /**< Indices */
    bool same;              /**< No shape has this level: it is the mesh of the level before */
} box_skin_level_t;

/** The meshes and the poses baked for a Skin value */
typedef struct box_skin_bake_t {
    uint32_t serial;        /**< Bumped by every bake, part of the key of the mesh */
    uint32_t version;       /**< AnimatorWorld.version of the bake */
    bool dirty;             /**< A Skin with the value was set since the bake */
    box_skin_level_t levels[BOX_LOD_LEVELS_MAX]; /**< The mesh of each level of detail */
    vec4 *assets;           /**< The clip table and the poses of the bones, see skin.wgsl */
    int32_t asset_count;    /**< Vectors in assets */
    int32_t bone_count;     /**< Bones */
    vec3 min;               /**< Minimum of the bounds over every pose */
    vec3 max;               /**< Maximum of the bounds over every pose */
} box_skin_bake_t;

/** Bake a Skin: merge the shapes of its rig into one mesh and sample its clips into poses.
 *
 * Makes an instance of a prefab rig to read, so templates in it expand, and deletes it again:
 * the world must not be deferred.
 *
 * @param world The world
 * @param skin The skin
 * @param out Receives the bake, whose arrays it frees first
 */
void box_skin_bake(
    ecs_world_t *world,
    const Skin *skin,
    box_skin_bake_t *out);

/** Free the arrays of a bake.
 *
 * @param bake The bake
 */
void box_skin_bake_fini(
    box_skin_bake_t *bake);

/** Whether an entity draws a skinned mesh, so its Animator writes no component.
 *
 * @param world The world
 * @param e The entity
 * @return True when it has a Skin, its own or inherited
 */
bool box_skin_has(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Register Skin, its shape and the system that bakes it.
 *
 * @param world The world
 */
void box_skin_import(
    ecs_world_t *world);

#endif
