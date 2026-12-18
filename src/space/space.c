/**
 * @file space/space.c
 * @brief Registers the components of spaces: their outline, what they own and how far they are
 * loaded.
 */

#define BOX_SPACE_IMPL
#include "space.h"

ECS_TAG_DECLARE(InSpace);
ECS_TAG_DECLARE(PortalActor);
ECS_TAG_DECLARE(SpaceOwner);

/** Construct SpaceStatus values: Loaded, as a space without a SpaceSource always is.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info of SpaceStatus
 */
static void box_space_status_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SpaceStatus *statuses = ptr;
    int32_t i;
    (void)ti;

    for (i = 0; i < count; i ++) {
        statuses[i].state = SpaceStateLoaded;
        statuses[i].progress = 1.0f;
    }
}

void BoxSpaceImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxSpace);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxView);

    ECS_META_COMPONENT(world, VisSpaceMaterials);
    ECS_META_COMPONENT(world, VisSpace);
    box_owned_hooks(world, VisSpace, BOX_OWNED_VEC(VisSpace, shape, vec2));
    ECS_META_COMPONENT(world, SpaceState);
    ECS_META_COMPONENT(world, SpaceStatus);
    ecs_set_hooks(world, SpaceStatus, { .ctor = box_space_status_ctor });
    ecs_add_id(world, ecs_id(SpaceStatus), RuntimeState);
    ecs_add_pair(world, ecs_id(VisSpace), EcsWith, ecs_id(SpaceStatus));
    ECS_META_COMPONENT(world, SpaceRequest);
    ECS_META_COMPONENT(world, SpaceSource);
    box_owned_hooks(world, SpaceSource, BOX_OWNED_STR(SpaceSource, file));

    ECS_TAG_DEFINE(world, InSpace);
    ecs_add_id(world, InSpace, EcsRelationship);
    ecs_add_id(world, InSpace, EcsExclusive);
    ECS_TAG_DEFINE(world, PortalActor);
    ECS_TAG_DEFINE(world, SpaceOwner);
    ecs_add_pair(world, ecs_id(VisSpace), EcsWith, SpaceOwner);

    box_space_index_import(world);
}
