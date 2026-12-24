/**
 * @file view/scene.c
 * @brief Registers scenes and their sectors, and finds the scene of an entity.
 *
 * An entity belongs to itself when it has Scene, else to its nearest ancestor with Scene, else
 * to the default scene. The query caches the source of the Scene term per table, so finding
 * the scene of an entity is a table lookup, never a walk up the hierarchy.
 *
 * A sector (Sector) is no Scene, so that lookup passes it: what it owns is drawn in the batches
 * of the scene around it, with its shaders. The sector of an entity is found in sector_owner.c.
 */

#define BOX_SCENE_IMPL
#include "sector.h"

ECS_TAG_DECLARE(Sector);
ECS_TAG_DECLARE(SectorApart);
ECS_TAG_DECLARE(InSector);
ECS_TAG_DECLARE(PortalActor);
ECS_TAG_DECLARE(SectorOwner);

/** Singleton that holds the scene membership query of a world */
typedef struct ViewScenes {
    ecs_query_t *query; /**< Entities with Scene on themselves or an ancestor */
} ViewScenes;

/** Component id of ViewScenes */
static ECS_COMPONENT_DECLARE(ViewScenes);

ecs_entity_t box_view_scene_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    ecs_iter_t it;
    const ViewScenes *scenes = ecs_singleton_get(world, ViewScenes);
    if (!scenes || !scenes->query || !e) {
        goto done;
    }

    if (ecs_query_has(scenes->query, e, &it)) {
        result = ecs_field_is_self(&it, 0) ? e : ecs_field_src(&it, 0);
        ecs_iter_fini(&it);
    }

done:
    return result;
}

ecs_entity_t box_view_scene_field(
    const ecs_iter_t *it,
    int8_t field,
    int32_t row)
{
    ecs_entity_t result = 0;
    if (!ecs_field_is_set(it, field)) {
        goto done;
    }

    result = ecs_field_is_self(it, field) ? it->entities[row] : ecs_field_src(it, field);
done:
    return result;
}

void box_view_scenes_init(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, TerrainShaderFeatures);
    ECS_META_COMPONENT(world, Scene);

    ecs_set_name_prefix(world, "View");
    ECS_COMPONENT_DEFINE(world, ViewScenes);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, ViewScenes, { .ctor = flecs_default_ctor });
    ecs_query_t *q = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "SceneMembers" }),
        .terms = {{
            .id = ecs_id(Scene),
            .src.id = EcsSelf | EcsUp,
            .trav = EcsChildOf,
            .inout = EcsInOutNone
        }},
        .cache_kind = EcsQueryCacheAuto,
        .flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled
    });
    ecs_singleton_set(world, ViewScenes, { .query = q });
}

void box_view_sectors_init(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, AreaRect);
    ECS_META_COMPONENT(world, AreaVolume);
    box_owned_hooks(world, AreaVolume, BOX_OWNED_VEC(AreaVolume, shape, vec2));
    ECS_META_COMPONENT(world, SectorLight);
    ECS_META_COMPONENT(world, SectorFog);

    ECS_TAG_DEFINE(world, Sector);
    ECS_TAG_DEFINE(world, SectorApart);
    ECS_TAG_DEFINE(world, InSector);
    ecs_add_id(world, InSector, EcsRelationship);
    ecs_add_id(world, InSector, EcsExclusive);
    ECS_TAG_DEFINE(world, PortalActor);
    ECS_TAG_DEFINE(world, SectorOwner);
    ecs_add_pair(world, Sector, EcsWith, SectorOwner);
    ecs_add_pair(world, Sector, EcsWith, ecs_id(AreaVolume));

    box_sector_index_import(world);
}
