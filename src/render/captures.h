/**
 * @file render/captures.h
 * @brief Captures of views into textures (captures.c, capture.c) and the impostor atlases
 * (impostor.c).
 */

#ifndef BOX_RENDER_CAPTURES_H
#define BOX_RENDER_CAPTURES_H

#include "render.h"

/** A one-off render of a camera into an offscreen image that is written as a PNG file.
 *
 * The camera is an entity read when the frame is extracted, or, when camera is 0, the
 * settings, transform and scene in the description.
 *
 * A camera that a view renders is captured as its first view renders it, effects included
 * (exposure and temporal bloom start fresh). Other cameras render lit, without shadows or
 * effects, with the default culling.
 */
typedef struct box_render_capture_desc_t {
    ecs_entity_t camera;        /**< Entity with Camera, 0 to use the fields below */
    Camera camera_data;         /**< Settings of the camera when camera is 0 */
    mat4 transform;             /**< World transform of the camera when camera is 0 */
    ecs_entity_t scene;         /**< Scene root drawn when camera is 0, 0 for the default scene */
    ClearSettings clear;        /**< Clear of the image, opaque black when not enabled */
    int32_t width;              /**< Width of the image in pixels */
    int32_t height;             /**< Height of the image in pixels */
    const char *path;           /**< PNG file, copied */
} box_render_capture_desc_t;

/** Register the capture queue and the system that adds the captures to the packet.
 *
 * @param world The world
 */
void box_render_captures_init(
    ecs_world_t *world);

/** Register the impostor bakes: the hooks of Impostor and the system that adds the views of
 * the bakes to the packet, after the captures.
 *
 * @param world The world
 */
void box_render_impostors_init(
    ecs_world_t *world);

/** Get the texture handle of an atlas of the last complete bake of an impostor, which every
 * instance of its prefab samples.
 *
 * @param world The world
 * @param impostor Entity with Impostor
 * @param channel The atlas
 * @return The handle, 0 while the impostor has no complete bake
 */
uint32_t box_render_impostor_atlas(
    const ecs_world_t *world,
    ecs_entity_t impostor,
    ImpostorChannel channel);

/** Ask for a capture in the next extracted frame.
 *
 * The image is rendered on the thread that renders the packet of that frame, through a
 * temporary offscreen target, and written by the capture writer thread of the backend; the
 * world switches to the GPU backend unless it was given one.
 *
 * @param world The world
 * @param desc The capture
 * @return 0 when the capture was queued, -1 when the description is invalid
 */
int box_render_capture(
    ecs_world_t *world,
    const box_render_capture_desc_t *desc);

#endif
