/**
 * @file animation/skin.h
 * @brief Internal API of the skinned meshes of box.animation: the bake of a Skin.
 */

#ifndef BOX_ANIMATION_SKIN_H
#define BOX_ANIMATION_SKIN_H

#include "animation.h"
#include "skin_pose.h"

/** Vectors of per vertex data of a skinned mesh: the bones, their weights, the linear color
 * with the roughness, and the metallic with whether the vertex shows textures */
#define BOX_SKIN_DATA (4)

/** Vectors of a pose of a bone in the surface assets of a skinned mesh: the rows of its matrix */
#define BOX_SKIN_ROWS (3)

/** Poses baked per second of a clip by a Skin without a rate */
#define BOX_SKIN_RATE (30.0f)

/** Size of the cells of a fused surface of a Skin without a cell */
#define BOX_SKIN_CELL (0.015f)

/** Largest distance the reduction of a fused surface moves it, in cells */
#define BOX_SKIN_REDUCE_ERROR (0.2f)

/** Longest edge the reduction of a fused surface makes, in cells */
#define BOX_SKIN_REDUCE_EDGE (6.0f)

/** Poses of a clip at most */
#define BOX_SKIN_FRAMES_MAX (4096)

/** The mesh of a level of detail of a Skin: the level of detail of each shape of its rig */
typedef struct box_skin_level_t {
    box_vertex_t *vertices; /**< Vertices in the bind pose */
    vec4 *data;             /**< BOX_SKIN_DATA vectors per vertex */
    uint32_t *indices;      /**< Three per triangle */
    int32_t vertex_count;   /**< Vertices */
    int32_t index_count;    /**< Indices */
    bool same;              /**< No shape has this level: it is the mesh of the level before */
} box_skin_level_t;

/** A bone of a baked Skin, after the bones above it */
typedef struct box_skin_bone_t {
    int32_t parent;         /**< Bone above it, -1 for the root */
    vec3 pose[3];           /**< Its position, rotation and scale in the bind pose */
    mat4 rel;               /**< Transform of the parent of its node relative to the bone above */
    mat4 rest;              /**< rel times its transform in the bind pose */
    mat4 inverse;           /**< Inverse of its transform relative to the root in the bind pose */
    vec3 min;               /**< Minimum of the vertices it moves in the bind pose */
    vec3 max;               /**< Maximum of them, below min when it moves none */
    char *path;             /**< Path of its node from the root as in a track, NULL for the root
                             *   or without a name on the way, owned */
} box_skin_bone_t;

/** A track of a clip of a baked Skin that keys one number of the pose of a bone */
typedef struct box_skin_channel_t {
    int32_t bone;           /**< The bone */
    int32_t part;           /**< 0 position, 1 rotation, 2 scale */
    int32_t axis;           /**< 0 x, 1 y, 2 z */
    Curve curve;            /**< Copy of the curve of the track, owned */
} box_skin_channel_t;

/** A clip of a baked Skin */
typedef struct box_skin_clip_t {
    int32_t first;          /**< Its first channel */
    int32_t count;          /**< Its channels */
    float duration;         /**< Its duration */
} box_skin_clip_t;

/** The meshes and the skeleton baked for a Skin value */
typedef struct box_skin_bake_t {
    uint32_t serial;        /**< Bumped by every bake, part of the key of the mesh */
    uint64_t versions;      /**< Hash of the versions of the clips at the bake */
    bool dirty;             /**< A Skin with the value was set since the bake */
    box_skin_level_t levels[BOX_LOD_LEVELS_MAX]; /**< The mesh of each level of detail */
    box_skin_bone_t *bones; /**< The bones, parents first */
    int32_t bone_count;     /**< Bones */
    box_skin_channel_t *channels; /**< The channels of every clip, by clip */
    int32_t channel_count;  /**< Channels */
    box_skin_clip_t *clips; /**< A clip per clip of the Skin */
    int32_t clip_count;     /**< Clips */
    vec4 *assets;           /**< The clip table and the poses of the bones, see skin.wgsl */
    int32_t asset_count;    /**< Vectors in assets */
    vec3 min;               /**< Minimum of the bounds over the poses of the clips */
    vec3 max;               /**< Maximum of the bounds over the poses of the clips */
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

/** Get the bake of a Skin value.
 *
 * @param world The world
 * @param skin The skin
 * @return The bake, NULL when the value was not baked
 */
const box_skin_bake_t* box_skin_bake_of(
    const ecs_world_t *world,
    const Skin *skin);

/** Get where the bones of a bake are at a time of one of its clips.
 *
 * @param bake The bake
 * @param clip Index of the clip, -1 for the bind pose
 * @param time Seconds from the start of the clip
 * @param model Receives the transform of each bone relative to the root
 */
void box_skin_models(
    const box_skin_bake_t *bake,
    int32_t clip,
    float time,
    mat4 *model);

/** Free the arrays of a bake.
 *
 * @param bake The bake
 */
void box_skin_bake_fini(
    box_skin_bake_t *bake);

/** Signal that a clip changed, so the system checks the bakes of the skins.
 *
 * @param world The world
 */
void box_skin_clip_changed(
    ecs_world_t *world);

/** Register Skin, its shape and the system that bakes it.
 *
 * @param world The world
 */
void box_skin_import(
    ecs_world_t *world);

#endif
