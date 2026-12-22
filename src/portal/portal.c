/**
 * @file portal/portal.c
 * @brief Registers the components of a portal-room world, the index of its sectors and portals
 * and the system of its sensors.
 */

#define BOX_PORTAL_IMPL
#include "portal.h"

/** Construct VisPortal values: open, like an opening nothing covers.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info of VisPortal
 */
static void box_vis_portal_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    VisPortal *portals = ptr;
    int32_t i;
    (void)ti;

    ecs_os_memset_n(portals, 0, VisPortal, count);

    for (i = 0; i < count; i ++) {
        portals[i].open = 1.0f;
    }
}

void BoxPortalImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxPortal);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTransform);

    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxCommand);

    ECS_META_COMPONENT(world, PortalKind);
    ECS_META_COMPONENT(world, PortalSlide);
    ECS_META_COMPONENT(world, VisPortal);
    ecs_set_hooks(world, VisPortal, { .ctor = box_vis_portal_ctor });
    ECS_META_COMPONENT(world, VisOccluder);
    ECS_META_COMPONENT(world, PortalSensor);
    ECS_META_COMPONENT(world, PortalStatus);
    ecs_add_id(world, ecs_id(PortalStatus), RuntimeState);
    ecs_add_pair(world, ecs_id(VisPortal), EcsWith, SectorOwner);
    ECS_META_COMPONENT(world, PortalTreeEntry);
    ECS_META_COMPONENT(world, PortalTree);
    ecs_add_id(world, ecs_id(PortalTree), RuntimeState);

    box_portal_shapes_import(world);
    box_portal_index_import(world);
    box_portal_sensors_import(world);
    ECS_IMPORT(world, BoxStreaming);
    ecs_add_pair(world, ecs_id(VisPortal), EcsWith, ecs_id(StreamingStatus));
    box_sector_index_streaming_import(world);
    box_portal_streams_import(world);
    box_portal_actors_import(world);
    box_portal_feeds_import(world);
    box_portal_commands_init(world);
}
