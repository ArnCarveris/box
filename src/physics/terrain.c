/**
 * @file physics/terrain.c
 * @brief The ground of a Terrain as a height field, from the heights and materials of its query
 * tiles.
 */

#include "physics.h"
#include "../render/render.h"
#include "../terrain/query.h"
#include <float.h>
#include <math.h>

/** Materials of the ground at the most, the last index is a hole */
#define BOX_PHYSICS_MATERIALS (255)

/** Share of a texel the last samples stay inside the extent, which belongs to the tiles there */
#define BOX_PHYSICS_INSET (1e-3)

/** Samples of the ground of a terrain */
typedef struct box_physics_ground_t {
    const ecs_world_t *world; /**< The world */
    ecs_entity_t terrain;     /**< The terrain */
    double extent[2];         /**< Half its size along x and z */
    double step[2];           /**< Distance between the samples along x and z */
    int32_t count[2];         /**< Samples along x and z */
} box_physics_ground_t;

/** Prepare the samples of a terrain, one for each texel of its query tiles.
 *
 * @param world The world
 * @param terrain The terrain, box_physics_terrain_is
 * @param g The samples, written
 * @return false before the terrain has query tiles
 */
static bool box_physics_ground_init(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    box_physics_ground_t *g)
{
    const Terrain *t = ecs_get(world, terrain, Terrain);
    double spacing = box_terrain_query_step(world, terrain);
    *g = (box_physics_ground_t){ .world = world, .terrain = terrain };
    g->extent[0] = (double)t->extent;
    g->extent[1] = t->extent_z > 0 ? fmin((double)t->extent_z, g->extent[0]) : g->extent[0];
    for (int32_t i = 0; i < 2 && spacing > 0; i ++) {
        g->count[i] = (int32_t)fmax(ceil(2.0 * g->extent[i] / spacing - 1e-6), 1.0) + 1;
        g->step[i] = 2.0 * g->extent[i] / (double)(g->count[i] - 1);
    }

    return spacing > 0;
}

/** Get where a sample is in the frame of the terrain.
 *
 * @param g The samples
 * @param axis 0 for x and 1 for z
 * @param index Index of the sample along the axis, with a fraction
 * @return The coordinate
 */
static double box_physics_ground_at(
    const box_physics_ground_t *g,
    int32_t axis,
    double index)
{
    return fmin(index * g->step[axis] - g->extent[axis],
        g->extent[axis] - g->step[axis] * BOX_PHYSICS_INSET);
}

/** Read the heights of the samples.
 *
 * @param g The samples
 * @param heights Receives the heights, row by row along z
 * @param range Receives the lowest and the highest
 * @return Whether all are known
 */
static bool box_physics_ground_heights(
    const box_physics_ground_t *g,
    float *heights,
    float range[2])
{
    box_terrain_sampler_t sampler;
    bool result = box_terrain_sampler_init(g->world, g->terrain, &sampler);
    range[0] = FLT_MAX;
    range[1] = -FLT_MAX;
    for (int32_t i = 0; i < g->count[0] * g->count[1] && result; i ++) {
        float value[4];
        double x = box_physics_ground_at(g, 0, i % g->count[0]);
        double z = box_physics_ground_at(g, 1, i / g->count[0]);
        result = box_terrain_query_sample(&sampler, x, z, false, value, NULL);
        heights[i] = value[0];
        range[0] = fminf(range[0], value[0]);
        range[1] = fmaxf(range[1], value[0]);
    }

    return result;
}

/** Read which material each cell between the samples has, the heaviest at its middle.
 *
 * @param g The samples
 * @param cells Receives the index of the material of each cell
 * @param materials The materials, of which only the first is set, the others are added
 * @return The number of materials, 0 when some are not known
 */
static int32_t box_physics_ground_materials(
    const box_physics_ground_t *g,
    uint8_t *cells,
    b3SurfaceMaterial *materials)
{
    ecs_entity_t entities[BOX_PHYSICS_MATERIALS] = {0};
    int32_t across = g->count[0] - 1, down = g->count[1] - 1, count = 1;
    bool known = true;
    for (int32_t i = 0; i < across * down && known; i ++) {
        ecs_entity_t found[4];
        float weights[4];
        int32_t index = 0;
        known = box_terrain_material(g->world, g->terrain,
            box_physics_ground_at(g, 0, i % across + 0.5),
            box_physics_ground_at(g, 1, i / across + 0.5), found, weights);
        while (index < count && entities[index] != found[0]) {
            index ++;
        }

        if (index == count && count < BOX_PHYSICS_MATERIALS) {
            const SurfaceFriction *surface = ecs_get(g->world, found[0], SurfaceFriction);
            materials[count] = materials[0];
            materials[count].friction = surface ? surface->value : materials[0].friction;
            entities[count ++] = found[0];
        }

        cells[i] = (uint8_t)(index < count ? index : 0);
    }

    return known ? count : 0;
}

