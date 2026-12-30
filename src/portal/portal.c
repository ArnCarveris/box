/**
 * @file portal/portal.c
 * @brief Registers the components of a portal-room world, the index of its sectors and portals
 * and the system of its sensors.
 */

#define BOX_PORTAL_IMPL
#include "portal.h"

ECS_TAG_DECLARE(Portal);
ECS_TAG_DECLARE(PortalPassThrough);
ECS_TAG_DECLARE(PortalSkyOnly);
ECS_TAG_DECLARE(Occluder);
ECS_TAG_DECLARE(OccluderFaceViewer);

/** Construct PortalCover values: open, like an opening nothing covers.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info of PortalCover
 */
static void box_portal_cover_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PortalCover *covers = ptr;
    int32_t i;
    (void)ti;

    ecs_os_memset_n(covers, 0, PortalCover, count);

    for (i = 0; i < count; i ++) {
        covers[i].open = 1.0f;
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
    ECS_IMPORT(world, BoxLight);
    ECS_IMPORT(world, BoxCommand);
    ECS_IMPORT(world, BoxPhysics);

    ECS_META_COMPONENT(world, PortalSlide);
    ECS_META_COMPONENT(world, PortalSides);
    ECS_META_COMPONENT(world, PortalLink);
    ECS_META_COMPONENT(world, PortalCover);
    ecs_set_hooks(world, PortalCover, { .ctor = box_portal_cover_ctor });
    ECS_META_COMPONENT(world, PortalGlass);
    ECS_TAG_DEFINE(world, PortalPassThrough);
    ECS_TAG_DEFINE(world, PortalSkyOnly);
    ECS_TAG_DEFINE(world, Portal);
    ecs_add_pair(world, Portal, EcsWith, ecs_id(AreaRect));
    ecs_add_pair(world, Portal, EcsWith, ecs_id(PortalSides));
    ecs_add_pair(world, Portal, EcsWith, ecs_id(PortalLink));
    ecs_add_pair(world, Portal, EcsWith, ecs_id(PortalCover));
    ecs_add_pair(world, Portal, EcsWith, SectorOwner);
    ECS_TAG_DEFINE(world, OccluderFaceViewer);
    ECS_TAG_DEFINE(world, Occluder);
    ecs_add_pair(world, Occluder, EcsWith, ecs_id(AreaRect));
    ECS_META_COMPONENT(world, PortalSensor);
    ECS_META_COMPONENT(world, PortalStatus);
    ecs_add_id(world, ecs_id(PortalStatus), RuntimeState);
    ECS_META_COMPONENT(world, PortalTreeEntry);
    ECS_META_COMPONENT(world, PortalTree);
    ecs_add_id(world, ecs_id(PortalTree), RuntimeState);

    box_portal_shapes_import(world);
    box_portal_index_import(world);
    box_portal_sensors_import(world);
    ECS_IMPORT(world, BoxStreaming);
    ecs_add_pair(world, Portal, EcsWith, ecs_id(StreamingStatus));
    box_sector_index_streaming_import(world);
    box_portal_streams_import(world);
    box_portal_actors_import(world);
    box_portal_commands_init(world);
}
