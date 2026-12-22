/**
 * @file spatial/layout_types.c
 * @brief Component and reflection registration of the spatial layout types.
 */

#define BOX_SPATIAL_IMPL
#include "layout.h"

void box_spatial_layout_types(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, SpatialAxis);
    ECS_META_COMPONENT(world, FitMode);
    ECS_META_COMPONENT(world, AnchorPoint);
    ECS_META_COMPONENT(world, AnchorFace);
    ECS_META_COMPONENT(world, AlignRotation);
    ECS_META_COMPONENT(world, DistributionMode);
    ECS_META_COMPONENT(world, SpatialError);
    ECS_META_COMPONENT(world, SpatialAnchor);
    const char *faces[] = {"Front", "Back", "Top", "Bottom", "Left", "Right"};
    for (int i = 0; i < 6; i++) {
        SpatialAnchor value = {.face = (AnchorFace)(i + 1)};
        ecs_const_var(world, {.name = faces[i],
                              .parent = ecs_get_scope(world),
                              .type = ecs_id(SpatialAnchor),
                              .value = &value});
    }

    ECS_META_COMPONENT(world, Fit);
    ECS_META_COMPONENT(world, SpatialAlign);
    ECS_META_COMPONENT(world, Array);
    ECS_META_COMPONENT(world, Distribute);
    ECS_META_COMPONENT(world, AttachmentFrame);
    ECS_META_COMPONENT(world, WorldBounds);
    ECS_META_COMPONENT(world, IntrinsicBounds);
    ECS_META_COMPONENT(world, ResolvedBounds);
    ECS_META_COMPONENT(world, ResolvedBox);
    ecs_add_id(world, ecs_id(IntrinsicBounds), RuntimeState);
    ecs_add_id(world, ecs_id(ResolvedBounds), RuntimeState);
    ecs_add_id(world, ecs_id(ResolvedBox), RuntimeState);
    ECS_META_COMPONENT(world, SpatialDiagnostic);
    ECS_META_COMPONENT(world, ArrayInstance);
}
