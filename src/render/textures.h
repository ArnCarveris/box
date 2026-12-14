/**
 * @file render/textures.h
 * @brief Textures of the draws: the texture targets and graph reads (texture.c), the readbacks
 * (texture_readback.c) and the previews (texture_preview.c).
 */

#ifndef BOX_RENDER_TEXTURES_H
#define BOX_RENDER_TEXTURES_H

#include "render.h"

/** Find the texture frame of an entity, whose space MappingFrame projects in: the entity itself
 * when it has TextureFrame, else the nearest ancestor with it.
 *
 * @param world The world
 * @param e The entity
 * @return The frame, 0 for none
 */
ecs_entity_t box_render_texture_frame(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Forget the texture entities surfaces render into, before the surfaces register them again.
 *
 * @param world The world
 */
void box_render_texture_targets_clear(
    ecs_world_t *world);

/** Register the texture entity a surface renders into, so materials that sample the entity
 * sample the image of the target of the surface.
 *
 * @param world The world
 * @param texture The texture entity
 * @param target Handle of the target
 */
void box_render_texture_target(
    ecs_world_t *world,
    ecs_entity_t texture,
    uint32_t target);

/** Get a serial of the texture entities surfaces render into, which changes when an entity is
 * registered with another target or no longer is.
 *
 * @param world The world
 * @return The serial
 */
uint64_t box_render_texture_targets_serial(
    const ecs_world_t *world);

/** Get the texture handle of the image of the target that renders into a texture entity.
 *
 * @param world The world
 * @param texture The texture entity
 * @return BOX_RENDER_TEXTURE_TARGET with the target handle, 0 when no surface renders into it
 */
uint32_t box_render_texture_target_handle(
    const ecs_world_t *world,
    ecs_entity_t texture);

/** Register the system that sends loaded texture images to the backend.
 *
 * It also writes the anisotropy of the samplers into the packet, the largest one any surface
 * asks for, and loads every texture again when the backend changes.
 *
 * @param world The world
 */
void box_render_textures_init(
    ecs_world_t *world);

/** Bit set in the tickets of the readbacks of the previews */
#define BOX_RENDER_PREVIEW_TICKET (0x80000000u)

/** Bit set in the tickets of the readbacks of the TextureReadback copies */
#define BOX_RENDER_READBACK_TICKET (0x40000000u)

/** Bits of the tickets of the readbacks of the images written to their files
 * (TextureGraphFiles): the readback bit and the bit of the previews */
#define BOX_RENDER_CACHE_TICKET (0xC0000000u)

/** Bits of a ticket that tell its owner: the readback bit and the bit of the previews */
#define BOX_RENDER_READBACK_TICKET_MASK (0xC0000000u)

/** Store a delivered readback with a BOX_RENDER_READBACK_TICKET into the copy that requested
 * it, unless a newer one was requested since.
 *
 * @param world The world
 * @param r The readback, its texels are taken when the copy keeps them
 */
void box_render_texture_readback_deliver(
    ecs_world_t *world,
    box_render_texture_read_t *r);

/** Encode a delivered readback with a BOX_RENDER_PREVIEW_TICKET into the
 * TextureNodePreviewStatus of the node whose preview requested it.
 *
 * @param world The world
 * @param stage The stage to write with
 * @param r The readback
 */
void box_render_texture_preview_deliver(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_render_texture_read_t *r);

/** Register the system that keeps the CPU copies of the textures with a TextureReadback after
 * every new revision of their image and writes TextureReadbackStatus. It runs after the texture
 * extract.
 *
 * @param world The world
 */
void box_render_texture_readbacks_init(
    ecs_world_t *world);

/** Register the system that reads back the nodes with a TextureNodePreview and writes their
 * TextureNodePreviewStatus, and TextureGraphStats. It runs after the texture extract.
 *
 * @param world The world
 */
void box_render_texture_previews_init(
    ecs_world_t *world);

/** Make the draw extract follow Texture: the slice records of the 2D shapes whose image is a
 * Texture check its size again when it changes. Called by box.texture.
 *
 * @param world The world
 */
void box_render_texture_observers(
    ecs_world_t *world);

/** Give the nodes with a TextureNodePreview the record of their preview, remove their
 * TextureNodePreviewStatus with it and make the preview query. Called by box.texture.
 *
 * @param world The world
 */
void box_render_texture_previews_import(
    ecs_world_t *world);

#endif
