/**
 * @file box/grass.h
 * @brief Grass blades generated on the GPU around the camera of each lit view, on a Terrain or
 * on the plane of their entity.
 *
 * The box.grass module registers Grass. No entity exists per blade: the GPU makes the blades of
 * the patches of a grid around the camera once, as they come into range or what they grow from
 * changes; each frame it culls them to what the view sees, drawn per level of detail.
 */

#ifndef BOX_GRASS_H
#define BOX_GRASS_H

#include "types.h"
#include "terrain.h"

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

/** Entries of Grass.materials */
#define BOX_GRASS_MATERIALS (8)

/** How dense and how tall the blades of a Grass are on a TerrainMaterial of its terrain */
ECS_STRUCT(GrassMaterial, {
    ecs_entity_t material;  /**< A TerrainMaterial of the biome of the terrain */
    float density;          /**< Share of Grass.density on it, 0 to 1 */
    float height;           /**< Factor of the height of the blades on it, 0 to 1, 0 for 1 */
});

/** A field of grass blades the renderer generates on the GPU around the camera of every lit view
 * of its scene, on its own entity, so several Grass entities can share one terrain.
 *
 * Blades grow on a Terrain (made TerrainSampled) or the plane of the entity, one per world cell
 * about 1 / sqrt(density) apart, hashed so they stay put as the camera moves. Levels of 7 and 3
 * segments and 1 triangle end at lod[0..2]; past lod[0] each doubling of distance keeps a quarter.
 *
 * Blades are opaque, lit like the scene, sway with the gust field of a Wind, cast shadows within
 * shadow_distance and take no part in picking. On a Terrain with a biome the
 * first Grass also shades the terrain beyond its blades as a far field that fades in from lod[0].
 *
 * @par Density
 * The density of a blade is density times the field channel, the slope and altitude ranges and,
 * on a Terrain with a biome and materials listed, the sum over the four materials of the ground
 * of their weights times the density of their entry. A material without an entry grows nothing.
 * The height of a blade scales by the heights of the entries likewise. The materials are those of
 * the finest tile drawn at the blade, without the merge of its morph band.
 *
 * @code
 * meadow {
 *   Grass: {terrain: hills, density: 40, base_color: {40, 70, 20},
 *     materials: [{grass, 1}, {dry_grass, 0.4, height: 0.7}], slope: {max: 35, fade: 10}}
 * }
 * @endcode
 */
ECS_STRUCT(Grass, {
    ecs_entity_t terrain;   /**< Terrain the blades grow on, 0 for the horizontal plane through
                             *   the position of the entity */
    GrassMaterial materials[8]; /**< Materials of a terrain with a biome the
                             *   blades grow on, unused slots 0; none for everywhere */
    int32_t field;          /**< Channel of the masks of the terrain, 0 to 3, that weighs the
                             *   density, everywhere on a terrain without masks; -1 (default)
                             *   for none */
    BiomeRange slope;       /**< Degrees of the slope of the ground the blades grow on, unset
                             *   for any */
    BiomeRange altitude;    /**< Meters of the height of the ground in the frame of the terrain
                             *   the blades grow on, unset for any */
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
    float roughness;        /**< Surface roughness of the blades */
    uint32_t field_pixels;  /**< Projected height below which the terrain field replaces blades */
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
