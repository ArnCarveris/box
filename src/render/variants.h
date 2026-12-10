/**
 * @file render/variants.h
 * @brief The mesh shaders of the scenes: the variants their MeshShaders declare and the variant
 * each shape draws with.
 */

#ifndef BOX_RENDER_VARIANTS_H
#define BOX_RENDER_VARIANTS_H

#include "render_packet.h"

/** A mesh shader of a scene, declared by a MeshShader */
typedef struct box_render_variant_t {
    ecs_entity_t entity;    /**< Entity with the MeshShader, 0 for the implicit shader of a scene
                             *   without one */
    uint32_t features;      /**< BOX_RENDER_FEATURE_MATERIALS features of the MeshShader, with
                             *   BOX_RENDER_FEATURE_BLEND_MODES for a blend other than Opaque */
    uint32_t shader;        /**< Shader handle of its module (box_shader_variant) */
    uint32_t depth;         /**< Shader handle of the module of its depth prepass, which the
                             *   shaders with the same BOX_RENDER_FEATURE_DEPTH features share */
    uint8_t blend;          /**< BlendMode of its shapes */
    MeshShader desc;        /**< The MeshShader it was declared with */
} box_render_variant_t;

/** Create the state of the mesh shaders of the scenes.
 *
 * @param world The world
 */
void box_render_variants_init(
    ecs_world_t *world);

/** Get the mesh shader a 3D shape draws with: the one of its scene that has every feature the
 * shape needs and the fewest others.
 *
 * Without one, the shader that loses the fewest features of the shape, which then draws as
 * without them; an error is logged once per scene and set of features.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene
 * @param request BOX_RENDER_FEATURE_MATERIALS features the shape needs
 * @param blend BlendMode the shape draws with, ignored for a transmissive shape
 * @return The shader, NULL when no shader of the scene can draw the shape
 */
const box_render_variant_t* box_render_variant_match(
    const ecs_world_t *world,
    ecs_entity_t scene,
    uint32_t request,
    uint8_t blend);

/** Make the mesh shaders of the default scene and of every Scene, and their terrain shaders
 * when the world has a Terrain, with their Shader entities.
 *
 * @param world The world
 */
void box_render_variants_flush(
    ecs_world_t *world);

/** Get the mesh shaders of a scene.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene
 * @param count Receives their number
 * @return The shaders
 */
const box_render_variant_t* box_render_variants_of(
    const ecs_world_t *world,
    ecs_entity_t scene,
    int32_t *count);

/** Get the variant of the terrain shader the tiles of the Terrains of a scene draw with, compiled
 * with box_render_terrain_features.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene
 * @return The shader handle, 0 without the box.shader module
 */
uint32_t box_render_terrain_shader(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** Keep the features the shapes of a scene lose out of the log, for a scene that draws what was
 * made for another scene, such as the preview of a template. The scene is forgotten once it is
 * deleted.
 *
 * @param world The world
 * @param scene The scene root
 */
void box_render_variants_quiet_scene(
    ecs_world_t *world,
    ecs_entity_t scene);

/** Make a scene the scene of an impostor bake: the features its shapes lose are not logged,
 * and its shaders write the channels of the impostor frames (BOX_IMPOSTOR_BAKE).
 *
 * @param world The world
 * @param scene The scene root
 */
void box_render_variants_impostor_scene(
    ecs_world_t *world,
    ecs_entity_t scene);

/** Get the BOX_RENDER_FEATURE_* features of a MeshShader.
 *
 * @param m The MeshShader
 * @return The features, with BOX_RENDER_FEATURE_BLEND_MODES for a blend other than Opaque
 */
uint32_t box_render_variant_features(
    const MeshShader *m);

#endif
