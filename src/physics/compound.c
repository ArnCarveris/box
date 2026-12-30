/**
 * @file physics/compound.c
 * @brief Collects the pieces of a compound shape and bakes them (compound.h).
 */

#include "compound.h"

void box_physics_compound_init(
    box_physics_compound_t *compound)
{
    ecs_vec_init_t(NULL, &compound->spheres, b3CompoundSphereDef, 0);
    ecs_vec_init_t(NULL, &compound->capsules, b3CompoundCapsuleDef, 0);
    ecs_vec_init_t(NULL, &compound->hulls, b3CompoundHullDef, 0);
    ecs_vec_init_t(NULL, &compound->meshes, b3CompoundMeshDef, 0);
    ecs_vec_init_t(NULL, &compound->surfaces, b3SurfaceMaterial, 0);
}

void box_physics_compound_fini(
    box_physics_compound_t *compound)
{
    b3CompoundHullDef *hulls = ecs_vec_first_t(&compound->hulls, b3CompoundHullDef);
    b3CompoundMeshDef *meshes = ecs_vec_first_t(&compound->meshes, b3CompoundMeshDef);
    for (int32_t i = 0; i < ecs_vec_count(&compound->hulls); i ++) {
        b3DestroyHull(ECS_CONST_CAST(b3HullData*, hulls[i].hull));
    }

    for (int32_t i = 0; i < ecs_vec_count(&compound->meshes); i ++) {
        b3DestroyMesh(ECS_CONST_CAST(b3MeshData*, meshes[i].meshData));
    }

    ecs_vec_fini_t(NULL, &compound->spheres, b3CompoundSphereDef);
    ecs_vec_fini_t(NULL, &compound->capsules, b3CompoundCapsuleDef);
    ecs_vec_fini_t(NULL, &compound->hulls, b3CompoundHullDef);
    ecs_vec_fini_t(NULL, &compound->meshes, b3CompoundMeshDef);
    ecs_vec_fini_t(NULL, &compound->surfaces, b3SurfaceMaterial);
}

void box_physics_compound_capsule(
    box_physics_compound_t *compound,
    const b3Capsule *capsule,
    const b3SurfaceMaterial *surface)
{
    if (b3Distance(capsule->center1, capsule->center2) > b3GetLengthUnitsPerMeter() * 1e-3f) {
        *ecs_vec_append_t(NULL, &compound->capsules, b3CompoundCapsuleDef) =
            (b3CompoundCapsuleDef){ *capsule, *surface };
    } else {
        *ecs_vec_append_t(NULL, &compound->spheres, b3CompoundSphereDef) =
            (b3CompoundSphereDef){ { capsule->center1, capsule->radius }, *surface };
    }
}

void box_physics_compound_hull(
    box_physics_compound_t *compound,
    b3HullData *hull,
    const b3SurfaceMaterial *surface)
{
    *ecs_vec_append_t(NULL, &compound->hulls, b3CompoundHullDef) =
        (b3CompoundHullDef){ hull, b3Transform_identity, *surface };
}

void box_physics_compound_mesh(
    box_physics_compound_t *compound,
    b3MeshData *mesh,
    const b3SurfaceMaterial *surface)
{
    *ecs_vec_append_t(NULL, &compound->meshes, b3CompoundMeshDef) = (b3CompoundMeshDef){
        .meshData = mesh, .transform = b3Transform_identity, .scale = b3Vec3_one,
        .materialCount = 1
    };
    *ecs_vec_append_t(NULL, &compound->surfaces, b3SurfaceMaterial) = *surface;
}

b3CompoundData* box_physics_compound_bake(
    box_physics_compound_t *compound)
{
    b3CompoundDef def = {
        .capsules = ecs_vec_first_t(&compound->capsules, b3CompoundCapsuleDef),
        .capsuleCount = ecs_vec_count(&compound->capsules),
        .hulls = ecs_vec_first_t(&compound->hulls, b3CompoundHullDef),
        .hullCount = ecs_vec_count(&compound->hulls),
        .meshes = ecs_vec_first_t(&compound->meshes, b3CompoundMeshDef),
        .meshCount = ecs_vec_count(&compound->meshes),
        .spheres = ecs_vec_first_t(&compound->spheres, b3CompoundSphereDef),
        .sphereCount = ecs_vec_count(&compound->spheres)
    };
    const b3SurfaceMaterial *surfaces = ecs_vec_first_t(&compound->surfaces, b3SurfaceMaterial);
    for (int32_t i = 0; i < def.meshCount; i ++) {
        def.meshes[i].materials = &surfaces[i];
    }

    return def.capsuleCount + def.hullCount + def.meshCount + def.sphereCount > 0 ?
        b3CreateCompound(&def) : NULL;
}
