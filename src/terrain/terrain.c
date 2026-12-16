/**
 * @file terrain/terrain.c
 * @brief The box.terrain module: its components and the import of its parts, the Terrain height
 * field is in tiles.c.
 */

#define BOX_TERRAIN_IMPL
#include "modifier.h"
#include "../texture/texture.h"
#include <math.h>

ECS_TAG_DECLARE(TerrainSampled);

void BoxTerrainImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxTerrain);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxMaterial);

    ECS_META_COMPONENT(world, TerrainMaterial);
    ECS_META_COMPONENT(world, BiomeRange);
    ECS_META_COMPONENT(world, BiomeNoise);
    ECS_META_COMPONENT(world, BiomeBlend);
    ECS_META_COMPONENT(world, BiomeLayer);
    ECS_META_COMPONENT(world, Biome);
    ECS_META_COMPONENT(world, Ellipse);
    ECS_META_COMPONENT(world, Rectangle);
    ECS_META_COMPONENT(world, AreaNoise);
    ECS_META_COMPONENT(world, AreaMode);
    ECS_META_COMPONENT(world, TerrainArea);
    ECS_META_COMPONENT(world, TerrainPathScale);
    box_owned_hooks(world, TerrainPathScale, BOX_OWNED_VEC(TerrainPathScale, values, float));
    box_terrain_biome_import(world);
    ECS_META_COMPONENT(world, TerrainModifierOp);
    ECS_META_COMPONENT(world, TerrainModifierTarget);
    ECS_META_COMPONENT(world, TerrainModifierLimit);
    ECS_META_COMPONENT(world, TerrainWater);
    ECS_META_COMPONENT(world, TerrainModifier);
    ECS_META_COMPONENT(world, TerrainModifierStatus);
    ECS_META_COMPONENT(world, TerrainSculpt);
    ECS_META_COMPONENT(world, TerrainPaint);
    box_terrain_paint_import(world);
    box_terrain_modifier_import(world);
    ECS_META_COMPONENT(world, Terrain);
    ECS_META_COMPONENT(world, TerrainStatus);
    ecs_add_id(world, ecs_id(TerrainStatus), RuntimeState);
    ecs_add_pair(world, ecs_id(TerrainStatus), EcsOnInstantiate, EcsDontInherit);
    ECS_TAG_DEFINE(world, TerrainSampled);
    box_terrain_watch_import(world);
    box_terrain_tiles_import(world);
    ECS_META_COMPONENT(world, TerrainQueryStatus);
    ecs_add_id(world, ecs_id(TerrainQueryStatus), RuntimeState);
    ecs_add_pair(world, ecs_id(TerrainQueryStatus), EcsOnInstantiate, EcsDontInherit);
    box_terrain_query_import(world);
}
