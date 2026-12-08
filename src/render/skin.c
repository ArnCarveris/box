/**
 * @file render/skin.c
 * @brief Palette of the instances of a Skin: where the bone palette its pose is written to
 * every frame starts, in the surface record of an instance (skin.wgsl).
 */

#include "draw.h"
#include "draw_mover.h"
#include "../animation/skin.h"

void box_draws_skin(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_render_surface_t *out)
{
    const SkinPose *p = ecs_get(world, e, SkinPose);
    bool posed = p && p->offset >= 0;
    out->p[1][0] = posed ? (float)p->offset : 0.0f;
    out->p[2][0] = posed ? (float)p->bones : -1.0f;
}

/** Copy the bone palettes of the Skin instances to the packet when one was written since the
 * last frame.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractSkin(
    ecs_iter_t *it)
{
    bool changed = false;
    int32_t count = 0;
    const vec4 *palettes = box_skin_palettes(it->world, &count, &changed);
    if (changed && count) {
        box_render_packet_t *p = box_render_packet(it->world);
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &p->skin_palettes, vec4, count), palettes, vec4,
            count);
    }
}

void box_render_skin_init(
    ecs_world_t *world)
{
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.SkinPalettes" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractSkin
    });
}
