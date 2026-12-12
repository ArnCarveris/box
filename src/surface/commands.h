/**
 * @file surface/commands.h
 * @brief The commands of the renderer that box.surface registers: capture, render, camera, fit,
 * counts, geometry and ablate, and the helpers they share.
 */

#ifndef BOX_SURFACE_COMMANDS_H
#define BOX_SURFACE_COMMANDS_H

#include <box.h>
#include "../command/command.h"
#include "../geometry/mesh_cache.h"

/** Register the commands of the renderer.
 *
 * @param world The world
 */
void box_surface_commands_init(
    ecs_world_t *world);

/** Register the camera, camera.freeze and camera.cascades commands.
 *
 * @param world The world
 */
void box_cmd_camera_init(
    ecs_world_t *world);

/** Register the capture and render commands and the system that completes renders.
 *
 * @param world The world
 */
void box_cmd_render_init(
    ecs_world_t *world);

/** Get the size of the images of the render command, and of a capture or fit that finds no
 * surface for its camera: the size in pixels of the surface shown first.
 *
 * @param world The world
 * @param width Receives the width in pixels
 * @param height Receives the height in pixels
 */
void box_cmd_render_size(
    ecs_world_t *world,
    int32_t *width,
    int32_t *height);

/** Cached queries the commands of the scene share, a singleton of box.surface. Prefabs and
 * disabled entities do not match them. */
typedef struct BoxCommandQueries {
    ecs_query_t *shapes;    /**< ShapeMesh, ?WorldTransform, ?Scene(self|up), ?Shape2D */
    ecs_query_t *views;     /**< View */
} BoxCommandQueries;

extern ECS_COMPONENT_DECLARE(BoxCommandQueries);

/** Field of the WorldTransform of BoxCommandQueries.shapes */
#define BOX_CMD_SHAPE_TRANSFORM (1)

/** Field of the Scene of BoxCommandQueries.shapes */
#define BOX_CMD_SHAPE_SCENE (2)

/** Field of the Shape2D of BoxCommandQueries.shapes */
#define BOX_CMD_SHAPE_2D (3)

/** Collect an entity and its descendants into a set.
 *
 * @param world The world
 * @param root The entity
 * @param out Receives the entities as keys, initialized by the caller
 */
void box_cmd_subtree(
    ecs_world_t *world,
    ecs_entity_t root,
    ecs_map_t *out);

/** Find the first view, in render order (View.order, then creation), that renders a camera.
 *
 * @param world The world
 * @param camera The camera, 0 for any camera with a Camera
 * @param root Parent the view must have, 0 for any parent
 * @param clearing Only consider views that clear
 * @return The view entity, 0 when there is none
 */
ecs_entity_t box_cmd_render_view(
    ecs_world_t *world,
    ecs_entity_t camera,
    ecs_entity_t root,
    bool clearing);

/** Get the camera of a command: the camera argument, else the camera of the first view of the
 * surface shown first. Logs an error when the argument is not a camera or there is no camera.
 *
 * @param world The world
 * @param argc Number of arguments
 * @param argv The camera, omitted for the active camera
 * @return The camera, 0 on an error
 */
ecs_entity_t box_cmd_render_camera(
    ecs_world_t *world,
    int32_t argc,
    const ecs_value_t *argv);

/** Get the 8 world space corners of the local bounds of the mesh of a shape, with the scale
 * of its ShapeMesh and its WorldTransform.
 *
 * @param cache The mesh cache, NULL for none
 * @param shape The ShapeMesh of the shape
 * @param transform The WorldTransform of the shape, NULL for the origin
 * @param out Receives the corners
 * @return Whether the shape has a mesh in the cache
 */
bool box_cmd_render_corners(
    const box_mesh_cache_t *cache,
    const ShapeMesh *shape,
    const WorldTransform *transform,
    vec3 out[8]);

/** Register the fit command that moves a camera to a tight fit of its scene.
 *
 * @param world The world
 */
void box_cmd_fit_init(
    ecs_world_t *world);

/** Register the counts command: the entities, meshes, batches, instance slots and texture
 * graphs alive and the GPU memory the renderer counts.
 *
 * @param world The world
 */
void box_cmd_counts_init(
    ecs_world_t *world);

/** Register the ablate command and the system that settles and times the steps of its runs.
 *
 * @param world The world
 */
void box_cmd_ablate_init(
    ecs_world_t *world);

/** Register the geometry command that counts the shapes and geometry.check that lists the
 * pairs of 3D shapes with faces that z-fight.
 *
 * @param world The world
 */
void box_cmd_geometry_init(
    ecs_world_t *world);

/** List the pairs of 3D shapes with faces that lie in the same plane, face the same way and
 * overlap: geometry.check [root] [tolerance=units] [area=units^2] [max=n] [hidden]. One line per
 * pair whose faces can be seen, the largest area first, and a summary line; hidden also lists
 * the pairs whose faces fight only inside other shapes or as flat faces that look alike.
 *
 * @param world The world
 * @param argc Number of arguments
 * @param argv The root and the options in any order
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_geometry_check(
    ecs_world_t *world,
    int32_t argc,
    const char **argv);

#endif
