/**
 * @file animation/skin_fuse.h
 * @brief Internal API of the fused surface of a Skin: the shapes of a rig with SkinFuse meshed
 * into one smooth surface whose vertices bend with the bones of the shapes that shape them.
 */

#ifndef BOX_ANIMATION_SKIN_FUSE_H
#define BOX_ANIMATION_SKIN_FUSE_H

#include "skin.h"

/** A shape of a rig fused into its surface */
typedef struct box_skin_part_t {
    int32_t kind;           /**< The kind of shape, 0 for none */
    int32_t bone;           /**< The bone it moves with */
    vec4 params;            /**< Its dimensions: radius, length or half extents and radius */
    mat4 inverse;           /**< Moves a point of the rig into its local space */
    float scale;            /**< Smallest scale of its transform, local to rig distances */
    float smooth;           /**< SkinFuse.smooth */
    float reach;            /**< SkinFuse.reach */
    float vmin;             /**< Lowest local height, where its v is 1 */
    float vmax;             /**< Highest local height, where its v is 0 */
    vec3 min;               /**< Minimum of its bounds in the rig */
    vec3 max;               /**< Maximum of its bounds in the rig */
    vec4 shade;             /**< Linear color and roughness of its vertices */
    vec4 extra;             /**< Metallic and whether its vertices show textures */
    ecs_vec_t profile;      /**< vec2, the profile of a Lathe */
} box_skin_part_t;

/** Read a shape of a rig with SkinFuse into a part.
 *
 * @param world The world
 * @param e The entity of the shape
 * @param model Its transform relative to the root of the rig in the bind pose
 * @param bone The bone it moves with
 * @param out Receives the part
 * @return False when the entity has no SkinFuse or no shape that fuses, out is then empty
 */
bool box_skin_part_init(
    const ecs_world_t *world,
    ecs_entity_t e,
    const mat4 model,
    int32_t bone,
    box_skin_part_t *out);

/** Free a part.
 *
 * @param part The part
 */
void box_skin_part_fini(
    box_skin_part_t *part);

/** Mesh the fused surface of the parts of a rig and append it to a mesh, BOX_SKIN_DATA vectors
 * of data per vertex: its bones, their weights, and the material of its nearest part.
 *
 * @param parts The parts
 * @param part_count Parts
 * @param parents The bone above each bone, -1 for the root
 * @param pivots The origin of each bone in the bind pose
 * @param bone_count Bones
 * @param cell Size of the cells of the grid the surface is meshed on
 * @param vertices The box_vertex_t of the mesh
 * @param data The data of the mesh
 * @param indices The uint32_t indices of the mesh
 */
void box_skin_fuse(
    const box_skin_part_t *parts,
    int32_t part_count,
    const int32_t *parents,
    const vec3 *pivots,
    int32_t bone_count,
    float cell,
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices);

#endif
