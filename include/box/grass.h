/**
 * @file box/grass.h
 * @brief Grass blades generated on the GPU around the camera of each lit view, on a Terrain or
 * on the plane of their entity.
 *
 * The box.grass module registers Grass. No entity exists per blade: each frame a compute pass
 * places the blades of the patches of a grid around the camera that the view sees, and the
 * forward pass draws them with one indirect draw per level of detail.
 */

#ifndef BOX_GRASS_H
#define BOX_GRASS_H

#include "types.h"

#ifdef BOX_GRASS_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Levels of detail of the blades of a Grass, each with fewer vertices than the one before */
#define BOX_GRASS_LODS (3)

/** Most blades per square meter a Grass places, a larger Grass.density is clamped */
#define BOX_GRASS_DENSITY_MAX (256.0f)

/** Share of Grass.fold_height below which blades are fully folded, above it they part less */
#define BOX_GRASS_FOLD_BLEND (0.7f)

/** Farthest distance in meters a Grass reaches, a larger last level distance is clamped */
#define BOX_GRASS_DISTANCE_MAX (500.0f)

/** A field of grass blades the renderer generates on the GPU around the camera of every lit view
 * of its scene, on its own entity, so several Grass entities can share one terrain.
 *
 * Blades grow on a Terrain (made TerrainSampled) or the plane of the entity, one per world cell
 * about 1 / sqrt(density) apart, hashed so they stay put as the camera moves. Levels of 7 and 3
 * segments and 1 triangle end at lod[0..2]; past lod[0] each doubling of distance keeps a quarter.
 *
 * Blades are opaque, lit like the scene, sway with the gust field of a Wind, cast shadows within
 * shadow_distance and take no part in picking. On a Terrain with a TextureBlend the first Grass
 * also shades the terrain beyond its blades as a far field that fades in from lod[0].
 *
 * @code
 * meadow {
 *   Grass: {terrain: hills, mask: 1, density: 40, base_color: {40, 70, 20}}
 * }
 * @endcode
 */
ECS_STRUCT(Grass, {
    ecs_entity_t terrain;   /**< Terrain the blades grow on, 0 for the horizontal plane through
                             *   the position of the entity */
    int32_t mask;           /**< Channel of the masks of the terrain, 0 to 3, that weighs the
                             *   density, everywhere on a terrain without masks; -1 (default)
                             *   for none */
    float density;          /**< Blades per square meter near the camera, default 48, at most
                             *   BOX_GRASS_DENSITY_MAX */
    float min_height;       /**< Shortest blade in meters, default 0.25 */
    float max_height;       /**< Tallest blade in meters, default 0.6 */
    float fold_height;      /**< Height in meters below which blades fold into a V, default
                             *   0.35; 0 for none */
    float min_width;        /**< Narrowest blade at its base in meters, default 0.03 */
    float max_width;        /**< Widest blade at its base in meters, default 0.06 */
    rgb base_color;         /**< Display encoded color at the base, default {38, 66, 18} */
    rgb tip_color;          /**< Display encoded color at the tip, default {150, 175, 70} */
    float clump_size;       /**< Distance in meters between the centers of the clumps the blades
                             *   gather in, default 1.2 */
    float clump_follow;     /**< How strongly the blades take the facing, height and lean of
                             *   their clump, 0 to 1, default 0.7 */
    float variation;        /**< How much the color and height vary over the world, 0 to 1,
                             *   default 0.5 */
    float lod[3];           /**< Distances in meters where levels 0 and 1 end and the blades
                             *   end, default {20, 60, 200}; each at least the one before */
    uint32_t seed;          /**< Seed of the hash of the cells, another field of blades */
    float shadow_distance;  /**< Distance in meters from the camera within which the blades
                             *   cast shadows, default 30, 0 for none; at most lod[2] */
    bool shadow_lights;     /**< The blades cast into the spot and point light tiles too,
                             *   which then render every frame, default false */
});

/** Register the box.grass module.
 *
 * Grass entities make their terrain TerrainSampled when they are set.
 *
 * @param world The world
 */
void BoxGrassImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