bool box_physics_terrain_is(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb)
{
    const Terrain *t = ecs_id(Terrain) ? ecs_get(world, e, Terrain) : NULL;
    double spacing = t && t->query_spacing > 0 ? (double)t->query_spacing : 0.5;
    double tiles = t ? 2.0 * (double)t->extent / (spacing * BOX_TERRAIN_QUERY_CELLS) : 0;

    return t && rb->kind == RigidBodyStatic && t->extent > 0 &&
        tiles <= BOX_PHYSICS_TERRAIN_TILES;
}

uint64_t box_physics_terrain_version(
    ecs_world_t *world,
    ecs_entity_t e)
{
    box_physics_ground_t g;
    ecs_entity_t material[4];
    float weight[4];
    int32_t count = 0;
    uint64_t result = 0;
    const Terrain *t = ecs_get(world, e, Terrain);
    double x = (double)t->extent, z = t->extent_z > 0 ? (double)t->extent_z : x;
    double inset = fmin(x, z) * BOX_PHYSICS_INSET;
    box_terrain_request(world, e, -x, -z, x - inset, z - inset);
    bool ready = (!t->biome || box_terrain_material(world, e, 0, 0, material, weight)) &&
        box_terrain_settled(world, e, -x, -z, x - inset, z - inset) &&
        box_physics_ground_init(world, e, &g);
    box_terrain_query_tile_t *const *tiles = ready ?
        box_terrain_query_tiles(world, e, &count) : NULL;
    for (int32_t i = 0; i < count; i ++) {
        box_texture_copy_t copy;
        if (!tiles[i]->level && box_terrain_query_copy(world, tiles[i], false, &copy)) {
            uint64_t key[3] = {
                tiles[i]->heights, (uint64_t)copy.revision,
                tiles[i]->control ? tiles[i]->control->key : 0
            };
            uint64_t hash = box_hash_bytes(BOX_HASH_SEED, key, ECS_SIZEOF(key));
            result += box_hash_bytes(hash ^ (hash >> 32), &hash, ECS_SIZEOF(hash));
        }
    }

    return result;
}

b3Pos box_physics_terrain_corner(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    box_physics_ground_t g;
    double origin[3];
    box_physics_ground_init(world, e, &g);
    box_terrain_origin(world, e, origin);

    return (b3Pos){ origin[0] - g.extent[0], origin[1], origin[2] - g.extent[1] };
}

void box_physics_terrain_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    const b3ShapeDef *def,
    b3BodyId id,
    PhysicsBody *body)
{
    box_physics_ground_t g;
    float range[2];
    b3SurfaceMaterial materials[BOX_PHYSICS_MATERIALS] = { def->baseMaterial };
    box_physics_ground_init(world, e, &g);
    float *heights = ecs_os_malloc_n(float, g.count[0] * g.count[1]);
    uint8_t *cells = ecs_os_calloc_n(uint8_t, (g.count[0] - 1) * (g.count[1] - 1));
    bool result = box_physics_ground_heights(&g, heights, range);
    int32_t count = !result || !ecs_get(world, e, Terrain)->biome ? 1 :
        box_physics_ground_materials(&g, cells, materials);
    if (result && count) {
        b3ShapeDef ground = *def;
        ground.materials = materials;
        ground.materialCount = count;
        body->field = b3CreateHeightField(&(b3HeightFieldDef){
            .heights = heights,
            .materialIndices = cells,
            .scale = { (float)g.step[0], 1, (float)g.step[1] },
            .countX = g.count[0],
            .countZ = g.count[1],
            .globalMinimumHeight = range[0],
            .globalMaximumHeight = range[1]
        });
        b3CreateHeightFieldShape(id, &ground, body->field);
    }

    ecs_os_free(cells);
    ecs_os_free(heights);
}
