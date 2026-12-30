/**
 * @file physics/compound.h
 * @brief Pieces that are baked into one compound shape of Box3D, which only a static body can have.
 */

#ifndef BOX_PHYSICS_COMPOUND_H
#define BOX_PHYSICS_COMPOUND_H

#include "physics.h"

/** The pieces of a compound, in the frame of its body. It owns their hulls and triangles. */
typedef struct box_physics_compound_t {
    ecs_vec_t spheres;  /**< b3CompoundSphereDef */
    ecs_vec_t capsules; /**< b3CompoundCapsuleDef */
    ecs_vec_t hulls;    /**< b3CompoundHullDef */
    ecs_vec_t meshes;   /**< b3CompoundMeshDef, their materials set when it is baked */
    ecs_vec_t surfaces; /**< b3SurfaceMaterial, of each mesh */
} box_physics_compound_t;

/** Create a compound without pieces.
 *
 * @param compound The compound
 */
void box_physics_compound_init(
    box_physics_compound_t *compound);

/** Free the pieces of a compound.
 *
 * @param compound The compound
 */
void box_physics_compound_fini(
    box_physics_compound_t *compound);

/** Add a capsule, or a ball when it has no length.
 *
 * @param compound The compound
 * @param capsule The capsule
 * @param surface Its surface
 */
void box_physics_compound_capsule(
    box_physics_compound_t *compound,
    const b3Capsule *capsule,
    const b3SurfaceMaterial *surface);

/** Add a hull.
 *
 * @param compound The compound
 * @param hull The hull, which the compound destroys
 * @param surface Its surface
 */
void box_physics_compound_hull(
    box_physics_compound_t *compound,
    b3HullData *hull,
    const b3SurfaceMaterial *surface);

/** Add triangles.
 *
 * @param compound The compound
 * @param mesh The triangles, which the compound destroys
 * @param surface Their surface
 */
void box_physics_compound_mesh(
    box_physics_compound_t *compound,
    b3MeshData *mesh,
    const b3SurfaceMaterial *surface);

/** Bake the pieces.
 *
 * @param compound The compound
 * @return The baked compound, which copies them, NULL without pieces
 */
b3CompoundData* box_physics_compound_bake(
    box_physics_compound_t *compound);

#endif
